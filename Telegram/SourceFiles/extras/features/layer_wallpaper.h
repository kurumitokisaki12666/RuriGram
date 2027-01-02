#pragma once

#include <QtWidgets/QWidget>
#include <QtCore/QVariant>
#include <QtGui/QPainterPath>
#include <QtGui/QPainter>

// The patched UI library can paint a layer without depending on application types.
namespace RuriLayer {
enum class Surface { All, Chat, Search, Settings, Box, Menu, Empty, Sidebar, Drawer, Count };
inline void mark(QWidget *widget, Surface surface) {
	widget->setProperty("ruriSurface", int(surface));
}
using Paint = bool (*)(QPainter &, const QWidget *, QRect, Surface);
inline Paint resolver = nullptr;

inline bool paint(QPainter &p, const QWidget *widget, QRect area, Surface kind = Surface::Count) {
	return widget && resolver && !area.isEmpty() && resolver(p, widget, area, kind);
}

inline bool rounded(QPainter &p, const QWidget *widget, QRect area, int radius) {
	QPainterPath path;
	path.addRoundedRect(area, radius, radius);
	p.save();
	p.setRenderHint(QPainter::Antialiasing);
	p.setClipPath(path, Qt::IntersectClip);
	const auto result = paint(p, widget, area);
	p.restore();
	return result;
}
} // namespace RuriLayer
