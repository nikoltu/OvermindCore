#include "omc/app/conversation_view.hpp"

#include <algorithm>

#include "omc/app/shell_scale.hpp"
#include "omc/ui/interact.hpp"

namespace omc::app {

using namespace campaign;
using ui::Rect;

namespace {

constexpr float kCanvasHeight = 1200.0f;
constexpr float kPad = 14.0f;
constexpr float kGap = 6.0f;

}

void ConversationView::lay_out(const ConversationPlayer& talk, std::uint32_t view_w, std::uint32_t view_h) {
    scale_ = std::max(1.0f, float(view_h)) / kCanvasHeight;
    const omc::platform::ScreenCover cover = menu_cover();
    const float canvas = float(view_w) / scale_, open_x = cover.left * canvas, open_w = canvas * (1.0f - cover.left - cover.right), wide = std::min(look_.width, open_w),
                left = open_x + (open_w - wide) * 0.5f, floor = kCanvasHeight - std::max(look_.bottom, cover.bottom * kCanvasHeight);
    panel_ = name_ = text_ = face_ = Rect{};
    face_image_ = {};
    cue_ = {};
    rows_.clear();
    const bool mine = talk.running() && (talk.how().viewers & player_bit(player_));
    if (!mine || talk.serial() != serial_) hover_ = press_ = -1;
    serial_ = talk.serial();
    if (!mine) return;
    if (talk.line_active()) {
        cue_ = talk.line();
        UiWords text;
        text.text = words(cue_.text);
        text.style = look_.text_style;
        if (host_.portrait) face_image_ = host_.portrait(cue_);
        const bool face = face_image_.ok();
        const std::string who = cue_.bound.name_text.empty() ? cue_.speaker : cue_.bound.name_text;
        if (text.text.empty() && !face) return;
        const float side = face ? look_.portrait + kPad : 0.0f, inner = wide - 2.0f * kPad - side;
        UiWords name;
        name.text = words(who);
        name.style = look_.speaker_style;
        const float name_h = name.text.empty() ? 0.0f : measure_words(host_.page, name, scale_, inner).h + kGap;
        const float body = name_h + measure_words(host_.page, text, scale_, inner).h;
        const float tall = std::max(body, face ? look_.portrait : 0.0f) + 2.0f * kPad;
        panel_ = {left, floor - tall, wide, tall};
        if (face) face_ = {left + kPad, panel_.y + kPad, look_.portrait, look_.portrait};
        name_ = {left + kPad + side, panel_.y + kPad, inner, name_h};
        text_ = {name_.x, name_.y + name_h, inner, tall - 2.0f * kPad - name_h};
        return;
    }
    float tall = 0.0f;
    for (const ConversationOption& o : talk.options()) {
        Row r;
        r.text = (look_.numbers ? std::to_string(o.index + 1) + ". " : std::string()) + words(o.text);
        r.played = o.played;
        UiWords w;
        w.text = r.text;
        w.style = look_.option_style;
        r.rect = {left, tall, wide, measure_words(host_.page, w, scale_, wide - 2.0f * kPad).h + kPad};
        tall += r.rect.h + kGap;
        rows_.push_back(std::move(r));
    }
    if (rows_.empty()) return;
    tall -= kGap;
    const float top = std::max(0.0f, floor - tall);
    for (Row& r : rows_) r.rect.y += top;
    panel_ = {left, top, wide, tall};
}

void ConversationView::draw(const ConversationPlayer& talk, std::vector<std::uint8_t>& rgba, std::uint32_t view_w, std::uint32_t view_h) {
    lay_out(talk, view_w, view_h);
    if (panel_.w <= 0.0f || rgba.size() < std::size_t(view_w) * view_h * 4) return;
    UiPage page;
    if (rows_.empty()) {
        page.box(panel_, look_.panel, 0.85f, {}, false, 14);
        if (face_image_.ok()) {
            page.image(face_, {"conversation:face", DialogImageShape::Stretch, false}, 1.0f, {}, false);
            if (!look_.portrait_frame.ref.empty()) page.image(face_, look_.portrait_frame, 1.0f, {}, false);
        }
        UiWords name;
        name.text = words(cue_.bound.name_text.empty() ? cue_.speaker : cue_.bound.name_text);
        name.style = look_.speaker_style;
        name.color = look_.speaker_color;
        page.words(name_, std::move(name), 1.0f);
        UiWords text;
        text.text = words(cue_.text);
        text.style = look_.text_style;
        page.words(text_, std::move(text), 1.0f);
    }
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        const bool over = int(i) == hover_;
        page.box(rows_[i].rect, over && !look_.option_hover.ref.empty() ? look_.option_hover : look_.option, 0.9f, {}, false, over ? 70 : 24);
        UiWords w;
        w.text = rows_[i].text;
        w.style = look_.option_style;
        w.down = "Middle";
        page.words({rows_[i].rect.x + kPad, rows_[i].rect.y, rows_[i].rect.w - 2.0f * kPad, rows_[i].rect.h}, std::move(w), rows_[i].played ? 0.6f : 1.0f);
    }
    UiPageHost host = host_.page;
    host.image = [this](const std::string& ref) {
        return ref == "conversation:face" ? face_image_ : host_.page.image ? host_.page.image(ref) : ui::PaintImage{};
    };
    page.paint(host, scale_, rgba, view_w, view_h);
}

void ConversationView::send(const ConversationPlayer& talk, ConversationInputKind kind, std::int32_t index) {
    if (!host_.send || !talk.running() || !(talk.how().deciders & player_bit(player_))) return;
    host_.send({kind, player_, talk.active_run(), talk.serial(), index});
}

void ConversationView::pointer(const ConversationPlayer& talk, float x, float y, bool down, std::uint32_t view_w, std::uint32_t view_h) {
    lay_out(talk, view_w, view_h);
    const bool pressed = down && !down_, released = !down && down_;
    down_ = down;
    hover_ = -1;
    for (std::size_t i = 0; i < rows_.size(); ++i)
        if (ui::rect_contains(rows_[i].rect, x / scale_, y / scale_)) hover_ = int(i);
    if (pressed) press_ = hover_;
    if (!released) return;
    if (press_ >= 0 && press_ == hover_) send(talk, ConversationInputKind::Choose, press_);
    press_ = -1;
}

bool ConversationView::key(const ConversationPlayer& talk, const std::string& name) {
    if (!talk.choosing() || !(talk.how().viewers & player_bit(player_)) || name.size() != 1 || name[0] < '1' || name[0] > '9') return false;
    const int index = name[0] - '1';
    if (std::size_t(index) >= talk.options().size()) return false;
    send(talk, ConversationInputKind::Choose, index);
    return true;
}

bool ConversationView::covers(float x, float y) const { return press_ >= 0 || (!rows_.empty() && ui::rect_contains(panel_, x / scale_, y / scale_)); }

Rect ConversationView::option_rect(int index) const {
    return index >= 0 && std::size_t(index) < rows_.size() ? px(rows_[std::size_t(index)].rect) : Rect{};
}

}
