#include "extras/ui/components/chat_frosted_background.h"

#include "extras/extras_settings.h"
#include <QtCore/QElapsedTimer>
#include "logs.h"
#include "rpl/rpl.h"
#include "ui/image/image_prepare.h"
#include "ui/painter.h"

#include <QtGui/QPainterPath>
#include <QtWidgets/QWidget>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace ExtrasUi {
namespace {

constexpr auto kDownsample = 2;
constexpr auto kBlurRadius = 2;
constexpr auto kBlurPadding = kDownsample * kBlurRadius + 10;
constexpr auto kFrameInterval = 16;
constexpr auto kDarkTintOpacity = 0.08;
constexpr auto kLightTintOpacity = 0.12;

[[nodiscard]] inline float sdRoundedBox(
		float px,
		float py,
		float bx,
		float by,
		float r) {
	const auto qx = std::fabs(px) - bx + r;
	const auto qy = std::fabs(py) - by + r;
	const auto ox = std::max(qx, 0.0f);
	const auto oy = std::max(qy, 0.0f);
	return std::hypot(ox, oy) + std::min(std::max(qx, qy), 0.0f) - r;
}

// Each dispersed ray contributes just one component. The central sample
// needs all three. Preserve the reference interpolation and truncation order.
template <int Channel = -1>
[[nodiscard]] inline QRgb sampleBilinear(
		const QImage &img,
		float x,
		float y) {
	const auto w = img.width();
	const auto h = img.height();
	if (w <= 0 || h <= 0 || img.depth() != 32) {
		return qRgb(0, 0, 0);
	}
	const auto cx = std::clamp(x, 0.0f, float(w - 1));
	const auto cy = std::clamp(y, 0.0f, float(h - 1));
	const auto ix = int(cx);
	const auto iy = int(cy);
	const auto ix1 = std::min(ix + 1, w - 1);
	const auto iy1 = std::min(iy + 1, h - 1);
	const auto fx = cx - ix;
	const auto fy = cy - iy;

	const auto *row0 = reinterpret_cast<const QRgb*>(img.constScanLine(iy));
	const auto *row1 = reinterpret_cast<const QRgb*>(img.constScanLine(iy1));
	const auto p00 = row0[ix];
	const auto p10 = row0[ix1];
	const auto p01 = row1[ix];
	const auto p11 = row1[ix1];

	const auto lerp = [](int a, int b, float t) {
		return a + (b - a) * t;
	};
	if constexpr (Channel >= 0) {
		const auto component = [](QRgb value) {
			return int((value >> Channel) & 255U);
		};
		const auto top = lerp(component(p00), component(p10), fx);
		const auto bottom = lerp(component(p01), component(p11), fx);
		return QRgb(int(lerp(top, bottom, fy))) << Channel;
	}
	const auto r0 = lerp(qRed(p00), qRed(p10), fx);
	const auto r1 = lerp(qRed(p01), qRed(p11), fx);
	const auto g0 = lerp(qGreen(p00), qGreen(p10), fx);
	const auto g1 = lerp(qGreen(p01), qGreen(p11), fx);
	const auto b0 = lerp(qBlue(p00), qBlue(p10), fx);
	const auto b1 = lerp(qBlue(p01), qBlue(p11), fx);
	return qRgb(
		int(lerp(int(r0), int(r1), fy)),
		int(lerp(int(g0), int(g1), fy)),
		int(lerp(int(b0), int(b1), fy)));
}

} // namespace

ChatFrostedBackground::ChatFrostedBackground(
		QWidget *root,
		Capture capture,
		Fn<void(QRect)> changed)
: QObject(root)
, _root(root)
, _capture(std::move(capture))
, _changed(std::move(changed)) {
	_intensity = ExtrasSettings::getInstance().glassIntensity();
	ExtrasSettings::getInstance().glassIntensityChanges() | rpl::on_next([=](int value) {
		_intensity = _reduced ? value / 2 : value;
		for (auto &tile : _tiles) tile.lutSize = QSize();
		clear();
	}, _settingsLifetime);
	_timer.setSingleShot(true);
	connect(&_timer, &QTimer::timeout, this, [=] { refresh(); });
}

