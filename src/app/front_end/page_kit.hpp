#pragma once

#include "omc/app/front_end.hpp"

namespace omc::app::front_page {

struct Board {
    std::vector<std::uint8_t>& out;
    std::uint32_t w, h;
    const render::OverlayFont* face[theme::kFaceCount] = {nullptr, nullptr, nullptr};
    const std::map<std::string, theme::Rgb>* style_rgb = nullptr;
    int s(int authored) const { return theme::scaled(authored, h); }
    int rx(int authored) const { return int(w) - s(authored); }
    int by(int authored) const { return int(h) - s(authored); }
};

struct FaceScope {
    const render::OverlayFont* prev;
    FaceScope(const Board& b, theme::Face f) : prev(draw::active_font()) {
        const render::OverlayFont* want = b.face[std::size_t(f)];
        if (want && want->valid()) draw::set_active_font(want);
    }
    ~FaceScope() { draw::set_active_font(prev); }
};

int type_px(const Board& b, theme::Type t);

theme::Rgb role_rgb(const Board& b, theme::Type t, theme::Rgb c);

int text_at(const Board& b, int x, int y, const std::string& s, theme::Type t, theme::Rgb c,
            int cx1 = INT_MAX);

int run_w(const Board& b, const std::string& s, theme::Type t);

void text_box(const Board& b, int x0, int y0, int x1, int y1, const std::string& s, theme::Type t,
              theme::Rgb c);

void text_left(const Board& b, int x0, int y0, int y1, const std::string& s, theme::Type t,
               theme::Rgb c, int cx1);

void panel(const Board& b, int x0, int y0, int x1, int y1, theme::Rgb fill, std::uint8_t a,
           theme::Rgb border);

void panel_grad(const Board& b, int x0, int y0, int x1, int y1, theme::Rgb top, theme::Rgb bottom,
                std::uint8_t a, theme::Rgb border);

void image_well(const Board& b, int x0, int y0, int x1, int y1);

void image_well(const Board& b, int x0, int y0, int x1, int y1, const IconAtlas::Icon& img);

struct Look {
    float hover = 0.0f;
    bool pressed = false;
    bool focused = false;
    float pulse = 0.0f;
};

theme::Rgb mix_rgb(theme::Rgb a, theme::Rgb c, float t);

void apply_look(const Board& b, int x0, int y0, int x1, int y1, const Look& k);

void button_menu(const Board& b, int x0, int y0, int x1, int y1, const std::string& label,
                 bool active, bool live = true, const Look& k = Look{});

void button_primary(const Board& b, int x0, int y0, int x1, int y1, const std::string& label,
                    theme::Type t, const Look& k = Look{}, bool live = true);

void button_secondary(const Board& b, int x0, int y0, int x1, int y1, const std::string& label,
                      theme::Type t, const Look& k = Look{});

void pulldown(const Board& b, int x0, int y0, int x1, int y1, const std::string& label,
              theme::Rgb label_c, const Look& k = Look{}, const std::string& caption = std::string());

void slider(const Board& b, int x0, int y0, int x1, int y1, const std::string& label, float frac,
            const std::string& value_text, const Look& k = Look{});

void card(const Board& b, int x0, int y0, int x1, int y1, const std::string& title,
          const std::string& sub, const std::string& go, const Look& k = Look{});

void band_flow_strip(const Board& b, const std::string& title);

void band_nav(const Board& b);

void band_footer(const Board& b);

void mark_version(const Board& b);

void background(const Board& b, theme::Rgb inner, theme::Rgb ground);

void wordmark(const Board& b, int x, int y, theme::Type top, theme::Type bottom);

struct Ctl {
    std::string label;
    std::string key;
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    int action = 0;
    bool live = false;
    bool selected = false;
    Look look;
};

void compose_controls(const Board& b, const std::vector<Ctl>& ctls);

theme::Rgb toast_edge(bool error);
void draw_toasts(const Board& b, const std::vector<ShellFx::Toast>& toasts);

void draw_tooltip(const Board& b, int mx, int my, const std::string& text);

void dialog_frame(const Board& b, int x0, int y0, int x1, int y1, const std::string& title,
                  const std::string& body);

void list_row(const Board& b, int x0, int y0, int x1, int y1, const std::string& label, bool selected,
              const Look& k, const std::string& right = std::string());

}
