#include "extras/ui/settings/settings_appearance.h"

#include "lang_auto.h"
#include "core/file_utilities.h"
#include "main/main_app_config.h"
#include "extras/extras_settings.h"
#include "extras/extras_ui_settings.h"
#include "extras/features/custom_logo/custom_logo.h"
#include "extras/features/sidebar_wallpaper.h"
#include "extras/ui/boxes/font_selector.h"
#include "extras/ui/components/avatar_corners_preview.h"
#include "extras/ui/components/drawer_menu.h"
#include "extras/ui/settings/extras_builder.h"
#include "extras/ui/settings/settings_extras_utils.h"
#include "extras/ui/settings/settings_main.h"
#include "extras/ui/settings/settings_window_material.h"
#include "settings/sections/settings_chat.h"
#include "inline_bots/bot_attach_web_view.h"
#include "main/main_session.h"
#include "mainwindow.h"
#include "settings/settings_builder.h"
#include "settings/settings_common.h"
#include "styles/style_extras_icons.h"
#include "styles/style_extras_styles.h"
#include "styles/style_dialogs.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"
#include "styles/style_widgets.h"
#include "styles/style_wallet.h"
#include "styles/style_window.h"
#include "ui/painter.h"
#include "ui/boxes/single_choice_box.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/checkbox.h"
#include <QtCore/QFileInfo>
#include "ui/widgets/continuous_sliders.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/padding_wrap.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"

#include <QtGui/QMouseEvent>
#include <QtGui/QPainterPath>
#include <cmath>

namespace Settings {

using namespace Builder;
using namespace ExtrasBuilder;

namespace {

// Keep slot indices stable: 0 is the legacy global override from 0.1.3.
namespace Wall = ExtrasFeatures::SidebarWallpaper;
using Surface = RuriLayer::Surface;
constexpr auto kSurfaces = int(Surface::Count);
const std::array<QString, kSurfaces> &wallpaperNames() {
	static const std::array<QString, kSurfaces> names = {
		u"全部"_q, u"聊天"_q, u"搜索"_q, u"设置"_q, u"资料与弹窗"_q,
		u"右键菜单"_q, u"未选中聊天"_q, u"会话列表"_q, u"账号与主菜单"_q,
	};
	return names;
}

struct WallpaperDraft {
	std::vector<QString> paths = ExtrasSettings::getInstance().wallpaperPaths();
	std::array<Wall::Crop, kSurfaces> crops;
	std::array<QImage, kSurfaces> images;
	std::vector<int> selected;
	int current = 0;
	bool loading = false;
	bool dragging = false;
	QPoint last;
	QSize frame;