void ChatFrostedBackground::setAreas(std::vector<QRect> areas) {
	auto expanded = std::vector<QRect>();
	for (const auto area : areas) {
		if (area.isEmpty()) {
			continue;
		}
		const auto padded = area.marginsAdded({
			kBlurPadding, kBlurPadding, kBlurPadding, kBlurPadding
		}).intersected(_root->rect());
		if (!padded.isEmpty()
			&& std::find(expanded.begin(), expanded.end(), padded) == expanded.end()) {
			expanded.push_back(padded);
		}
	}
	if (expanded.size() == _tiles.size()
		&& std::equal(expanded.begin(), expanded.end(), _tiles.begin(),
			[](QRect area, const Tile &tile) { return area == tile.area; })) {
		return;
	}
	auto tiles = std::vector<Tile>();
	for (const auto area : expanded) {
		const auto i = std::find_if(_tiles.begin(), _tiles.end(),
			[=](const Tile &tile) { return tile.area == area; });
		tiles.push_back(i != _tiles.end() ? std::move(*i) : Tile{ area });
	}
	_tiles = std::move(tiles);
	invalidate();
}

void ChatFrostedBackground::invalidate(QRect area) {
	auto dirty = false;
	for (auto &tile : _tiles) {
		if (area.isEmpty() || tile.area.intersects(area)) {
			tile.dirty = true;
			tile.captured = false;
		}
		dirty |= tile.dirty;
	}
	if (dirty && !_timer.isActive() && _root->isVisible()) {
		_timer.start(kFrameInterval);
	}
}

void ChatFrostedBackground::clear() {
	_timer.stop();
	for (auto &tile : _tiles) {
		tile.sample = QImage();
		tile.blurred = QImage();
	}
	_changed(QRect());
	invalidate();
}

void ChatFrostedBackground::refresh() {
	if (!_root->isVisible()) {
		return;
	}
	auto changed = QRect();
	for (auto &tile : _tiles) {
		if (refreshTile(tile)) changed |= tile.area;
	}
	// 只有未随本帧绘制的区域会走到这里，需要主动重绘表面。
	if (!changed.isEmpty()) {
		_changed(changed);
	}
}

bool ChatFrostedBackground::refreshTile(Tile &tile) {
	if (!std::exchange(tile.dirty, false)) {
		return false;
	}
	const auto size = QSize(
		(tile.area.width() + kDownsample - 1) / kDownsample,
		(tile.area.height() + kDownsample - 1) / kDownsample);
	auto &sample = tile.scratch;
	if (!std::exchange(tile.captured, false)) {
		auto bounds = tile.area;
		Tile *neighbor = nullptr;
		const auto aligned = [](QRect r) {
			return !(r.x() % kDownsample || r.y() % kDownsample
				|| r.width() % kDownsample || r.height() % kDownsample);
		};
		// Only share a capture if both regions lie on the same sample grid,
		// and the union costs no more pixels than the two separate reads.
		if (aligned(bounds)) {
			for (auto &other : _tiles) {
				if (&other == &tile || !other.dirty || other.captured
					|| !aligned(other.area) || !bounds.intersects(other.area)) continue;
				const auto united = bounds.united(other.area);
				const auto pixels = [](QRect r) { return int64(r.width()) * r.height(); };
				if (pixels(united) > pixels(bounds) + pixels(other.area)) continue;
				neighbor = &other;
				bounds = united;
				break;
			}
		}
		const auto target = neighbor ? bounds.size() / kDownsample : size;
		if (sample.size() != target) sample = QImage(target, QImage::Format_RGB32);
		sample.fill(_root->palette().color(QPalette::Window));
		{
			auto p = Painter(&sample);
			p.scale(double(target.width()) / bounds.width(), double(target.height()) / bounds.height());
			p.translate(-bounds.topLeft());
			if (!_capture(p, bounds)) {
				const auto changed = !tile.blurred.isNull();
				tile.sample = QImage();
				tile.blurred = QImage();
				return changed;
			}
		}
		if (neighbor) {
			const auto crop = [&](QRect r) {
				return sample.copy(QRect((r.topLeft() - bounds.topLeft()) / kDownsample,
					r.size() / kDownsample));
			};
			neighbor->scratch = crop(neighbor->area);
			neighbor->captured = true;
			sample = crop(tile.area);
		}
	}
	// RGB32 captures are tightly packed. Compare their bytes without
	// converting pixel formats or comparing auxiliary image metadata.
	if (sample.size() == tile.sample.size()
		&& !std::memcmp(sample.constBits(), tile.sample.constBits(), sample.sizeInBytes())) {
		return false;
	}
	tile.sample.swap(sample);
	const auto radius = (_intensity * kBlurRadius + 25) / 50;
	tile.blurred = radius ? Images::BlurLargeImage(tile.sample.copy(), radius) : tile.sample;
	++tile.generation;
	return true;
}

