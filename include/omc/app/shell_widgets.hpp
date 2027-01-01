#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "omc/app/overlay_draw.hpp"
#include "omc/app/shell_layout.hpp"
#include "omc/app/shell_ui.hpp"
#include "omc/app/ui_icons.hpp"
#include "omc/app/ui_theme.hpp"
#include "omc/core/install_ids.hpp"
#include "omc/render/font_ttf.hpp"
#include "omc/render/input.hpp"

namespace omc::app::shell {

using install_ids::kSoundHover;
using install_ids::kSoundButton;
using install_ids::kSoundCheck;
using install_ids::kSoundRow;
using install_ids::kSoundMenuOpen;
using install_ids::kSoundMenuClose;
using install_ids::kSoundMenuPick;

struct Rect {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    int w() const { return x1 - x0; }
    int h() const { return y1 - y0; }
    bool empty() const { return x1 <= x0 || y1 <= y0; }
    bool hit(float mx, float my) const { return mx >= float(x0) && mx < float(x1) && my >= float(y0) && my < float(y1); }
    Rect inset(int d) const { return Rect{x0 + d, y0 + d, x1 - d, y1 - d}; }
};

struct FluidSpan {
    float a = 0.0f, b = 0.0f, share = 1.0f;
};
inline constexpr float kFluidMinW = 1920.0f;

struct TextMark {
    std::string text;
    Rect drawn, box;
    bool cut = false;
};

inline std::vector<TextMark>*& text_marks() {
    static std::vector<TextMark>* marks = nullptr;
    return marks;
}

enum class Pass { Input, Paint, Collect };
enum class ButtonKind { Primary, Normal, Ghost, Menu };
enum class State { Ok, Warn, Err };
enum class Align { Left, Centre, Right };

struct Opts {
    char hotkey = 0;
    std::string key;
    bool enabled = true;
    std::string why_disabled;
    std::string hint;
    std::string trigger;
    std::string tag;
    bool danger = false;
    int force = 0;
    bool bare = false;
    bool warn = false;
    std::uint32_t locked = 0;
    const std::vector<theme::Rgb>* swatches = nullptr;
};

struct Control {
    std::string id;
    std::string label;
    std::string trigger;
    Rect rect;
    bool enabled = true;
    bool region = false;
    bool takes_lr = false, takes_ud = false;
    std::string hint;
};

struct UiState {
    std::string focus;
    std::string pressed;
    std::string open_dropdown;
    std::string edit_field;
    std::string modal;
    std::string hot;
    std::string hint;
    bool keyboard_mode = false;
    std::map<std::string, int> scroll_px;
    std::size_t caret = 0;
    bool prev_down = false;
    bool prev_pan[4] = {false, false, false, false};
    float mouse_x = -1.0f, mouse_y = -1.0f;
    float down_x = -1.0f, down_y = -1.0f;
    bool down = false;
    float clock_ms = 0.0f;
    std::string last_click;
    float last_click_ms = -1.0e9f;
    float drag_grab = 0.0f;
    bool text_input = false;
    int text_dropped = 0;
    std::vector<Control> order;
    std::map<std::string, std::pair<int, int>> list_metrics;
    std::map<std::string, int> list_pitch;
    struct DropScroll {
        Rect area;
        int pitch = 0, shown = 0, last_first = 0;
    } drop;
    std::map<std::string, int> num;
    std::map<std::string, std::string> str;
    std::vector<std::string> sounds;
    void reset_screen();
};

struct Faces {
    const render::OverlayFont* face[theme::kFaceCount] = {nullptr, nullptr, nullptr};
};

class Ui;

struct PulldownGeom {
    int item_h = 0, gap = 0, top = 0, left = 0, bottom = 0, right = 0;
    std::string tpl;
    int pitch() const { return item_h + gap; }
    int height(int rows) const { return rows > 0 ? top + bottom + rows * item_h + (rows - 1) * gap : 0; }
    Rect row(Rect list, int i) const { return Rect{list.x0 + left, list.y0 + top + pitch() * i, list.x1 - right, list.y0 + top + pitch() * i + item_h}; }
};

class UiSkin {
public:
    virtual ~UiSkin() = default;
    virtual bool background(Ui&) { return false; }
    virtual bool panel(Ui&, Rect) { return false; }
    virtual int button(Ui&, Rect, const std::string&  , ButtonKind, float  , bool  , bool  ) { return 0; }
    virtual bool item(Ui&, Rect, bool  , float  ) { return false; }
    virtual bool pulldown(Ui&, Rect, const std::string&, float, bool) { return false; }
    virtual bool pulldown_geom(Ui&, PulldownGeom&) { return false; }
    virtual bool pulldown_menu(Ui&, Rect, const std::vector<std::string>&, const PulldownGeom&, int, int) { return false; }
};

class Ui {
public:
    Ui(Pass pass, std::uint32_t view_w, std::uint32_t view_h, const render::InputState* in, std::vector<std::uint8_t>* out,
       ShellFx& fx, UiState& st, Faces faces = {}, float dt_ms = 0.0f, double double_click_ms = 500.0);
    ~Ui();
    Ui(const Ui&) = delete;
    Ui& operator=(const Ui&) = delete;

