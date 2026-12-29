#include <map>
#include <memory>

#include "omc/app/dialog_view.hpp"
#include "omc/app/front_end.hpp"
#include "omc/app/melee_game.hpp"
#include "omc/app/mission_overlay.hpp"
#include "omc/app/shell_retail.hpp"

namespace omc::app {

namespace {

constexpr char kTopBand[] = "top:";

DialogLook story_look() {
    using campaign::DialogImageShape;
    DialogLook look;
    look.dialog = {"@@UI/TriggerDialogFrameBackground", DialogImageShape::Border, true};
    look.button = {"top:@@UI/StandardGlueButtonNormal", DialogImageShape::Border, false};
    look.button_hover = {"top:@@UI/StandardGlueButtonHover", DialogImageShape::Border, false};
    look.title_style = "TriggerDialogFrameTitle";
    look.text_style = "TriggerControlLabel";
    look.tooltip_style = "StandardTooltip";
    look.button_style = "GlueButton";
    return look;
}

}

struct StoryDialogs {
    std::unique_ptr<DialogView> view;
    std::map<std::string, std::vector<std::uint8_t>> bands;

    ui::PaintImage top_band(RetailGlue& art, const std::string& ref) {
        const ui::PaintImage sheet = art.image(ref);
        if (!sheet.ok() || sheet.h <= sheet.w) return sheet;
        std::vector<std::uint8_t>& own = bands[ref];
        own.assign(sheet.rgba->begin(), sheet.rgba->begin() + std::ptrdiff_t(std::size_t(sheet.w) * sheet.w * 4));
        return {sheet.w, sheet.w, &own};
    }
    bool was_down = false;
};

void FrontEnd::story_dialog_input(render::InputState& in) {
    if (!campaign_.mission_match || !skirmish_ || !retail_ || router_.top() != ScreenId::InGame) return;
    skirmish_->mission_hooks().subtitle_box.reset();
    const campaign::DialogSystem& dialogs = campaign_.mission_match->script().dialogs();
    if (dialogs.dialogs().empty()) return;
    if (!campaign_.story_dialogs) campaign_.story_dialogs = std::make_shared<StoryDialogs>();
    StoryDialogs& s = *campaign_.story_dialogs;
    if (!s.view) {
        DialogHost host;
        const bool plain = campaign::native_switch("OMC_DIALOG_LOOK_OLD");
        host.image = [this, plain, &s](const std::string& ref) {
            if (!retail_) return ui::PaintImage{};
            if (!plain && ref.rfind(kTopBand, 0) == 0) return s.top_band(*retail_, ref.substr(sizeof(kTopBand) - 1));
            return retail_->image(ref);
        };
        host.font = [this, plain](const std::string& name) -> const render::OverlayFont* {
            if (!retail_) return nullptr;
            if (plain) return retail_->font(retail_->style(name));
            ui::FontStyle face;
            face.font = name;
            return retail_->font(face);
        };
        host.styles = retail_->styles();
        host.send = [this](const campaign::DialogInput& out) {
            if (skirmish_)
                skirmish_->mission_input({MissionInputKind::DialogControl, std::uint32_t(out.item), out.value, campaign::encode_dialog_input(out)});
        };
        s.view = std::make_unique<DialogView>(1, std::move(host), plain ? DialogLook{} : story_look());
    }
    s.view->update(dialogs, in.view_w, in.view_h);
    const std::int32_t under = campaign_.mission_match->script().subtitle_dialog();
    std::optional<HudRect> box;
    if (const campaign::Dialog* d = under ? dialogs.dialog(under) : nullptr; d) {
        const ui::Rect r = s.view->dialog_rect(under);
        if (r.w > 0.0f && r.h > 0.0f) box = HudRect{int(r.x), int(r.y), int(r.x + r.w), int(r.y + r.h)};
    }
    skirmish_->mission_hooks().subtitle_box = box;
    DialogPointer p;
    p.x = in.mouse_x;
    p.y = in.mouse_y;
    p.down = in.left_down;
    p.wheel = int(in.wheel);
    s.view->pointer(dialogs, p);
    const bool question = question_over_panel();
    if (question) in.right_down = in.right_pressed = in.right_released = false;
    if (question || s.view->covers(in.mouse_x, in.mouse_y)) {
        in.left_down = in.left_pressed = in.left_released = false;
        in.wheel = 0.0f;
    }
}

void FrontEnd::story_dialog_paint(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
    if (!campaign_.mission_match || !campaign_.story_dialogs || !campaign_.story_dialogs->view || !view_w || !view_h) return;
    const campaign::MissionScript& ms = campaign_.mission_match->script();
    if (ms.dialogs().dialogs().empty()) return;
    const std::size_t bytes = std::size_t(view_w) * view_h * 4;
    if (out.size() != bytes) out.assign(bytes, 0);
    if (question_over_panel() && !campaign::native_switch("OMC_DIALOG_LOOK_OLD"))
        draw::fill_a(out, view_w, view_h, 0, 0, int(view_w), int(view_h), 0, 0, 0, 180);
    campaign_.story_dialogs->view->draw(ms.dialogs(), double(ms.runtime().vm().now()), out, view_w, view_h);
}

}
