#include "extras/extras_infra.h"
#include "extras/features/layer_wallpaper.h"
#include "extras/features/sidebar_wallpaper.h"
#include "core/application.h"
#include "window/window_controller.h"

#include "extras/extras_lang.h"
#include "extras/extras_settings.h"
#include "extras/extras_ui_settings.h"
#include "extras/extras_worker.h"
#include "extras/data/extras_database.h"
#ifdef _DEBUG
#include "extras/debug/debug_server.h"
#endif
#include "extras/features/window_material/window_material.h"
#include "extras/ui/controls/click_feedback.h"
#include "ui/style/style_widget_color.h"
#include "features/translator/extras_translator.h"
#include "lang/lang_keys.h"
#include "ui/chat/chat_style_radius.h"
#include "utils/rc_manager.h"

#include <QtCore/QMap>
#include <QtCore/QSet>
#include <QtWidgets/QApplication>
#include <QtGui/QFontDatabase>

#ifdef Q_OS_WIN
#include "extras/utils/windows_utils.h"

#include <private/qguiapplication_p.h>
#include <qpa/qplatformfontdatabase.h>
#include <qpa/qplatformintegration.h>
#endif

namespace ExtrasInfra {
namespace {

#ifdef Q_OS_WIN
// Qt 先试 Tahoma、系统字体、地区字体直到 Segoe UI Symbol，再按字母遍历全部字体且最多 256 个。
// 保留这段头部，后接系统自带的语种字体，让它们排在字母序之前。
[[nodiscard]] QStringList windowsFallbacks() {
	const auto database = QGuiApplicationPrivate::platformIntegration()->fontDatabase();
	constexpr auto script = QFontDatabasePrivate::Script_Common;
	auto result = database->fallbacksForFamily(
		u"Open Sans"_q,
		QFont::StyleNormal,
		QFont::AnyStyle,
		script);
	result = result.mid(0, result.indexOf(u"Segoe UI Symbol"_q) + 1);
	const auto installed = QFontDatabase().families();
	for (const auto &family : {
		u"Segoe UI Historic"_q,
		u"Leelawadee UI"_q,
		u"Javanese Text"_q,
		u"Myanmar Text"_q,
		u"Gadugi"_q,
		u"Microsoft Himalaya"_q,
		u"Microsoft New Tai Lue"_q,
		u"Microsoft PhagsPa"_q,
		u"Microsoft Tai Le"_q,
		u"Microsoft Yi Baiti"_q,
		u"Mongolian Baiti"_q,
		u"Segoe UI"_q,
		u"Sylfaen"_q,
		u"MV Boli"_q,
		u"Cambria Math"_q,
		u"Sans Serif Collection"_q,
	}) {
		if (installed.contains(family)) {
			result.push_back(family);
		}
	}
	return result;
}
#endif

} // namespace

void initFontFallbacks() {
	// 字体加载后、创建界面字体前注册，覆盖系统字体与自定义字体。
	auto fallbacks = QStringList(u"Noto Sans Bamum"_q);
#ifdef Q_OS_WIN
	fallbacks += windowsFallbacks();
#endif
	LOG(("Font Fallbacks: %1").arg(fallbacks.join(u", "_q)));
	for (const auto &family : QFontDatabase().families()) {
		for (const auto &fallback : fallbacks) {
			if (fallback != family) {
				QFont::insertSubstitution(family, fallback);
			}
		}
	}
}

void initLang() {
	ExtrasLanguage::init();
}

void initUiSettings() {
	const auto &settings = ExtrasSettings::getInstance();

	ExtrasUiSettings::setMonoFont(settings.monoFont());
	ExtrasUiSettings::setWideMultiplier(settings.wideMultiplier());
	ExtrasUiSettings::setMaterialSwitches(true);
	ExtrasUiSettings::setAvatarCorners(settings.avatarCorners());
	// Compose into the actual paint device. Never expose the desktop through
	// WA_OpaquePaintEvent widgets, including menu children and box contents.
	static rpl::lifetime wallpaperLifetime;
	const auto refresh = [] {
		ExtrasFeatures::SidebarWallpaper::state().changes.fire({});
		// Updating just the window skips opaque descendants.
		for (auto widget : QApplication::allWidgets()) {
			if (widget->isVisible() && (widget->isWindow()
					|| widget->testAttribute(Qt::WA_OpaquePaintEvent))) {
				widget->update();
			}
		}
	};
	settings.wallpaperAdjustmentsValue() | rpl::on_next([=](const std::vector<int> &data) {
		namespace Wall = ExtrasFeatures::SidebarWallpaper;
		auto &sources = Wall::surfaceSources();
		for (auto i = 0; i < int(sources.size()); ++i) {
			sources[i].crop = Wall::readCrop(data, Wall::Surface(i));
		}
		Wall::state().cachedPixmap = QPixmap();
		refresh();
	}, wallpaperLifetime);
	settings.wallpaperPathsValue() | rpl::on_next([=](const std::vector<QString> &paths) {
		namespace Wall = ExtrasFeatures::SidebarWallpaper;
		auto &sources = Wall::surfaceSources();
		// Group identical paths. Copies of QImage share their decoded buffer.
		auto loaded = QMap<QString, QImage>();
		for (const auto &source : sources) {
			if (!source.image.isNull()) loaded.insert(source.path, source.image);
		}
		auto pending = QSet<QString>();
		for (auto i = 0; i < int(sources.size()); ++i) {
			auto &source = sources[i];
			source.path = i < int(paths.size()) ? paths[i] : QString();
			source.image = loaded.value(source.path);
			if (!source.path.isEmpty() && source.image.isNull()) pending.insert(source.path);
		}
		for (const auto &path : pending) {
			crl::async([=] {
				auto reader = QImageReader(path);
				reader.setAutoTransform(true);
				const auto size = reader.size();
				if (std::max(size.width(), size.height()) > 4096) {
					reader.setScaledSize(size.scaled(4096, 4096, Qt::KeepAspectRatio));
				}
				const auto image = reader.read();
				crl::on_main([=] {
					if (image.isNull()) return;
					for (auto &source : Wall::surfaceSources()) {
						if (source.path == path) source.image = image;
					}
					refresh();
				});
			});
		}
		refresh();
	}, wallpaperLifetime);
	using Surface = RuriLayer::Surface;
	RuriLayer::resolver = [](QPainter &p, const QWidget *widget, QRect area, Surface kind) {
		namespace Wall = ExtrasFeatures::SidebarWallpaper;
		if (Core::App().passcodeLocked()) return false;
		auto host = widget;
		if (kind == Surface::Count) {
			while (true) {
				const auto mark = host->property("ruriSurface").toInt();
				if (mark > 0 && mark < int(Surface::Count)) {
					kind = Surface(mark);
					break;
				}
				if (host->isWindow() || !host->parentWidget()) break;
				host = host->parentWidget();
			}
			if (kind == Surface::Count) kind = Surface::Box;
		}
		if (host->size().isEmpty()) return false;
		auto image = Wall::overrideImage(kind);
		if (image.isNull()) {
			if (kind == Surface::Chat) {
				if (Wall::surfaceSources()[int(kind)].crop == Wall::readCrop({}, kind)) return false;
			} else if (!Wall::isActive()) {
				return false;
			}
			const auto &wall = Wall::state();
			if (kind == Surface::Chat || wall.mode == Wall::Mode::SharedWithChat) {
				auto window = Core::App().findWindow(widget->window());
				for (auto owner = widget->window()->parentWidget(); !window && owner;
						owner = owner->window()->parentWidget()) {
					window = Core::App().findWindow(owner);
				}
				const auto controller = window ? window->sessionController() : nullptr;
				if (!controller) return false;
				image = controller->currentChatTheme()->background().prepared;
			} else {
				image = wall.customImage;
			}
		}
		if (image.isNull()) return false;
		// A single composited backing per surface, shared by all its children.
		struct Cache {
			QPixmap pixels;
			QSize size;
			qreal ratio = 0.;
			qint64 key = 0;
			QColor tint;
			Wall::Crop crop;
		};
		static std::array<Cache, int(Surface::Count)> caches;
		auto &cache = caches[int(kind)];
		const auto ratio = host->devicePixelRatioF();
		const auto tint = st::windowBg->c;
		const auto crop = Wall::surfaceSources()[int(kind)].crop;
		if (cache.size != host->size() || cache.key != image.cacheKey()
				|| cache.ratio != ratio || cache.tint != tint || cache.crop != crop) {
			cache.crop = crop;
			cache.size = host->size();
			cache.ratio = ratio;
			cache.tint = tint;
			cache.key = image.cacheKey();
			cache.pixels = QPixmap(cache.size * ratio);
			cache.pixels.setDevicePixelRatio(ratio);
			cache.pixels.fill(tint);
			auto cp = QPainter(&cache.pixels);
			Wall::paintImageWithCrop(cp, image, cache.size, crop.x, crop.y, crop.zoom);
			auto mask = tint;
			mask.setAlphaF(crop.mask / 100.);
			cp.fillRect(host->rect(), mask);
		}
		if (cache.pixels.isNull()) return false;
		p.save();
		p.setClipRect(area, Qt::IntersectClip);
		p.fillRect(area, tint);
		p.drawPixmap(-widget->mapTo(host, QPoint()), cache.pixels);
		p.restore();
		return true;
	};
	Ui::SetWidgetColorResolver(ExtrasFeatures::WindowMaterial::widgetColor);
	ExtrasUiSettings::setDialogTitle([] {
		return tr::extras_DialogDetailsTitle(tr::now);
	});
	Ui::SetAppliedBubbleRadius(settings.messageBubbleRadius());
}

void initDatabase() {
	Database::initialize();
}

void initWorker() {
	ExtrasWorker::initialize();
}

void initRCManager() {
	RCManager::getInstance().start();
}

void initTranslator() {
	Extras::Translator::TranslateManager::init();
}

void initIcon() {
#ifdef Q_OS_WIN
	reloadAppIconFromTaskBar();
#endif
}

void initDebugServer() {
#ifdef _DEBUG
	ExtrasDebug::StartServer();
#endif
}

void init() {
	initLang();
	initDatabase();
	initUiSettings();
	ExtrasUi::initClickFeedback();
	initIcon();
	initWorker();
	initRCManager();
	initTranslator();
	initDebugServer();
}

}