    Pass pass() const { return pass_; }
    bool input() const { return pass_ == Pass::Input; }
    bool painting() const { return pass_ == Pass::Paint; }
    std::uint32_t view_w() const { return w_; }
    std::uint32_t view_h() const { return h_; }
    float scale() const { return scale_; }
    UiState& state() { return st_; }
    ShellFx& fx() { return fx_; }
    const ShellKeys& keys() const { return keys_; }

    int px(float pt) const;
    void fluid(std::vector<FluidSpan> spans);
    void fluid_centred(float x0, float x1);
    const std::vector<FluidSpan>& fluid_spans() const { return spans_; }
    float shrink() const { return shrink_; }
    int fluid_columns(int columns, float pitch_pt, float span_pt) const;
    Rect at(float x, float y, float w, float h) const;
    Rect at(const layout::R& r) const { return at(r.x, r.y, r.w, r.h); }
    struct Remap {
        layout::R src;
        Rect dst;
        bool uniform = false;
    };
    void remap(std::vector<Remap> boxes) { remaps_ = std::move(boxes); }
    const std::vector<Remap>& remaps() const { return remaps_; }
    theme::Rgb accent() const;
    Rect band(float y, float h) const;
    Rect view() const { return Rect{0, 0, int(w_), int(h_)}; }
    Rect window() const { return window_.empty() ? view() : window_; }
    void set_window(Rect r) { window_ = Rect{std::max(0, r.x0), std::max(0, r.y0), std::min(int(w_), r.x1), std::min(int(h_), r.y1)}; }
    void set_zoom(float z) {
        scale_ *= z / zoom_;
        zoom_ = z;
    }
    float zoom() const { return zoom_; }
    void set_touch_row(int px) { touch_row_ = px; }
    void set_drop_row(int px) { drop_row_ = px; }
    int touch_row(int row_px) const { return std::max(row_px, touch_row_); }

    bool button(const std::string& id, Rect r, const std::string& label, ButtonKind kind = ButtonKind::Normal, const Opts& o = {});
    bool hotspot(const std::string& id, Rect r, const std::string& label, const Opts& o = {});
    struct BareLook {
        float hover = 0.0f;
        bool pressed = false, focused = false, enabled = true;
    };
    bool bare_button(const std::string& id, Rect r, const std::string& label, const Opts& o, BareLook* look);
    void focus_outline(Rect r, bool focused);
    std::vector<std::uint8_t>* canvas() const { return painting() ? out_ : nullptr; }
    bool segmented(const std::string& id, Rect r, const std::vector<std::string>& cells, int& value, const Opts& o = {});
    bool stepper(const std::string& id, Rect r, int& value, int lo, int hi, const std::string& text, const Opts& o = {});
    bool dropdown(const std::string& id, Rect r, const std::vector<std::string>& items, int& value, const Opts& o = {});
    bool slider(const std::string& id, Rect r, float& value01, const std::string& text, const Opts& o = {});
    bool toggle(const std::string& id, Rect r, bool& value, const Opts& o = {});
    bool text_field(const std::string& id, Rect r, std::string& value, int max_len, const char* placeholder, const Opts& o = {});
    bool tabs(const std::string& id, Rect r, const std::vector<std::string>& names, int& value);
    struct Range {
        int first = 0, count = 0;
    };
    Range list(const std::string& id, Rect viewport, int item_count, int pitch_px, int item_h_px, int columns, int& selected);
    Rect list_item_rect(int index) const;
    void list_end();
    bool item(const std::string& id, Rect r, bool selected, const std::string& label = {}, const Opts& o = {});
    bool double_clicked() const { return double_clicked_; }

