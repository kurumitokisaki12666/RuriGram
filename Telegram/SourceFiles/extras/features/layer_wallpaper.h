#pragma once

#include <QtWidgets/QWidget>
#include <QtGui/QPainter>

// The patched UI library can paint a layer without depending on application types.
namespace RuriLayer {
using Paint = bool (*)(QPainter &, const QWidget *, QRect);
inline Paint resolver = nullptr;

inline bool paint(QPainter &p, const QWidget *widget, QRect area) {
	return widget && resolver && !area.isEmpty() && resolver(p, widget, area);
}
} // namespace RuriLayer