	WallpaperDraft() {
		paths.resize(kSurfaces);
		const auto &values = ExtrasSettings::getInstance().wallpaperAdjustments();
		for (auto i = 0; i < kSurfaces; ++i) {
			crops[i] = Wall::readCrop(values, Surface(i));
			images[i] = Wall::overrideImage(Surface(i));
			if (i && !paths[0].isEmpty()) paths[i] = paths[0];
		}
		paths[0].clear();
	}
	void save() {
		auto values = std::vector<int>();
		for (const auto &crop : crops) {
			values.insert(values.end(), {
				qRound(crop.x * 1000), qRound(crop.y * 1000),
				qRound(crop.zoom * 100), crop.mask });
		}
		ExtrasSettings::getInstance().setWallpaperLayout(paths, std::move(values));
	}
};

void editWallpaperBox(
		not_null<Ui::GenericBox*> box,
		not_null<Window::SessionController*> controller,
		std::vector<int> selected) {
	controller->lifetime().add(crl::guard(box, [=] { box->closeBox(); }));
	const auto draft = box->lifetime().make_state<WallpaperDraft>();
	draft->selected = std::move(selected);
	draft->current = draft->selected.front();
	box->setWidth(st::boxWideWidth);
	box->setTitle(rpl::single(u"壁纸预览与微调"_q));
	const auto label = box->addRow(object_ptr<Ui::FlatLabel>(
		box, rpl::single(QString()), st::boxLabel));
	const auto preview = box->addRow(object_ptr<Ui::FixedHeightWidget>(
		box, style::ConvertScale(172)));
	preview->setCursor(Qt::OpenHandCursor);
	const auto imageFor = [=](int i) -> QImage {
		if (!draft->paths[i].isEmpty()) return draft->images[i];
		if (Surface(i) != Surface::Chat && Wall::mode() == Wall::Mode::CustomImage) {
			return Wall::state().customImage;
		}
		return controller->currentChatTheme()->background().prepared;
	};
	preview->paintRequest() | rpl::on_next([=] {
		const auto i = draft->current;
		const auto kind = Surface(i);
		const auto aspect = (kind == Surface::Sidebar || kind == Surface::Drawer)
			? QSize(4, 9) : (kind == Surface::Box || kind == Surface::Menu)
			? QSize(3, 4) : (kind == Surface::Search) ? QSize(2, 3) : QSize(16, 10);
		draft->frame = aspect.scaled(preview->size(), Qt::KeepAspectRatio);
		auto bounds = QRect(QPoint(), draft->frame);
		bounds.moveCenter(preview->rect().center());
		auto p = Painter(preview);
		p.setRenderHint(QPainter::Antialiasing);
		auto path = QPainterPath();
		path.addRoundedRect(bounds, st::boxRadius, st::boxRadius);
		p.setClipPath(path);
		p.fillRect(bounds, st::windowBg->c);
		p.translate(bounds.topLeft());
		const auto &crop = draft->crops[i];
		Wall::paintImageWithCrop(p, imageFor(i), bounds.size(), crop.x, crop.y, crop.zoom);
		auto mask = st::windowBg->c;
		mask.setAlphaF(crop.mask / 100.);
		p.fillRect(QRect(QPoint(), bounds.size()), mask);
	}, preview->lifetime());
	preview->events() | rpl::on_next([=](not_null<QEvent*> event) {
		if (event->type() == QEvent::MouseButtonPress) {
			draft->last = static_cast<QMouseEvent*>(event.get())->pos();
			draft->dragging = true;
			preview->setCursor(Qt::ClosedHandCursor);
		} else if (event->type() == QEvent::MouseButtonRelease) {
			draft->dragging = false;
			preview->setCursor(Qt::OpenHandCursor);
		} else if (event->type() == QEvent::MouseMove && draft->dragging) {
			const auto pos = static_cast<QMouseEvent*>(event.get())->pos();
			const auto delta = pos - draft->last;
			draft->last = pos;
			const auto size = imageFor(draft->current).size();
			if (size.isEmpty()) return;
			auto &crop = draft->crops[draft->current];
			const auto frame = draft->frame;
			const auto scale = crop.zoom * std::max(
				qreal(frame.width()) / size.width(), qreal(frame.height()) / size.height());
			const auto dx = size.width() * scale - frame.width();
			const auto dy = size.height() * scale - frame.height();
			if (dx > 1.) crop.x = std::clamp(crop.x - delta.x() / dx, 0., 1.);
			if (dy > 1.) crop.y = std::clamp(crop.y - delta.y() / dy, 0., 1.);
			preview->update();
		}
	}, preview->lifetime());
	const auto details = box->addRow(object_ptr<Ui::FlatLabel>(
		box, rpl::single(QString()), st::boxLabel));
	const auto slider = [=] {
		const auto result = box->addRow(
			object_ptr<Ui::MediaSlider>(box, st::defaultContinuousSlider),
			QMargins(st::boxRowPadding.left(), st::boxLittleSkip,
				st::boxRowPadding.right(), st::boxLittleSkip));
		result->resize(result->width(), st::defaultContinuousSlider.seekSize.height());
		return result;
	};
	const auto zoom = slider();
	const auto maskLabel = box->addRow(object_ptr<Ui::FlatLabel>(
		box, rpl::single(QString()), st::boxLabel));
	const auto mask = slider();
	const auto refresh = [=] {
		const auto i = draft->current;
		const auto &crop = draft->crops[i];
		const auto filename = draft->paths[i].isEmpty()
			? u"跟随默认背景"_q : QFileInfo(draft->paths[i]).fileName();
		label->setText(u"%1  ·  %2"_q.arg(wallpaperNames()[i],
			draft->loading ? u"正在读取图片…"_q : filename));
		details->setText(u"缩放 %1%　拖动预览图调整位置"_q.arg(qRound(crop.zoom * 100)));
		maskLabel->setText(u"主题色遮罩 %1%"_q.arg(crop.mask));
		zoom->setValue((crop.zoom - 1.) / 1.5);
		mask->setValue(crop.mask / 95.);
		preview->update();
	};
	zoom->setPseudoDiscrete(31, [](int i) { return 100 + 5 * i; }, 100, [=](int value) {
		draft->crops[draft->current].zoom = value / 100.;
		refresh();
	});
	mask->setPseudoDiscrete(96, [](int i) { return i; }, 0, [=](int value) {
		draft->crops[draft->current].mask = value;
		refresh();
	});
	const auto addAction = [=](QString title, Fn<void()> callback) {
		const auto button = box->addRow(object_ptr<Ui::SettingsButton>(
			box, rpl::single(std::move(title)), st::settingsButtonNoIcon));
		button->setClickedCallback(std::move(callback));
	};
	const auto assign = [=](const QString &path, const QImage &image) {
		for (const auto i : draft->selected) {
			draft->paths[i] = path;
			draft->images[i] = image;
		}
		refresh();
	};
	addAction(u"为所选 %1 个区域选择图片…"_q.arg(int(draft->selected.size())), [=] {
		if (draft->loading) return;
		FileDialog::GetOpenPath(QPointer<QWidget>(box.get()),
			u"选择壁纸"_q, FileDialog::AllOrImagesFilter(),
			crl::guard(box, [=](const FileDialog::OpenResult &result) {
				if (result.paths.isEmpty()) return;
				const auto path = result.paths.front();
				draft->loading = true;
				refresh();
				auto done = crl::guard(box, [=](QImage image) {
					draft->loading = false;
					if (image.isNull()) {
						refresh();
						box->showToast(u"图片无法读取，请重新选择"_q);
					} else {
						assign(path, image);
					}
				});
				crl::async([=] {
					auto reader = QImageReader(path);
					reader.setAutoTransform(true);
					const auto size = reader.size();
					if (std::max(size.width(), size.height()) > 1000) {
						reader.setScaledSize(size.scaled(1000, 1000, Qt::KeepAspectRatio));
					}
					const auto image = reader.read();
					crl::on_main([=]() mutable { done(image); });
				});
			}));
	});
	if (draft->selected.size() > 1) {
		addAction(u"切换预览区域…"_q, [=] {
			auto names = std::vector<QString>();
			auto active = 0;
			for (const auto i : draft->selected) {
				if (i == draft->current) active = int(names.size());
				names.push_back(wallpaperNames()[i]);
			}
			controller->show(Box(SingleChoiceBox, SingleChoiceBoxArgs{
				.title = rpl::single(u"单独微调"_q),
				.options = names,
				.initialSelection = active,
				.callback = crl::guard(box, [=](int index) {
					draft->current = draft->selected.at(index);
					refresh();
				}),
			}), Ui::LayerOption::KeepOther);
		});
		addAction(u"将当前图片用于所选区域，保留各自构图"_q, [=] {
			const auto i = draft->current;
			if (draft->loading) return;
			if (draft->images[i].isNull() || draft->paths[i].isEmpty()) {
				box->showToast(u"请先选择一张本地图片"_q);
				return;
			}
			assign(draft->paths[i], draft->images[i]);
		});
	}
	addAction(u"重置当前区域的构图和遮罩"_q, [=] {
		draft->crops[draft->current] = Wall::readCrop({}, Surface(draft->current));
		refresh();
	});
	box->addLeftButton(rpl::single(u"恢复默认背景"_q), [=] {
		if (draft->loading) return;
		for (const auto i : draft->selected) {
			draft->crops[i] = Wall::readCrop({}, Surface(i));
		}
		assign(QString(), QImage());
	});
	box->addButton(tr::lng_settings_save(), [=] {
		if (draft->loading) return;
		draft->save();
		box->closeBox();
	});
	box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
	refresh();
}

void chooseWallpaperAreas(
		not_null<Ui::GenericBox*> box,
		not_null<Window::SessionController*> controller) {
	box->setTitle(rpl::single(u"选择壁纸区域"_q));
	box->setWidth(st::boxWideWidth);
	box->addRow(object_ptr<Ui::FlatLabel>(box,
		rpl::single(u"勾选一个或多个区域。可以共用图片，也可以分别调整构图与遮罩。"_q),
		st::boxLabel));
	const auto draft = WallpaperDraft();
	const auto all = box->addRow(object_ptr<Ui::Checkbox>(
		box, u"全部区域"_q, false, st::defaultBoxCheckbox));
	auto rows = std::vector<Ui::Checkbox*>();
	for (auto i = 1; i < kSurfaces; ++i) {
		const auto filename = QFileInfo(draft.paths[i]).fileName();
		const auto text = wallpaperNames()[i] + u"　·　"_q
			+ (filename.isEmpty() ? u"默认"_q : filename);
		auto row = object_ptr<Ui::Checkbox>(box, text, false, st::defaultBoxCheckbox);
		row->setAllowTextLines();
		rows.push_back(box->addRow(std::move(row)));
	}
	using Notify = Ui::Checkbox::NotifyAboutChange;
	all->checkedChanges() | rpl::on_next([=](bool checked) {
		for (const auto row : rows) row->setChecked(checked, Notify::DontNotify);
	}, box->lifetime());
	for (const auto row : rows) {
		row->checkedChanges() | rpl::on_next([=] {
			all->setChecked(std::all_of(rows.begin(), rows.end(),
				[](auto item) { return item->checked(); }), Notify::DontNotify);
		}, box->lifetime());
	}
	box->addButton(rpl::single(u"预览与调整"_q), [=] {
		auto selected = std::vector<int>();
		for (auto i = 0; i < int(rows.size()); ++i) {
			if (rows[i]->checked()) selected.push_back(i + 1);
		}
		if (selected.empty()) {
			box->showToast(u"请至少选择一个区域"_q);
			return;
		}
		controller->show(Box(editWallpaperBox, controller, std::move(selected)));
	});
	box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
}

void showSidebarCropBox(
		not_null<Ui::GenericBox*> box,
		not_null<Window::SessionController*> controller) {
	namespace SW = ExtrasFeatures::SidebarWallpaper;
	box->setTitle(rpl::single(u"调整默认侧栏背景"_q));

	struct CropState {
		qreal fx = SW::focusX();
		qreal fy = SW::focusY();
		qreal zoom = SW::zoom();
		bool dragging = false;
		QPoint lastPos;
	};
	const auto st = box->lifetime().make_state<CropState>();

	box->addRow(object_ptr<Ui::FlatLabel>(
		box,
		rpl::single(u"在下方预览框内按住鼠标拖动即可调整壁纸构图，配合下方滑块可放大细节。"_q),
		st::boxLabel));

	const auto preview = box->addRow(
		object_ptr<Ui::FixedHeightWidget>(box, 300),
		QMargins(st::boxRowPadding.left(), 10, st::boxRowPadding.right(), 10));
	preview->setCursor(style::cur_pointer);

	preview->paintRequest() | rpl::on_next([=] {
		auto p = Painter(preview);
		const auto r = preview->rect();
		const auto frameW = std::min(180, r.width() - 24);
		const auto frameH = r.height() - 12;
		const auto frame = QRect(
			(r.width() - frameW) / 2,
			(r.height() - frameH) / 2,
			frameW,
			frameH);
		p.setRenderHint(QPainter::Antialiasing);
		QPainterPath clip;
		clip.addRoundedRect(QRectF(frame), 16., 16.);
		p.setClipPath(clip);
		p.translate(frame.topLeft());

		const auto &swState = SW::state();
		if (swState.mode == SW::Mode::CustomImage && !swState.customImage.isNull()) {
			SW::paintImageWithCrop(p, swState.customImage, frame.size(), st->fx, st->fy, st->zoom);
		} else {
			const auto theme = controller->currentChatTheme();
			const auto &bgImg = theme->background().prepared;
			if (!bgImg.isNull()) {
				SW::paintImageWithCrop(p, bgImg, frame.size(), st->fx, st->fy, st->zoom);
			} else {
				Window::SectionWidget::PaintBackground(
					p, theme, frame.size(), QRect(QPoint(), frame.size()), false);
			}
		}
		p.translate(-frame.topLeft());
		p.setClipping(false);
		p.setPen(QPen(st::windowActiveTextFg->c, 2.0));
		p.setBrush(Qt::NoBrush);
		p.drawRoundedRect(QRectF(frame).adjusted(1., 1., -1., -1.), 16., 16.);
	}, preview->lifetime());

	preview->events() | rpl::on_next([=](not_null<QEvent*> e) {
		if (e->type() == QEvent::MouseButtonPress) {
			const auto me = static_cast<QMouseEvent*>(e.get());
			st->dragging = true;
			st->lastPos = me->pos();
		} else if (e->type() == QEvent::MouseMove && st->dragging) {
			const auto me = static_cast<QMouseEvent*>(e.get());
			const auto delta = me->pos() - st->lastPos;
			st->lastPos = me->pos();
			st->fx = std::clamp(st->fx - delta.x() / 220.0, 0.0, 1.0);
			st->fy = std::clamp(st->fy - delta.y() / 260.0, 0.0, 1.0);
			preview->update();
		} else if (e->type() == QEvent::MouseButtonRelease) {
			st->dragging = false;
		}
	}, preview->lifetime());

	const auto zoomLabel = box->addRow(object_ptr<Ui::FlatLabel>(
		box,
		rpl::single(u"缩放比例：%1%"_q.arg(int(st->zoom * 100))),
		st::boxLabel));
	const auto slider = box->addRow(
		object_ptr<Ui::MediaSlider>(box, st::defaultContinuousSlider),
		QMargins(st::boxRowPadding.left(), 4, st::boxRowPadding.right(), 10));
	slider->resize(slider->width(), st::defaultContinuousSlider.seekSize.height());
	slider->setPseudoDiscrete(
		16,
		[](int i) { return 100 + i * 10; },
		int(std::round(st->zoom * 100)),
		[=](int val) {
			st->zoom = val / 100.0;
			zoomLabel->setText(u"缩放比例：%1%"_q.arg(val));
			preview->update();
		});

	box->addButton(tr::lng_settings_save(), [=] {
		SW::setCrop(st->fx, st->fy, st->zoom);
		box->closeBox();
	});
	box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
	box->addLeftButton(rpl::single(u"重置居中"_q), [=] {
		st->fx = 0.5;
		st->fy = 0.5;
		st->zoom = 1.0;
		zoomLabel->setText(u"缩放比例：100%"_q);
		slider->setValue(0.0);
		preview->update();
	});
}

void editAppNameBox(not_null<Ui::GenericBox*> box) {
	box->setObjectName(u"customAppNameBox"_q);
	box->setTitle(tr::extras_CustomAppName());
	const auto field = box->addRow(object_ptr<Ui::InputField>(
		box,
		st::defaultInputField,
		Ui::InputField::Mode::SingleLine,
		rpl::single(u"RuriGram"_q),
		ExtrasSettings::getInstance().customAppName()));
	field->setObjectName(u"customAppNameInput"_q);
	field->selectAll();
	box->addRow(object_ptr<Ui::FlatLabel>(
		box, tr::extras_CustomAppNameDescription(), st::boxLabel));
	box->setFocusCallback([=] {
		field->setFocusFast();
	});
	const auto save = [=] {
		ExtrasSettings::getInstance().setCustomAppName(field->getLastText());
		box->closeBox();
	};
	box->addButton(tr::lng_settings_save(), save);
	box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
	box->addLeftButton(tr::extras_BoxActionReset(), [=] {
		field->setText(QString());
		field->setFocusFast();
	});
	field->submits() | rpl::on_next(save, box->lifetime());
}

QString customLogoError(ExtrasFeatures::CustomLogo::ImportError error) {
	using Error = ExtrasFeatures::CustomLogo::ImportError;
	switch (error) {
	case Error::TooLarge: return tr::extras_CustomLogoTooLarge(tr::now);
	case Error::Unreadable: return tr::extras_CustomLogoUnreadable(tr::now);
	case Error::WriteFailed: return tr::extras_CustomLogoWriteFailed(tr::now);
	case Error::None: break;
	}
	Unexpected("Custom logo import error.");
}

void editCustomLogoBox(not_null<Ui::GenericBox*> box) {
	namespace CustomLogo = ExtrasFeatures::CustomLogo;
	auto &settings = ExtrasSettings::getInstance();
	box->setObjectName(u"customLogoBox"_q);
	box->setTitle(tr::extras_CustomLogo());

	// 按左侧文件夹栏按钮的尺寸预览，未设置时显示原图标。
	const auto rail = &st::windowFiltersMainMenu;
	const auto preview = box->addRow(
		object_ptr<Ui::FixedHeightWidget>(box, rail->minHeight));
	const auto cache = preview->lifetime().make_state<QImage>();
	rpl::combine(
		settings.customLogoValue(),
		settings.customLogoTintValue()
	) | rpl::to_empty | rpl::on_next([=] {
		*cache = CustomLogo::prepare(CustomLogo::displaySize(rail->icon));
		preview->update();
	}, preview->lifetime());
	preview->paintRequest() | rpl::on_next([=] {
		auto p = QPainter(preview);
		if (cache->isNull()) {
			rail->icon.paintInCenter(p, preview->rect());
			return;
		}
		const auto size = cache->size() / cache->devicePixelRatio();
		p.drawImage(
			(preview->width() - size.width()) / 2,
			(preview->height() - size.height()) / 2,
			*cache);
	}, preview->lifetime());

	const auto tint = AddButtonWithIcon(
		box->verticalLayout(),
		tr::extras_CustomLogoTint(),
		st::settingsButtonNoIcon);
	tint->setObjectName(u"customLogoTint"_q);
	tint->toggleOn(rpl::single(settings.customLogoTint()))->toggledValue(
	) | rpl::skip(1) | rpl::on_next([](bool enabled) {
		ExtrasSettings::getInstance().setCustomLogoTint(enabled);
	}, tint->lifetime());

	box->addRow(object_ptr<Ui::FlatLabel>(
		box,
		tr::extras_CustomLogoDescription(),
		st::boxLabel));

	box->addButton(tr::extras_CustomLogoChoose(), [=] {
		FileDialog::GetOpenPath(
			box.get(),
			tr::extras_CustomLogoChoose(tr::now),
			FileDialog::ImagesOrAllFilter(),
			crl::guard(box, [=](FileDialog::OpenResult &&result) {
				if (result.paths.isEmpty()) {
					return;
				}
				const auto error = CustomLogo::importFile(
					result.paths.front());
				if (error != CustomLogo::ImportError::None) {
					box->showToast(customLogoError(error));
				}
			}));
	});
	box->addButton(tr::lng_close(), [=] { box->closeBox(); });
	box->addLeftButton(tr::extras_BoxActionReset(), [] {
		CustomLogo::reset();
	});
}

void buildCustomLogo(SectionBuilder &builder) {
	const auto controller = builder.controller();
	builder.addButton({
		.id = u"extras/customLogo"_q,
		.title = tr::extras_CustomLogo(),
		.st = &st::settingsButtonNoIcon,
		.label = ExtrasSettings::getInstance().customLogoValue()
			| rpl::map([](const QString &name) {
				return name.isEmpty()
					? tr::extras_CustomLogoDefault(tr::now)
					: tr::extras_CustomLogoCustom(tr::now);
			}),
		.onClick = [=] {
			controller->show(Box(editCustomLogoBox));
		},
	});
}

void buildAppName(SectionBuilder &builder) {
	const auto controller = builder.controller();
	builder.addButton({
		.id = u"extras/customAppName"_q,
		.title = tr::extras_CustomAppName(),
		.st = &st::settingsButtonNoIcon,
		.label = ExtrasSettings::getInstance().customAppNameValue()
			| rpl::map([] {
				return ExtrasSettings::getInstance().appDisplayName();
			}),
		.onClick = [=] {
			controller->show(Box(editAppNameBox));
		},
	});
}

bool HasDrawerBots(not_null<Window::SessionController*> controller) {
	// todo: maybe iterate through all accounts
	const auto bots = &controller->session().attachWebView();
	for (const auto &bot : bots->attachBots()) {
		if (!bot.inMainMenu || !bot.media) {
			continue;
		}
		return true;
	}
	return false;
}

void BuildAppIcon(SectionBuilder &builder, ExtrasSectionBuilder &extras) {
#if defined Q_OS_WIN || defined Q_OS_MAC
	builder.addSubsectionTitle({
		.id = u"extras/appIcon"_q,
		.title = tr::extras_AppIconHeader(),
	});
	extras.addSettingToggle({
		.id = u"extras/hideNotificationBadge"_q,
		.title = tr::extras_HideNotificationBadge(),
		.getter = &ExtrasSettings::hideNotificationBadge,
		.setter = &ExtrasSettings::setHideNotificationBadge,
	});
	builder.addSkip();
	builder.addDividerText(tr::extras_HideNotificationBadgeDescription());
	builder.addSkip();
#endif
}

void BuildAvatarCorners(SectionBuilder &builder, ExtrasSectionBuilder &extras) {
	auto *settings = &ExtrasSettings::getInstance();
	const auto controller = builder.controller();

	const auto mapRadius = [](int val)
	{
		if (val == 0) {
			return tr::extras_AvatarCornersSquare(tr::now).toUpper();
		}
		if (val == ExtrasUiSettings::kMaxAvatarCorners) {
			return tr::extras_AvatarCornersCircle(tr::now).toUpper();
		}
		return QString::number(val);
	};

	builder.add([=](const WidgetContext &ctx) -> SectionBuilder::WidgetToAdd {
		const auto container = ctx.container;
		const auto card = IsInCardGroup(container);
		auto title = object_ptr<Ui::FlatLabel>(
			container,
			tr::extras_AvatarCorners(),
			card ? st::settingsCardSubsectionTitle : st::defaultSubsectionTitle);
		const auto titleRaw = title.data();

		const auto badge = Ui::CreateChild<Ui::PaddingWrap<Ui::FlatLabel>>(
			container,
			object_ptr<Ui::FlatLabel>(
				container,
				settings->avatarCornersValue() | rpl::map(mapRadius),
				st::settingsPremiumNewBadge),
			st::extrasBetaBadgePadding);
		badge->show();
		badge->setAttribute(Qt::WA_TransparentForMouseEvents);
		badge->paintRequest() | rpl::on_next([=] {
			auto p = QPainter(badge);
			auto hq = PainterHighQualityEnabler(p);
			p.setPen(Qt::NoPen);
			p.setBrush(st::windowBgActive);
			const auto r = st::extrasBetaBadgePadding.left();
			p.drawRoundedRect(badge->rect(), r, r);
		}, badge->lifetime());

		titleRaw->geometryValue() | rpl::on_next([=](QRect geometry) {
			badge->moveToLeft(
				geometry.x()
					+ titleRaw->textMaxWidth()
					+ st::settingsPremiumNewBadgePosition.x(),
				geometry.y()
					+ (geometry.height() - badge->height()) / 2);
		}, badge->lifetime());

		return {
			.widget = std::move(title),
			.margin = (card
				? st::settingsCardSubsectionTitlePadding
				: st::defaultSubsectionTitlePadding),
		};
	}, [] {
		return SearchEntry{
			.id = u"extras/avatarCorners"_q,
			.title = tr::extras_AvatarCorners(tr::now),
		};
	});

	auto *previewRaw = static_cast<AvatarCornersPreview*>(nullptr);
	builder.add([&](const Builder::WidgetContext &ctx) -> SectionBuilder::WidgetToAdd {
		auto preview = object_ptr<AvatarCornersPreview>(
			ctx.container,
			controller);
		previewRaw = preview.data();
		const auto vMargin = st::settingsButtonNoIcon.padding
			- st::defaultDialogRow.padding;
		return {
			.widget = std::move(preview),
			.margin = QMargins(0, vMargin.top(), 0, vMargin.bottom()),
		};
	});

	extras.addSlider({
		.id = u"extras/glassIntensity"_q,
		.title = rpl::single(u"玻璃强度"_q),
		.showTitle = true,
		.steps = 101,
		.current = settings->glassIntensity(),
		.onChanged = [](int val) { ExtrasSettings::getInstance().setGlassIntensity(val); },
		.onFinalChanged = [](int val) { ExtrasSettings::getInstance().setGlassIntensity(val); },
		.formatLabel = [](int val) { return QString::number(val) + u"%"_q; },
	});

	extras.addSlider({
		.id = u"extras/avatarCornersSlider"_q,
		.title = rpl::single(QString()),
		.showTitle = false,
		.steps = ExtrasUiSettings::kMaxAvatarCorners + 1,
		.current = settings->avatarCorners(),
		.onChanged = [=](int val) {
			ExtrasSettings::getInstance().setAvatarCorners(val);
			if (previewRaw) {
				previewRaw->update();
			}
		},
		.onFinalChanged = [=](int val) {
			ExtrasSettings::getInstance().setAvatarCorners(val);
			ShowRestartPrompt(controller);
		},
	});

	extras.addSettingToggle({
		.id = u"extras/singleCornerRadius"_q,
		.title = tr::extras_SingleCornerRadius(),
		.getter = &ExtrasSettings::singleCornerRadius,
		.setter = &ExtrasSettings::setSingleCornerRadius,
	});

	builder.addSkip();
	builder.addDividerText(tr::extras_SingleCornerRadiusDescription());
	builder.addSkip();
}

void BuildAppearance(SectionBuilder &builder, ExtrasSectionBuilder &extras) {
	auto *settings = &ExtrasSettings::getInstance();

	builder.addSubsectionTitle(tr::extras_CategoryAppearance());
	buildAppName(builder);
	buildCustomLogo(builder);
	extras.addSettingToggle({
		.id = u"extras/smoothScrolling"_q,
		.title = tr::extras_SmoothScrolling(),
		.getter = &ExtrasSettings::smoothScrolling,
		.setter = &ExtrasSettings::setSmoothScrolling,
	});
	builder.addDividerText(tr::extras_SmoothScrollingDescription());

	extras.addSettingToggle({
		.id = u"extras/hidePremiumStatuses"_q,
		.title = tr::extras_HidePremiumStatuses(),
		.getter = &ExtrasSettings::hidePremiumStatuses,
		.setter = &ExtrasSettings::setHidePremiumStatuses,
	});
	extras.addSettingToggle({
		.id = u"extras/hideProxySettingsIcon"_q,
		.title = tr::extras_HideProxySettingsIcon(),
		.getter = &ExtrasSettings::hideProxySettingsIcon,
		.setter = &ExtrasSettings::setHideProxySettingsIcon,
	});
	extras.addSettingToggle({
		.id = u"extras/showDownloadsButtonInHeader"_q,
		.title = tr::extras_ShowDownloadsButtonInHeader(),
		.getter = &ExtrasSettings::showDownloadsButtonInHeader,
		.setter = &ExtrasSettings::setShowDownloadsButtonInHeader,
	});

	const auto controller = builder.controller();
	builder.addButton({
		.id = u"extras/monoFont"_q,
		.title = tr::extras_MonospaceFont(),
		.st = &st::settingsButtonNoIcon,
		.label = rpl::single(
			settings->monoFont().isEmpty()
				? tr::extras_FontDefault(tr::now)
				: settings->monoFont()),
		.onClick = [=] {
			ExtrasUi::FontSelectorBox::Show(
				controller,
				[=](const QString &font) {
					ExtrasSettings::getInstance().setMonoFont(font);
				});
		},
	});

	extras.addSectionDivider();
}

void BuildChatFolders(SectionBuilder &builder, ExtrasSectionBuilder &extras) {
	builder.addSubsectionTitle(tr::extras_ChatFoldersHeader());

	extras.addSettingToggle({
		.id = u"extras/hideNotificationCounters"_q,
		.altIds = { u"extras/tabCounter"_q },
		.title = tr::extras_HideNotificationCounters(),
		.getter = &ExtrasSettings::hideNotificationCounters,
		.setter = &ExtrasSettings::setHideNotificationCounters,
	});
	extras.addSettingToggle({
		.id = u"extras/hideAllChatsFolder"_q,
		.altIds = { u"extras/hideAllChats"_q },
		.title = tr::extras_HideAllChats(),
		.getter = &ExtrasSettings::hideAllChatsFolder,
		.setter = &ExtrasSettings::setHideAllChatsFolder,
	});

	extras.addSectionDivider();
}

void BuildTrayElements(SectionBuilder &builder, ExtrasSectionBuilder &extras) {
	builder.addSubsectionTitle(tr::extras_TrayElementsHeader());

	extras.addSettingToggle({
		.id = u"extras/showGhostToggleInTray"_q,
		.title = tr::extras_EnableGhostModeTray(),
		.getter = &ExtrasSettings::showGhostToggleInTray,
		.setter = &ExtrasSettings::setShowGhostToggleInTray,
	});

#if defined Q_OS_WIN || defined Q_OS_MAC
	extras.addSettingToggle({
		.id = u"extras/showStreamerToggleInTray"_q,
		.title = tr::extras_EnableStreamerModeTray(),
		.getter = &ExtrasSettings::showStreamerToggleInTray,
		.setter = &ExtrasSettings::setShowStreamerToggleInTray,
	});
#endif

	extras.addSectionDivider();
}

void BuildDrawerElements(SectionBuilder &builder, ExtrasSectionBuilder &extras) {
	builder.addSubsectionTitle(tr::extras_DrawerElementsHeader());

	const auto addToggle = [&](QString id, ExtrasSectionBuilder::SettingToggleArgs args) {
		const auto button = extras.addSettingToggle(std::move(args));
		if (button) {
			button->setProperty("drawerItem", id);
		}
	};
	const auto rows = builder.scope([&] {
		addToggle(u"myProfile"_q, {
			.id = u"extras/showMyProfileInDrawer"_q,
			.title = tr::lng_menu_my_profile(),
			.getter = &ExtrasSettings::showMyProfileInDrawer,
			.setter = &ExtrasSettings::setShowMyProfileInDrawer,
			.icon = { &st::menuIconProfile },
		});

		const auto controller = builder.controller();
		if (controller && HasDrawerBots(controller)) {
			addToggle(u"bots"_q, {
				.id = u"extras/showBotsInDrawer"_q,
				.title = tr::lng_filters_type_bots(),
				.getter = &ExtrasSettings::showBotsInDrawer,
				.setter = &ExtrasSettings::setShowBotsInDrawer,
				.icon = { &st::menuIconBot },
			});
		}

		addToggle(u"newGroup"_q, {
			.id = u"extras/showNewGroupInDrawer"_q,
			.title = tr::lng_create_group_title(),
			.getter = &ExtrasSettings::showNewGroupInDrawer,
			.setter = &ExtrasSettings::setShowNewGroupInDrawer,
			.icon = { &st::menuIconGroups },
		});
		addToggle(u"newChannel"_q, {
			.id = u"extras/showNewChannelInDrawer"_q,
			.title = tr::lng_create_channel_title(),
			.getter = &ExtrasSettings::showNewChannelInDrawer,
			.setter = &ExtrasSettings::setShowNewChannelInDrawer,
			.icon = { &st::menuIconChannel },
		});
		addToggle(u"contacts"_q, {
			.id = u"extras/showContactsInDrawer"_q,
			.title = tr::lng_menu_contacts(),
			.getter = &ExtrasSettings::showContactsInDrawer,
			.setter = &ExtrasSettings::setShowContactsInDrawer,
			.icon = { &st::menuIconContactsLine },
		});
		addToggle(u"calls"_q, {
			.id = u"extras/showCallsInDrawer"_q,
			.title = tr::lng_menu_calls(),
			.getter = &ExtrasSettings::showCallsInDrawer,
			.setter = &ExtrasSettings::setShowCallsInDrawer,
			.icon = { &st::menuIconPhone },
		});
		addToggle(u"savedMessages"_q, {
			.id = u"extras/showSavedMessagesInDrawer"_q,
			.title = tr::lng_saved_messages(),
			.getter = &ExtrasSettings::showSavedMessagesInDrawer,
			.setter = &ExtrasSettings::setShowSavedMessagesInDrawer,
			.icon = { &st::menuIconSavedMessages },
		});
		addToggle(u"archiveChats"_q, {
			.id = u"extras/showArchiveInDrawer"_q,
			.title = tr::extras_ArchiveChatsInMenu(),
			.getter = &ExtrasSettings::showArchiveInDrawer,
			.setter = &ExtrasSettings::setShowArchiveInDrawer,
			.icon = { &st::menuIconArchive },
		});
		addToggle(u"nightTheme"_q, {
			.id = u"extras/showNightModeToggleInDrawer"_q,
			.title = tr::lng_menu_night_mode(),
			.getter = &ExtrasSettings::showNightModeToggleInDrawer,
			.setter = &ExtrasSettings::setShowNightModeToggleInDrawer,
			.icon = { &st::menuIconNightMode },
		});
		addToggle(u"ghostMode"_q, {
			.id = u"extras/showGhostToggleInDrawer"_q,
			.title = tr::extras_GhostModeToggle(),
			.getter = &ExtrasSettings::showGhostToggleInDrawer,
			.setter = &ExtrasSettings::setShowGhostToggleInDrawer,
			.icon = { &st::extrasGhostIcon },
		});

#if defined Q_OS_WIN || defined Q_OS_MAC
		addToggle(u"streamerMode"_q, {
			.id = u"extras/showStreamerToggleInDrawer"_q,
			.title = tr::extras_StreamerModeToggle(),
			.getter = &ExtrasSettings::showStreamerToggleInDrawer,
			.setter = &ExtrasSettings::setShowStreamerToggleInDrawer,
			.icon = { &st::extrasStreamerModeMenuIcon },
		});
#endif

		const auto addFixed = [&](QString id, rpl::producer<QString> title,
				const style::icon *icon) {
			const auto button = builder.addButton({
				.id = u"extras/drawer/"_q + id,
				.title = std::move(title),
				.icon = { icon },
			});
			if (button) {
				button->setProperty("drawerItem", id);
			}
		};
		if (controller && controller->session().appConfig().walletAvailable()) {
			addFixed(u"wallet"_q, tr::lng_wallet_menu(), &st::walletMenuIcon);
		}
		addFixed(u"proxy"_q, tr::lng_proxy_settings(), &st::menuIconNetwork);
		addFixed(u"settings"_q, tr::lng_menu_settings(), &st::menuIconSettings);

	});
	if (rows) {
		ExtrasUi::setupDrawerReorder(rows);
	}
	builder.addSkip();
}

const auto kMeta = BuildHelper({
	.id = ExtrasAppearance::Id(),
	.parentId = ExtrasMain::Id(),
	.title = &tr::extras_CategoryAppearance,
	.icon = &st::menuIconPalette,
}, [](SectionBuilder &builder) {
	auto extras = ExtrasSectionBuilder(builder);

	builder.addSkip();
	builder.addSectionButton({
		.id = u"extras/appearance/chatThemes"_q,
		.title = rpl::single(u"主题、强调色与聊天壁纸"_q),
		.targetSection = ChatId(),
		.icon = { &st::menuIconPalette },
		.description = rpl::single(u"切换浅色/深色主题、自定义强调色与聊天壁纸"_q),
	});
	builder.addButton({
		.id = u"extras/appearance/surfaceWallpaper"_q,
		.title = rpl::single(u"全局与分区壁纸"_q),
		.icon = { &st::menuIconPhotoSet },
		.label = ExtrasSettings::getInstance().wallpaperPathsValue()
			| rpl::map([](const std::vector<QString> &paths) {
				if (!paths.empty() && !paths.front().isEmpty()) return u"全部区域"_q;
				const auto count = std::count_if(paths.begin(), paths.end(),
					[](const QString &path) { return !path.isEmpty(); });
				return count ? u"已自定义 %1 个区域"_q.arg(int(count)) : u"选择区域"_q;
			}),
		.onClick = [controller = builder.controller()] {
			controller->show(Box(chooseWallpaperAreas, controller));
		},
	});
	builder.addButton({
		.id = u"extras/appearance/sidebarWallpaper"_q,
		.title = rpl::single(u"未指定壁纸时的默认背景"_q),
		.icon = { &st::menuIconPhoto },
		.label = rpl::single(rpl::empty)
			| rpl::then(ExtrasFeatures::SidebarWallpaper::changes())
			| rpl::map([] { return ExtrasFeatures::SidebarWallpaper::modeLabel(); }),
		.onClick = [controller = builder.controller()] {
			const auto current = int(ExtrasFeatures::SidebarWallpaper::mode());
			controller->show(Box(
				SingleChoiceBox,
				SingleChoiceBoxArgs{
					.title = rpl::single(u"默认背景"_q),
					.options = {
						u"共用聊天背景（推荐）"_q,
						u"自定义图片..."_q,
						u"关闭（纯色背景）"_q,
					},
					.initialSelection = current,
					.callback = [=](int value) {
						using Mode = ExtrasFeatures::SidebarWallpaper::Mode;
						if (value == int(Mode::CustomImage)) {
							const auto filters = FileDialog::AllOrImagesFilter();
							FileDialog::GetOpenPath(
								QPointer<QWidget>(controller->widget().get()),
								u"选择侧栏背景图片"_q,
								filters,
								[=](const FileDialog::OpenResult &result) {
									if (!result.paths.isEmpty()
										&& ExtrasFeatures::SidebarWallpaper::setCustomImage(
											result.paths.front())) {
										controller->show(Box(showSidebarCropBox, controller));
									}
								});
						} else if (value == int(Mode::SharedWithChat)) {
							ExtrasFeatures::SidebarWallpaper::setMode(Mode::SharedWithChat);
						} else {
							ExtrasFeatures::SidebarWallpaper::setMode(Mode::Off);
						}
					},
				}));
		},
	});
	builder.addButton({
		.id = u"extras/appearance/sidebarWallpaperCrop"_q,
		.title = rpl::single(u"调整默认侧栏背景"_q),
		.icon = { &st::menuIconEdit },
		.onClick = [controller = builder.controller()] {
			controller->show(Box(showSidebarCropBox, controller));
		},
	});
	buildWindowMaterial(builder);
	builder.addDivider();
	BuildAppIcon(builder, extras);
	BuildAvatarCorners(builder, extras);
	BuildAppearance(builder, extras);
	BuildChatFolders(builder, extras);
	BuildTrayElements(builder, extras);
	BuildDrawerElements(builder, extras);
	builder.addSkip();
});

} // namespace

rpl::producer<QString> ExtrasAppearance::title() {
	return tr::extras_CategoryAppearance();
}

ExtrasAppearance::ExtrasAppearance(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: Section(parent, controller) {
	setupContent();
}

void ExtrasAppearance::setupContent() {
	const auto content = Ui::CreateChild<Ui::VerticalLayout>(this);
	build(content, kMeta.build);
	Ui::ResizeFitChild(this, content);
}

Type ExtrasAppearanceId() {
	return ExtrasAppearance::Id();
}

} // namespace Settings