void ChatFrostedBackground::paint(QPainter &p, QRect area, QColor tint) {
	QElapsedTimer elapsed;
	elapsed.start();
	const auto i = std::find_if(_tiles.begin(), _tiles.end(),
		[=](const Tile &tile) { return tile.area.contains(area); });
	if (i != _tiles.end() && i->dirty && _root->isVisible()) {
		[[maybe_unused]] const auto changed = refreshTile(*i);
		if (std::none_of(_tiles.begin(), _tiles.end(),
				[](const Tile &tile) { return tile.dirty; })) {
			_timer.stop();
		}
	}
	if (i == _tiles.end() || i->blurred.isNull() || !_intensity) {
		p.fillRect(area, tint);
		return;
	}
	p.save();
	p.setClipRect(area, Qt::IntersectClip);
	p.setRenderHint(QPainter::SmoothPixmapTransform);
	p.setRenderHint(QPainter::Antialiasing);

	// High-performance cached Apple Liquid Glass SDF optical refraction:
	// 1) Zero-allocation cached QImage blit when backdrop & geometry are unchanged;
	// 2) Precomputed bezel-only SDF LUT eliminates per-frame hypot/exp/pow/SDF calls during 60fps scrolling.
	const auto tileRect = QRectF(i->area);
	const auto darkTint = (tint.lightness() < 128);
	if (!i->sample.isNull() && area.width() >= 16 && area.height() >= 16) {
		const auto sw = std::max(1, (area.width() + kDownsample - 1) / kDownsample);
		const auto sh = std::max(1, (area.height() + kDownsample - 1) / kDownsample);
		const auto fullPill = (area.height() <= 72);
		const auto tintKey = tint.rgba();
		auto useScaled = false;

		if (i->refractedGeneration != i->generation
			|| i->refractedArea != area
			|| i->refractedTint != tintKey
			|| i->refracted.size() != QSize(sw, sh)) {
			if (i->refracted.size() != QSize(sw, sh)) {
				i->refracted = QImage(sw, sh, QImage::Format_RGB32);
			}
			// Rebuild static bezel LUT only when capsule dimensions change.
			if (i->lutSize != QSize(sw, sh) || i->lutFullPill != fullPill) {
				i->lutSize = QSize(sw, sh);
				i->lutFullPill = fullPill;
				i->bezelLut.clear();
				const auto hx = sw * 0.5f;
				const auto hy = sh * 0.5f;
				const auto rad = fullPill
					? std::min(hx, hy)
					: std::min(std::min(hx, hy), 24.0f / kDownsample);
				const auto bevel = std::clamp(std::min(hx, hy) * 0.48f, 5.0f, 16.0f);
				const auto strength = _intensity / 50.0f;
				const auto maxBend = 26.0f * strength;
				const auto dispersion = 0.06f * strength;
				i->bezelLut.reserve(size_t((sw + sh) * bevel));
				for (auto y = 0; y < sh; ++y) {
					const auto py = (y + 0.5f) - hy;
					for (auto x = 0; x < sw; ++x) {
						const auto px = (x + 0.5f) - hx;
						const auto d = sdRoundedBox(px, py, hx, hy, rad);
						const auto distIn = std::max(0.0f, -d);
						if (distIn >= bevel) {
							continue;
						}
						const auto eps = 0.75f;
						auto nx = sdRoundedBox(px + eps, py, hx, hy, rad)
							- sdRoundedBox(px - eps, py, hx, hy, rad);
						auto ny = sdRoundedBox(px, py + eps, hx, hy, rad)
							- sdRoundedBox(px, py - eps, hx, hy, rad);
						const auto nl = std::hypot(nx, ny);
						if (nl > 1e-4f) {
							nx /= nl;
							ny /= nl;
						}
						const auto t = std::clamp(1.0f - distIn / bevel, 0.0f, 1.0f);
						const auto bend = t * t * t * maxBend;
						const auto ringFactor = std::exp(-std::pow((distIn - 1.6f) / std::max(0.1f, strength), 2.0f));
						i->bezelLut.push_back(BezelEntry{
							.x = uint16_t(x),
							.y = uint16_t(y),
							.dxR = nx * bend * (1.f + dispersion),
							.dyR = ny * bend * (1.f + dispersion),
							.dxG = nx * bend,
							.dyG = ny * bend,
							.dxB = nx * bend * (1.f - dispersion),
							.dyB = ny * bend * (1.f - dispersion),
							.mixW = std::clamp(t * 1.35f, 0.0f, 1.0f),
							.darkRingDark = strength * ringFactor * 16.0f,
							.darkRingLight = strength * ringFactor * 12.0f,
						});
					}
				}
			}

			const auto scaleX = float(i->sample.width()) / std::max(1.0f, float(i->area.width()));
			const auto scaleY = float(i->sample.height()) / std::max(1.0f, float(i->area.height()));
			const auto offX = float(area.left() - i->area.left()) * scaleX;
			const auto offY = float(area.top() - i->area.top()) * scaleY;
			const auto hasBlur = !i->blurred.isNull()
				&& i->blurred.size() == i->sample.size();
			const auto &centerImg = hasBlur ? i->blurred : i->sample;

			// Fast flat interior pass (pure scanline copy + slight crystal lift, zero SDF math).
			const auto cw = centerImg.width();
			const auto ch = centerImg.height();
			const auto boostNum = darkTint ? 266 : 264; // ~1.04 / 1.03 fixed-point (/256)
			const auto firstX = int(offX + 0.5f);
			const auto firstY = int(offY + 0.5f);
			const auto lastX = cw - 1;
			for (auto y = 0; y < sh; ++y) {
				auto *dst = reinterpret_cast<QRgb*>(i->refracted.scanLine(y));
				const auto sy = std::min(firstY + y, ch - 1);
				const auto *srcRow = reinterpret_cast<const QRgb*>(centerImg.constScanLine(sy));
				for (auto x = 0; x < sw; ++x) {
					const auto sx = std::min(firstX + x, lastX);
					const auto c = srcRow[sx];
					const auto r = std::min(255, ((qRed(c) * boostNum) >> 8) + 4);
					const auto g = std::min(255, ((qGreen(c) * boostNum) >> 8) + 4);
					const auto b = std::min(255, ((qBlue(c) * boostNum) >> 8) + 5);
					dst[x] = qRgb(r, g, b);
				}
			}

			// Bezel-only physical Snell refraction pass via precomputed LUT.
			for (const auto &e : i->bezelLut) {
				const auto sx0 = offX + e.x + 0.5f;
				const auto sy0 = offY + e.y + 0.5f;
				const auto cR = sampleBilinear<16>(i->sample, sx0 - e.dxR, sy0 - e.dyR);
				const auto cG = sampleBilinear<8>(i->sample, sx0 - e.dxG, sy0 - e.dyG);
				const auto cB = sampleBilinear<0>(i->sample, sx0 - e.dxB, sy0 - e.dyB);
				const auto core = sampleBilinear(centerImg, sx0, sy0);
				const auto invW = 1.0f - e.mixW;
				const auto r = qRed(core) * invW + qRed(cR) * e.mixW;
				const auto g = qGreen(core) * invW + qGreen(cG) * e.mixW;
				const auto b = qBlue(core) * invW + qBlue(cB) * e.mixW;
				const auto darkRing = darkTint ? e.darkRingDark : e.darkRingLight;
				auto *dst = reinterpret_cast<QRgb*>(i->refracted.scanLine(e.y));
				dst[e.x] = qRgb(
					std::clamp(int(r * 1.04f + 2.0f - darkRing), 0, 255),
					std::clamp(int(g * 1.04f + 2.0f - darkRing), 0, 255),
					std::clamp(int(b * 1.05f + 3.0f - darkRing), 0, 255));
			}

			i->refractedGeneration = i->generation;
			i->refractedArea = area;
			i->refractedTint = tintKey;
			i->scaledValid = false;
		} else if (p.deviceTransform().type() <= QTransform::TxTranslate
				&& int64(area.width()) * area.height() <= 512 * 1024) {
			// Build only on reuse. Moving surfaces keep the downsampled path.
			if (!i->scaledValid) {
				if (i->scaled.size() != area.size()) {
					i->scaled = QImage(area.size(), QImage::Format_RGB32);
				}
				auto cached = QPainter(&i->scaled);
				cached.setRenderHint(QPainter::SmoothPixmapTransform);
				cached.drawImage(QRectF(i->scaled.rect()), i->refracted);
				i->scaledValid = true;
			}
			useScaled = true;
		}
		if (useScaled) p.drawImage(area.topLeft(), i->scaled);
		else p.drawImage(QRectF(area), i->refracted);
	} else {
		p.drawImage(tileRect, i->blurred);
	}

	// Ultra-light neutral veil so the glass stays crystal clear while preserving icon/text legibility.
	tint.setAlphaF(tint.alphaF() * (darkTint ? kDarkTintOpacity : kLightTintOpacity));
	p.fillRect(area, tint);
	p.restore();
	if (!_reduced) {
		_slowFrames = elapsed.elapsed() > kFrameInterval ? _slowFrames + 1 : 0;
		if (_slowFrames >= 3) {
			_reduced = true;
			LOG(("RuriGram: reducing glass after 3 slow paints"));
			QTimer::singleShot(0, this, [=] {
				_intensity = ExtrasSettings::getInstance().glassIntensity() / 2;
				for (auto &tile : _tiles) tile.lutSize = QSize();
				clear();
			});
		}
	}
}

} // namespace ExtrasUi
