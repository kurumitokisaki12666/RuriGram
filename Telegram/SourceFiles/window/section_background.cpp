#include "extras/features/sidebar_wallpaper.h"
#include "window/section_background.h"

#include "extras/features/window_material/window_material.h"
#include "window/section_widget.h"

namespace Window {

void PaintSectionBackground(
		not_null<AbstractSectionWidget*> section,
		not_null<Ui::ChatTheme*> theme,
		not_null<QWidget*> target,
		QRect clip) {
	namespace Wall = ExtrasFeatures::SidebarWallpaper;
	const auto kind = RuriLayer::Surface::Chat;
	if (!Wall::overrideImage(kind).isNull()
			|| Wall::surfaceSources()[int(kind)].crop != Wall::readCrop({}, kind)) {
		auto painter = QPainter(target.get());
		if (RuriLayer::paint(painter, target.get(), clip, RuriLayer::Surface::Chat)) return;
	}
	if (ExtrasFeatures::WindowMaterial::isActive(section.get())) {
		return;
	}
	SectionWidget::PaintBackground(section->controller(), theme, target, clip);
}

} // namespace Window