    void panel(Rect r, const std::string& title = {});
    void banner(Rect r, State s, const std::string& word, const std::string& sentence);
    void image(Rect r, const IconAtlas::Icon* img, draw::Fit fit, const char* missing_text, float max_scale = 0.0f);
    void picture(Rect r, const IconAtlas::Icon* img, draw::Fit fit = draw::Fit::Contain, float max_scale = 0.0f);
    void stretch(Rect r, const IconAtlas::Icon* img, std::uint8_t alpha = 255);
    void border(Rect r, const IconAtlas::Icon* img, int corner_px, bool rotated_edges, std::uint8_t alpha = 255);
    void face_text(Rect r, const std::string& s, const render::OverlayFont* face, int em, theme::Rgb c, Align a, bool shadow, int shadow_px = 1);
    int face_text_width(const std::string& s, const render::OverlayFont* face, int em) const;
    Rect portrait(Rect frame, const IconAtlas::Icon* img, const theme::Rgb* team = nullptr);
    void progress(Rect r, float frac);
    void text(Rect r, const std::string& s, theme::Type role, theme::Rgb c, Align a = Align::Left);
    int text_width(const std::string& s, theme::Type role) const;
    void fill(Rect r, theme::Rgb c, std::uint8_t a = 255);
    void edge(Rect r, theme::Rgb c, float thick_pt = theme::v2::kLineW, std::uint8_t a = 255);
    void background(bool motion);
    void set_skin(UiSkin* s) { skin_ = s; }
    void set_pulldown_template(std::string t) { pulldown_tpl_ = std::move(t); }
    const std::string& pulldown_template() const { return pulldown_tpl_; }
    bool pulldown_warn() const { return pulldown_warn_; }
    std::uint32_t pulldown_locked() const { return pulldown_locked_; }
    UiSkin* skin() const { return skin_; }
    void scrollbar(const std::string& list_id, Rect r);
    void publish_region(const std::string& id, Rect r, const std::string& label = {});
    bool show_badges = true;
    bool chat_bar_drawn = false;
    std::function<std::string()> paste;

    void open_modal(const std::string& id) { st_.modal = id; st_.focus.clear(); }
    void close_modal() { st_.modal.clear(); st_.focus.clear(); }
    bool modal_begin(const std::string& id, Rect r, const std::string& title);
    bool modal_begin_bare(const std::string& id, Rect r, const std::string& title = {});
    void modal_end();

    const std::string& hint() const { return st_.hint; }
    const std::vector<Control>& controls() const { return controls_; }
    bool enter_pending() const { return input() && keys_.enter && !enter_used_; }
    bool escape_pending() const { return input() && keys_.escape && !escape_used_; }
    void use_escape() { escape_used_ = true; }
    void use_enter() { enter_used_ = true; }
    void finish();

private:
    struct Look {
        float hover = 0.0f;
        bool pressed = false, focused = false, enabled = true;
    };
    struct Hit {
        bool hovered = false, activated = false, pressed_now = false, held = false;
    };
    bool live() const;
    Hit interact(const std::string& id, Rect r, const Opts& o, const std::string& label, bool focusable, bool own_layer = false);
    void add_focus(const std::string& id, Rect r, const Opts& o, bool takes_lr, bool takes_ud);
    bool say(bool acted, const char* sound);
    int text_em(Rect r, const std::string& s, theme::Type role) const;
    void label_in(Rect r, const std::string& s, theme::Type role, theme::Rgb c, Align a, int dy = 0);
    Look look(const std::string& id, Rect r, const Opts& o) const;
    void focus_ring(Rect r, const Look& k);
    void badge(Rect r, char hotkey, const Look& k);
    void paint_button(Rect r, const std::string& label, ButtonKind kind, const Look& k, const Opts& o, theme::Type role);
    void publish(const std::string& id, Rect r, const Opts& o, const std::string& label);

    Pass pass_;
    std::uint32_t w_, h_;
    const render::InputState* in_;
    std::vector<std::uint8_t>* out_;
    ShellFx& fx_;
    UiState& st_;
    Faces faces_;
    UiSkin* skin_ = nullptr;
    std::string pulldown_tpl_;
    bool pulldown_warn_ = false;
    std::uint32_t pulldown_locked_ = 0;
    ShellKeys keys_;
    float map_x(float x) const;
    float scale_ = 1.0f;
    float shrink_ = 0.0f;
    std::vector<FluidSpan> spans_;
    std::vector<Remap> remaps_;
    int ox_ = 0, oy_ = 0;
    Rect window_;
    int touch_row_ = 0;
    int drop_row_ = 0;
    float zoom_ = 1.0f;
    int text_cap_ = 0;
    double double_click_ms_ = 500.0;
    bool press_edge_ = false, release_edge_ = false;
    bool arrow_[4] = {false, false, false, false};
    bool enter_used_ = false, escape_used_ = false, space_used_ = false, letter_used_ = false, key_used_ = false;
    bool double_clicked_ = false;
    bool swallow_ = false;
    bool commit_edit_ = false;
    bool hot_enabled_ = false, pointer_moved_ = false;
    std::string focus_hint_;
    bool in_modal_ = false;
    bool finished_ = false;
    std::string hot_now_, hint_now_;
    std::vector<Control> controls_;
    std::vector<Control> order_now_;
    std::vector<std::function<void()>> deferred_;
    struct ListCtx {
        std::string id;
        Rect viewport;
        int pitch = 1, item_h = 1, columns = 1, count = 0, scroll = 0;
        bool open = false;
    } list_;
};

}
