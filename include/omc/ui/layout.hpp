#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "omc/ui/curve.hpp"

namespace omc::core {
struct XmlNode;
}

namespace omc::ui {

struct Frame {
    std::string type;
    std::string name;
    std::string tmpl;
    std::vector<core::XmlNode> props;
    std::vector<Frame> children;

    const core::XmlNode* prop(const std::string& tag) const;
    std::size_t count() const;
    const Frame* find(const std::string& name) const;
};

struct ConstScope {
    std::string race;
    std::string skin;
    bool empty() const { return race.empty() && skin.empty(); }
};

const char* layout_race_suffix(int race);

struct Layout {
    bool locked = false;
    std::vector<std::pair<std::string, std::string>> constants;
    std::vector<Frame> frames;

    const std::string* constant(const std::string& name) const;
    std::string resolve(const std::string& value, const ConstScope& scope = ConstScope{}) const;
    std::size_t frame_count() const;
    const Frame* find(const std::string& name) const;
};

Layout parse_layout(const std::string& xml);
Layout parse_layout(const std::vector<uint8_t>& xml);

std::string desc_name_of(const std::string& path);

struct FontStyle {
    std::string name;
    std::string font;
    int height = 0;
    int shadow_offset = 0;
    bool shadow = false;
    std::string vjustify, hjustify;
    bool has_color = false;
    std::uint8_t r = 255, g = 255, b = 255, a = 255;
    bool has_highlight = false, has_disabled = false, has_glow = false, has_highlight_glow = false;
    std::uint8_t hr = 255, hg = 255, hb = 255;
    std::uint8_t dr = 255, dg = 255, db = 255;
    std::uint8_t gr = 0, gg = 0, gb = 0;
    std::uint8_t hgr = 0, hgg = 0, hgb = 0;
    bool glow = false, uppercase = false;
    bool ok() const { return height > 0; }
};

struct StyleSet {
    void ingest(const std::string& xml);
    FontStyle resolve(const std::string& name) const;
    std::size_t style_count() const { return styles_.size(); }
    std::string expand(std::string v) const;

private:
    struct Raw {
        std::vector<std::pair<std::string, std::string>> attrs;
    };
    std::map<std::string, std::string> consts_;
    std::map<std::string, std::string> font_groups_;
    std::map<std::string, Raw> styles_;
    FontStyle resolve_now(const std::string& name) const;
    struct Memo {
        std::mutex lock;
        std::unordered_map<std::string, FontStyle> seen;
        Memo() = default;
        Memo(const Memo&) {}
        Memo& operator=(const Memo&) {
            const std::lock_guard<std::mutex> hold(lock);
            seen.clear();
            return *this;
        }
    };
    mutable Memo memo_;
};

struct LayoutSet {
    struct Doc {
        std::string name;
        std::string path;
        mutable Layout layout;
        mutable bool frames_dropped = false;
    };
    std::vector<Doc> docs;
    std::function<std::string(const std::string& path)> reader;
    void drop_frames(Doc& d) const;

    static std::vector<std::string> parse_includes(const std::string& xml);

    void add(const std::string& path, Layout layout);
    void add_xml(const std::string& path, const std::string& xml);

    std::size_t doc_count() const { return docs.size(); }

    const std::string* constant(const std::string& name) const;
    std::string resolve(const std::string& value) const;
    void set_const_scope(const ConstScope& s) { scope = s; }
    ConstScope scope;

    const Frame* find_template(const std::string& path) const;

    Frame instantiate(const Frame& f) const;

private:
    std::unordered_map<std::string, std::pair<std::size_t, std::size_t>> constant_at_;
    std::size_t indexed_ = 0;
};

struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
};

struct SolvedFrame {
    Rect rect;
    std::string type;
    std::string name;
    std::string text;
    std::string parent;
    int depth = 0;
    std::string texture;
    std::string visible;
    std::string accepts_mouse;
    std::string shortcut;
    float room[4] = {};
};

int measure_text(const std::string& text, int scale = 1);

using TextResolver = std::function<std::string(const std::string& ref)>;

using FrameCollapsed = std::function<bool(const Frame& frame)>;
using DataResolver = std::function<std::string(const std::string& target, const std::string& property)>;

std::vector<SolvedFrame> solve_layout(const Frame& root, const Rect& canvas);
std::vector<SolvedFrame> solve_layout(const Frame& root, const Rect& canvas,
                                      const TextResolver& resolve_text);
std::vector<SolvedFrame> solve_layout(const Frame& root, const Rect& canvas,
                                      const TextResolver& resolve_text,
                                      const FrameCollapsed& collapsed);
std::vector<SolvedFrame> solve_layout(const Frame& root, const Rect& canvas,
                                      const TextResolver& resolve_text,
                                      const FrameCollapsed& collapsed,
                                      const DataResolver& data);

using StyleHeight = std::function<int(const std::string& style_name)>;
std::vector<SolvedFrame> solve_layout(const Frame& root, const Rect& canvas,
                                      const TextResolver& resolve_text,
                                      const FrameCollapsed& collapsed,
                                      const DataResolver& data,
                                      const StyleHeight& style_height);

using TextWidth = std::function<float(const std::string& text, const std::string& style_name)>;

struct StateChoice {
    std::string frame;
    std::string group;
    std::string state;
};

bool layout_line_old();

struct SolveOptions {
    TextResolver text;
    FrameCollapsed collapsed;
    DataResolver data;
    StyleHeight style_height;
    TextWidth text_width;
    std::vector<StateChoice> states;
    std::vector<const Frame*> outer;
};

