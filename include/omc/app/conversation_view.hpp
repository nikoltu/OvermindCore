#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "omc/app/ui_page.hpp"
#include "omc/campaign/conversation_player.hpp"

namespace omc::app {

struct ConversationLook {
    campaign::DialogImage panel, option, option_hover, portrait_frame;
    std::string speaker_style, text_style, option_style;
    campaign::DialogColor speaker_color{255, 210, 120, true};
    float width = 1000.0f, bottom = 240.0f, portrait = 150.0f;
    bool numbers = true;
};

struct ConversationViewHost {
    UiPageHost page;
    std::function<std::string(const std::string& key)> text;
    std::function<ui::PaintImage(const campaign::ConversationCue&)> portrait;
    std::function<void(const campaign::ConversationInput&)> send;
};

class ConversationView {
public:
    ConversationView(int player, ConversationViewHost host, ConversationLook look = {}) : player_(player), host_(std::move(host)), look_(std::move(look)) {}

    void draw(const campaign::ConversationPlayer& talk, std::vector<std::uint8_t>& rgba, std::uint32_t view_w, std::uint32_t view_h);
    void pointer(const campaign::ConversationPlayer& talk, float x, float y, bool down, std::uint32_t view_w, std::uint32_t view_h);
    bool key(const campaign::ConversationPlayer& talk, const std::string& name);
    void skip_line(const campaign::ConversationPlayer& talk) { send(talk, campaign::ConversationInputKind::SkipLine); }
    void skip_all(const campaign::ConversationPlayer& talk) { send(talk, campaign::ConversationInputKind::SkipAll); }
    bool covers(float x, float y) const;
    int hovered() const { return hover_; }
    ui::Rect option_rect(int index) const;

private:
    struct Row {
        ui::Rect rect;
        std::string text;
        bool played = false;
    };
    void lay_out(const campaign::ConversationPlayer& talk, std::uint32_t view_w, std::uint32_t view_h);
    void send(const campaign::ConversationPlayer& talk, campaign::ConversationInputKind kind, std::int32_t index = 0);
    std::string words(const std::string& key) const { return host_.text ? host_.text(key) : key; }
    ui::Rect px(const ui::Rect& r) const { return {r.x * scale_, r.y * scale_, r.w * scale_, r.h * scale_}; }

    int player_ = 0;
    ConversationViewHost host_;
    ConversationLook look_;
    float scale_ = 1.0f;
    ui::Rect panel_, name_, text_, face_;
    campaign::ConversationCue cue_;
    ui::PaintImage face_image_;
    std::vector<Row> rows_;
    std::int32_t serial_ = 0;
    int hover_ = -1, press_ = -1;
    bool down_ = false;
};

}
