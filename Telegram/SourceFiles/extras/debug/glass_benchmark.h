#pragma once

// Only the Windows CI checkout generates the renamed baseline header.
#include "extras/ui/components/chat_frosted_background.h"
#include "extras/debug/glass_baseline.generated.h"
#include <QtCore/QElapsedTimer>
#include <QtCore/QFile>
#include <QtCore/QTextStream>
#include <QtWidgets/QApplication>

namespace ExtrasDebug {
template <typename Glass>
QImage MeasureGlass(QTextStream &out, QString version, QSize size, bool scroll) {
	auto root = QWidget();
	root.setAttribute(Qt::WA_DontShowOnScreen);
	root.resize(size);
	root.show();
	const auto width = size.width();
	const auto height = size.height();
	const auto left = QRect(24, height - 128, width / 2 - 24, 80);
	const auto right = QRect(width / 2 + 4, height - 128, width / 2 - 28, 80);
	auto frame = 0;
	auto captures = 0;
	auto glass = Glass(&root, [&](Painter &p, QRect area) {
		++captures;
		p.fillRect(area, root.palette().window());
		for (auto x = (area.left() / 40 - 1) * 40; x < area.right(); x += 40) {
			p.fillRect(x + (scroll ? frame % 40 : 0), area.y(), 18, area.height(),
				root.palette().highlight());
		}
		return true;
	}, [](auto... unused) { (void)sizeof...(unused); });
	glass.setAreas({ left, right });
	auto image = QImage(size, QImage::Format_RGB32);
	image.fill(root.palette().window().color());
	auto painter = QPainter(&image);
	auto times = std::vector<qint64>();
	for (; frame < 132; ++frame) {
		if (frame == 12) captures = 0;
		auto timer = QElapsedTimer();
		timer.start();
		glass.invalidate();
		glass.paint(painter, left, root.palette().window().color());
		glass.paint(painter, right, root.palette().window().color());
		if (frame >= 12) times.push_back(timer.nsecsElapsed());
	}
	painter.end();
	std::sort(times.begin(), times.end());
	out << "| " << version << " | " << width << "×" << height
		<< " | " << (scroll ? "scroll" : "static") << " | " << captures
		<< " | " << times[59] / 1000000. << " | " << times[113] / 1000000. << " |\n";
	return image.copy(left.united(right));
}

inline int BenchmarkGlass(int argc, char **argv) {
	QApplication app(argc, argv);
	QFile file(u"glass-benchmark.md"_q);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return 21;
	QTextStream out(&file);
	out << "### QPainter synthetic two-surface test, 120 samples after 12 warmups\n"
		<< "CPU raster painting only. Does not measure whole-window FPS.\n\n"
		<< "| Code | Size | Source | Captures | Median ms | P95 ms |\n"
		<< "|---|---|---|---:|---:|---:|\n";
	auto differences = 0;
	for (const auto size : { QSize(1920, 1080), QSize(2560, 1440), QSize(3840, 2160) }) {
		for (const auto scroll : { false, true }) {
			const auto reference = MeasureGlass<GlassBaseline::ChatFrostedBackground>(out, u"0.1.1"_q, size, scroll);
			const auto candidate = MeasureGlass<ExtrasUi::ChatFrostedBackground>(out, u"branch"_q, size, scroll);
			if (reference != candidate) ++differences;
		}
	}
	out << "\nFinal images differing from baseline: " << differences << " / 6.\n";
	return 0;
}
} // namespace ExtrasDebug