struct PaintLayer {
    std::string texture;
    std::string type;
    bool tiled = false;
    bool alpha_mask = false;
    float alpha = 1.0f;
    float u_off = 0.0f, v_off = 0.0f, turn = 0.0f;
    float left = 0.0f, top = 0.0f, right = 1.0f, bottom = 1.0f;
    bool whole() const { return left == 0.0f && top == 0.0f && right == 1.0f && bottom == 1.0f; }
};

enum class LoopKind { Fade, X, Y, LayerU };

struct LoopTrack {
    LoopKind kind = LoopKind::Fade;
    int layer = 0;
    float base = 0.0f;
    std::vector<LoopKey> keys;
};

float loop_value(const LoopTrack& track, double t_ms);

enum class AnimChannel : std::uint8_t {
    Fade, Left, Right, Top, Bottom, LayerU, Visible, Blur,
    LeftAt, RightAt, TopAt, BottomAt, Width, Height, Red, Green, Blue, Grey, LayerV, LayerLeft, LayerRight, LayerTop, LayerBottom, Texture, Style, Event, Turn, LayerTurn, Text, Enabled, Sound, Speed
};

struct AnimTrack {
    AnimChannel channel = AnimChannel::Fade;
    int layer = 0;
    float base = 0.0f;
    bool loop = false;
    bool percent = false, added = false;
    std::string frame;
    std::vector<LoopKey> keys;
    std::vector<std::string> words;
    std::string style[2], other;
};

enum class AnimAct : std::uint8_t { Play, Reset, Forward, Reverse };

struct AnimCue {
    std::string event;
    std::string frame;
    std::vector<AnimAct> acts;
};

struct AnimClip {
    std::string name;
    std::vector<AnimCue> cues;
    std::vector<AnimTrack> tracks;
    std::vector<std::string> unread;
};

struct StateEvent {
    std::string frame;
    std::string event;
};

struct ActiveState {
    std::string group;
    std::string state;
    std::vector<StateEvent> events;
};

inline constexpr unsigned kAnchorLeft = 1, kAnchorRight = 2, kAnchorTop = 4, kAnchorBottom = 8, kAnchorAll = 15;

struct AnchorPull {
    unsigned side = 0;
    float at = 0.0f, offset = 0.0f;
    std::string frame;
};

struct SizeRule {
    std::vector<AnchorPull> pulls;
    bool wide = false, tall = false;
};

struct PaintProps {
    static constexpr int kLayers = 4;
    PaintLayer layer[kLayers];
    bool tiled = false;
    int state_count = 1;
    bool has_color = false;
    std::uint8_t r = 255, g = 255, b = 255;
    float alpha = 1.0f;
    float disabled_alpha = -1.0f;
    bool additive = false;
    std::string style;
    int priority = -1;
    bool hidden = false;
    bool underlay = false;
    float hover_alpha = -1.0f;
    bool hover_image = false;
    float toggle_alpha = -1.0f;
    bool toggle_shows = false;
    bool image_layer = false;
    bool has_text = false;
    bool masked = false;
    std::vector<LoopTrack> loops;
    int layer_count = 1;
    std::shared_ptr<const std::vector<AnimClip>> clips;
    std::vector<ActiveState> states;
    unsigned anchored = 0;
    std::shared_ptr<const SizeRule> size_rule;
    bool grey = false, disabled = false, turns = false;
    std::string style_to;
    float style_mix = 0.0f, turn = 0.0f;
    float group_alpha = 1.0f;
    bool hover_driven = false;
    bool blur = false;
    bool blur_driven = false;
    float blur_amount = 0.0f;
};

bool layers_old();
bool controllers_old();

bool loop_anim_old();
bool animate_loops(std::vector<SolvedFrame>& frames, std::vector<PaintProps>& props, double t_ms);

std::vector<SolvedFrame> solve_layout(const Frame& root, const Rect& canvas, const SolveOptions& opts,
                                      std::vector<PaintProps>* props);

PaintProps paint_props_of(const Frame& f);

struct FrameState {
    std::string name;
    std::vector<core::XmlNode> whens;
    std::vector<core::XmlNode> actions;
};

struct FrameStateGroup {
    std::string name;
    std::string default_state;
    std::vector<FrameState> states;
};

std::vector<FrameStateGroup> frame_state_groups(const Frame& f);

bool frame_visible_at_aspect(const Frame& f, float aspect);

std::string selected_state(const Frame& owner, const FrameStateGroup& group, float aspect);

void apply_state_groups(Frame& root, float aspect);

enum class WhenAnswer { False, True, Unknown };
WhenAnswer evaluate_when(const Frame& owner, const core::XmlNode& when, float aspect,
                         const std::vector<const Frame*>& ancestors);
std::string selected_state(const Frame& owner, const FrameStateGroup& group, float aspect,
                           const std::vector<const Frame*>& ancestors);
std::vector<uint8_t> rasterize_layout(const std::vector<SolvedFrame>& frames,
                                      uint32_t w, uint32_t h);

using TextureFetcher =
    std::function<bool(const std::string& path, uint32_t& w, uint32_t& h,
                       std::vector<uint8_t>& rgba)>;

std::vector<uint8_t> rasterize_layout(const std::vector<SolvedFrame>& frames,
                                      uint32_t w, uint32_t h,
                                      const TextureFetcher& fetch);

}
