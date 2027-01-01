#include "extras/ui/settings/settings_other.h"

#include "lang_auto.h"
#include "extras/extras_settings.h"
#include "extras/ui/settings/extras_builder.h"
#include "extras/ui/settings/settings_extras_utils.h"
#include "extras/ui/settings/settings_main.h"
#include "core/application.h"
#include "lang/lang_text_entity.h"
#include "settings/settings_builder.h"
#include "settings/settings_common.h"
#include "styles/style_menu_icons.h"
#include "styles/style_widgets.h"
#include "ui/widgets/fields/input_field.h"
#include <QtCore/QUrl>
#include "styles/style_settings.h"
#include "ui/boxes/confirm_box.h"
#include "ui/text/text_utilities.h"
#include "ui/widgets/buttons.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"


namespace Settings {

using namespace Builder;
using namespace ExtrasBuilder;

namespace {


void EditProxyDns(not_null<Ui::GenericBox*> box) {
	box->setTitle(rpl::single(u"DoH 地址（HTTPS，无参数）"_q));
	const auto field = box->addRow(object_ptr<Ui::InputField>(
		box, st::defaultInputField, Ui::InputField::Mode::SingleLine,
		rpl::single(u"https://…/dns-query"_q), ExtrasSettings::getInstance().customDoH()));
	box->addButton(tr::lng_settings_save(), [=] {
		const auto text = field->getLastText().trimmed();
		const auto url = QUrl(text, QUrl::StrictMode);
		if (!url.isValid() || url.scheme() != u"https"_q || url.host().isEmpty()
			|| !url.userInfo().isEmpty() || url.hasFragment() || url.hasQuery()) {
			field->showError();
			return;
		}
		ExtrasSettings::getInstance().setCustomDoH(text);
		box->closeBox();
	});
	box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
}

void BuildOtherThings(SectionBuilder &builder) {
	const auto controller = builder.controller();

	if (ExtrasSettings::getInstance().devFeaturesEnabled()) {
		builder.addButton({
			.id = u"extras/restoreHidden"_q,
			.title = tr::extras_RestoreHiddenFeatures(),
			.icon = { &st::menuIconRestore },
			.onClick = [=] {
				ExtrasSettings::getInstance().setDevFeaturesEnabled(false);
				controller->showToast(tr::extras_DevFeaturesRestored(tr::now));
			},
		});
	}

	builder.addSkip();
	builder.addButton({
		.id = u"extras/registerUrlScheme"_q,
		.title = tr::extras_RegisterURLScheme(),
		.icon = { &st::menuIconLink },
		.onClick = [=] {
			Core::Application::RegisterUrlScheme();
			controller->showToast(tr::lng_box_done(tr::now));
		},
	});
	builder.addButton({
		.id = u"extras/resetSettings"_q,
		.title = tr::extras_ResetSettings(),
		.icon = { &st::menuIconRestore },
		.onClick = [=] {
			controller->show(Ui::MakeConfirmBox({
				.text = tr::extras_ResetSettingsConfirmation(tr::rich),
				.confirmed = [=](Fn<void()> &&close) {
					ExtrasSettings::reset();
					controller->showToast(tr::lng_box_done(tr::now));
					close();
				},
				.confirmText = tr::lng_box_yes(),
			}));
		},
	});
	builder.addSkip();
}

const auto kMeta = BuildHelper({
	.id = ExtrasOther::Id(),
	.parentId = ExtrasMain::Id(),
	.title = &tr::extras_CategoryOther,
	.icon = &st::menuIconFave,
}, [](SectionBuilder &builder) {
	auto extras = ExtrasSectionBuilder(builder);

	builder.addSkip();
	extras.addSettingToggle({
		.id = u"extras/showStartupNotices"_q,
		.title = rpl::single(u"显示启动更新提示（每个版本一次）"_q),
		.getter = &ExtrasSettings::showStartupNotices,
		.setter = &ExtrasSettings::setShowStartupNotices,
	});
	extras.addSettingToggle({
		.id = u"extras/copyOriginalFormat"_q,
		.title = rpl::single(u"显示「复制原文并保留格式」"_q),
		.getter = &ExtrasSettings::copyOriginalFormat,
		.setter = &ExtrasSettings::setCopyOriginalFormat,
	});
	extras.addSettingToggle({
		.id = u"extras/chatSearchShortcuts"_q,
		.title = rpl::single(u"消息菜单按发送者搜索和按日期定位"_q),
		.getter = &ExtrasSettings::chatSearchShortcuts,
		.setter = &ExtrasSettings::setChatSearchShortcuts,
	});
	extras.addSettingToggle({
		.id = u"extras/quickAccountSwitch"_q,
		.title = rpl::single(u"Ctrl + Alt + 方向键左右切换账号"_q),
		.getter = &ExtrasSettings::quickAccountSwitch,
		.setter = &ExtrasSettings::setQuickAccountSwitch,
	});
	extras.addSettingToggle({
		.id = u"extras/retryTransientText"_q,
		.title = rpl::single(u"文本发送超时后自动重试一次"_q),
		.getter = &ExtrasSettings::retryTransientText,
		.setter = &ExtrasSettings::setRetryTransientText,
	});
	extras.addSettingToggle({
		.id = u"extras/useSystemDNS"_q,
		.title = rpl::single(u"代理域名使用系统 DNS（优先，可能暴露查询）"_q),
		.getter = &ExtrasSettings::useSystemDNS,
		.setter = &ExtrasSettings::setUseSystemDNS,
	});
	extras.addSettingToggle({
		.id = u"extras/useCustomDoH"_q,
		.title = rpl::single(u"代理域名使用自定义 DoH（仅 HTTPS JSON）"_q),
		.getter = &ExtrasSettings::useCustomDoH,
		.setter = &ExtrasSettings::setUseCustomDoH,
	});
	const auto controller = builder.controller();
	builder.addButton({
		.id = u"extras/editProxyDns"_q,
		.title = rpl::single(u"配置 DoH 地址"_q),
		.icon = { &st::menuIconLink },
		.onClick = [=] { controller->show(Box(EditProxyDns)); },
	});
	builder.addDividerText(rpl::single(u"系统 DNS 优先。自定义地址需支持 DNS JSON，未配置时使用内置解析器。"_q));
	extras.addSettingToggle({
		.id = u"extras/localTextSchedule"_q,
		.title = rpl::single(u"普通文本在本机定时发送（退出或关闭开关即取消）"_q),
		.getter = &ExtrasSettings::localTextSchedule,
		.setter = &ExtrasSettings::setLocalTextSchedule,
	});
	BuildOtherThings(builder);
});

} // namespace

rpl::producer<QString> ExtrasOther::title() {
	return tr::extras_CategoryOther();
}

ExtrasOther::ExtrasOther(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: Section(parent, controller) {
	setupContent();
}

void ExtrasOther::setupContent() {
	const auto content = Ui::CreateChild<Ui::VerticalLayout>(this);
	build(content, kMeta.build);
	Ui::ResizeFitChild(this, content);
}

Type ExtrasOtherId() {
	return ExtrasOther::Id();
}

} // namespace Settings
