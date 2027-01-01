#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "omc/app/command_bind.hpp"
#include "omc/render/console_panel.hpp"
#include "omc/app/hud_blit.hpp"
#include "omc/app/hud_catalog_cache.hpp"
#include "omc/app/hud_frame.hpp"
#include "omc/app/hud_layout.hpp"
#include "omc/app/hud_render.hpp"
#include "omc/app/touch_hud.hpp"
#include "omc/app/label_look.hpp"
#include "omc/app/match_result.hpp"
#include "omc/app/melee_models.hpp"
#include "omc/app/ui_icons.hpp"
#include "omc/render/font_ttf.hpp"
#include "omc/render/mat4.hpp"
#include "omc/render/unit_overlay.hpp"
#include "omc/ui/layout.hpp"

namespace omc::render {
struct ActorDriver;
class FrameProfLap;
}

namespace omc::formats {
struct Model;
}

namespace omc::app {

class Control;
class ControlGroups;
class HudButtons;
class MessageLog;
struct ArmedCommand;
struct CameraRig;
struct FogView;
struct HudUiState;
struct MatchContext;
struct MeleeLayout;
struct MissionPresentation;
struct OrderRules;
struct PointerInput;
struct TooltipInfo;

struct WireMask {
    int w = 0, h = 0;
    std::vector<std::uint8_t> cov;
};

struct HudGroupButton {
    int slot = -1;
    int count = 0;
    struct Rect {
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        int w() const { return x1 - x0; }
        int h() const { return y1 - y0; }
    } rect;
    std::string icon;
    std::string unit;
};

struct HudAlertItem {
    std::string text;
    std::string icon;
    float ttl = 0.0f;
    bool has_target = false;
    float tx = 0.0f, ty = 0.0f;
    HudGroupButton::Rect rect;
};

struct HudUnitPane {
    std::string name;
    std::string info;
    std::string type;
    std::string kills_line, rank_line;
    std::uint8_t label_rgb[3] = {0, 0, 0};
    float life_frac = 0.0f;
    HudGroupButton::Rect pane, life_bar;
};

struct HudHarvestLabel {
    int resource = 0;
    int current = 0;
    int ideal = 0;
    std::string prefix;
    std::string value;
    std::uint8_t value_rgb[3] = {0, 0, 0};
    HudGroupButton::Rect rect;
    bool drawn = false;
};

struct HudPortrait {
    std::string unit;
    std::string path;
    float fov_deg = 0.0f;
    HudGroupButton::Rect rect;
    bool drawn = false;
};

struct HudPageButton {
    int page = 0;
    HudGroupButton::Rect rect;
};

struct HudQueueSlot {
    std::string subject;
    float progress = 0.0f;
    std::string activity;
};

struct HudCardMark {
    bool autocast = false;
    float cooldown = 0.0f;
    bool lit = false;
};

struct HudPortraitCache {
    std::string path;
    std::uint32_t w = 0, h = 0;
    double at_ms = -1.0;
    std::vector<std::uint8_t> img;
};

struct HudPen {
    std::vector<std::uint8_t>& out;
    std::uint32_t view_w, view_h;
    bool blit_old;
    IconResampleCache& resample;

    hud_blit::Canvas canvas() const { return {out.data(), int(view_w), int(view_h)}; }
    void text(int x, int y, const std::string& text, int s, std::uint8_t r, std::uint8_t g, std::uint8_t b) const;
    void box(int x0, int y0, int x1, int y1, std::uint8_t r, std::uint8_t g, std::uint8_t b) const;
    void wash(const HudRect& at, int r, int g, int b) const;
    void bar(const HudRect& slot, float fill, std::uint8_t r, std::uint8_t g, std::uint8_t b) const;
    void solid(int x0, int y0, int x1, int y1, const int rgb[3]) const;
    void upper_half(const IconAtlas::Icon& ic, const HudRect& at, const int tint[3]) const;
    void tinted(const IconAtlas::Icon& ic, int x0, int y0, int x1, int y1, float r, float g, float b) const;
    void glow(const IconAtlas::Icon& ic, int x0, int y0, int x1, int y1, float strength, float r, float g, float b) const;
    void icon(const IconAtlas::Icon& ic, int x0, int y0, int x1, int y1) const;
    void nine(const IconAtlas::Icon& ic, double x0, double y0, double x1, double y1, double corner, float r, float g, float b,
              float add) const;

private:
    void mix(int x, int y, const float rgb[3], float a) const;
    void tinted_layer(const std::vector<float>& layer, const hud_blit::Box& at, const float tint[3]) const;
    void tinted_direct(const IconAtlas::Icon& ic, const hud_blit::Box& at, const float tint[3], bool nearest) const;
    void glow_old(const IconAtlas::Icon& ic, const hud_blit::Box& at, float strength, const float tint[3]) const;
    void shrunk_layer(const std::vector<double>& layer, const hud_blit::Box& at) const;
    void shrunk_direct(const IconAtlas::Icon& ic, const hud_blit::Box& at) const;
    void nearest_old(const IconAtlas::Icon& ic, const hud_blit::Box& at) const;
    void nine_old(const IconAtlas::Icon& ic, double x0, double y0, double x1, double y1, double corner, const float mul[3],
                  float add) const;
};

struct HudPass {
    HudPen pen;
    render::FrameProfLap& lap;
    const CameraRig& camera;
    const FogView& fog;
    const ArmedCommand& armed;
    const PointerInput& pointer;
    const OrderRules& rules;
    const render::ActorDriver& driver;
    const MeleeLayout& layout;
    const MissionPresentation& presentation;
    const MessageLog& messages;
    const ControlGroups& groups;
    const HudButtons& buttons;
    const HudUiState& ui;
    float mouse_x, mouse_y;
    bool alt_held;
    bool warming;
    int viewed;
    int race;
    MatchResult::Outcome outcome;

    bool info_off = false, alerts_off = false;
    bool alert_panel = false;
    std::uint32_t single = 0xFFFFFFFFu, own_single = 0xFFFFFFFFu;
    bool foreign = false;
    HudContent content = {};
    std::vector<HudQueueSlot> queue = {};
    std::vector<std::string> attributes = {};
    ConsolePanel console = {};
    int forced_px = 0;
    std::vector<std::uint32_t> group_pane = {};
    int group_pages = 0;
    bool unit_pane = false;
    bool tiled = false;
    bool cell_art = false;

    double scale() const;
    int px(double pt) const { return int(pt * scale() + 0.5); }
    bool banner() const { return MatchResult::banner(outcome)[0] != '\0'; }
};

struct HudView {
    using ConsoleRenderer = std::function<ConsoleTexture(casc::Storage&, const data::Catalog&, const std::string&,
                                                         std::uint32_t, std::uint32_t)>;
    using PortraitRenderer = std::function<std::vector<std::uint8_t>(casc::Storage&, const formats::Model&, float fov_rad,
                                                                     int cam_bone, float znear, float zfar, std::uint32_t w, std::uint32_t h,
                                                                     const data::EnvLight* env)>;

    static constexpr const char* kHudReadoutStyle = "ResourcePanel";

    HudView() = default;
    HudView(const HudView&) = delete;
    HudView& operator=(const HudView&) = delete;
    ~HudView();

    std::vector<HudGroupButton> group_buttons;
    HudRect empty_group_tab{0, 0, 0, 0};
    int empty_group_slot = 1;
    HudEdges edges;
    std::vector<HudAlertItem> alert_items;
    HudUnitPane unit_pane;
    std::vector<HudHarvestLabel> harvest_labels;
    std::vector<EquipmentEntry> equipment;
    HudPortrait portrait;
    int group_page = 0;
    std::vector<std::uint32_t> group_pane_ids;
    std::vector<HudPageButton> page_buttons;
    CommandTooltipBox tooltip;
    bool tooltip_border = false;
    int tooltip_x = 0, tooltip_y = 0;

    render::UnitOverlay::StatusBarOptions::Mode bar_mode = render::UnitOverlay::StatusBarOptions::Mode::Normal;
    bool keep_status_layer = false;
    std::vector<std::uint8_t> status_layer;
    std::vector<float> trail_life, trail_shield, rate_life, rate_shield;
    int trail_tick = -1;
    std::vector<double> flash_hp;
    std::vector<double> flash_ms;

    IconAtlas icons;
    HudCatalogCache catalog;
    ConsoleTexture console_tex;
    ConsoleRenderer console_renderer;
    const HudAuthoredRects* authored = nullptr;
    PortraitRenderer portrait_renderer;
    float portrait_hz = 0.0f;
    bool portrait_async = false;
    std::uint32_t last_portrait_w = 0, last_portrait_h = 0;

    const render::OverlayFont* style_face(const MatchContext& ctx, const std::string& font_path);
    void ensure_overlay_font(const MatchContext& ctx);
    void load_overlay_font(const MatchContext& ctx);
    void make_ahead(const MatchContext& ctx, int race);
    const ui::StyleSet* style_set(const MatchContext& ctx);
    LabelLook look(const MatchContext& ctx, const std::string& authored_id, int race);
    void ensure_console(const MatchContext& ctx, int race, bool race_open, std::uint32_t view_w, std::uint32_t view_h);
    void refresh_console() { console_tried_ = false; }
    void refresh_layout(const MatchContext& ctx, std::uint32_t view_w, std::uint32_t view_h);
    void refresh_edges(const MatchContext& ctx, std::uint32_t view_w, std::uint32_t view_h);
    double edge_left() const { return double(edges.left) * double(ref_height()) / double(std::max(1u, edges_h_)); }
    double edge_right() const { return double(edges.right) * double(ref_height()) / double(std::max(1u, edges_h_)); }
    ConsolePanel console_view(int race) const;
    void clear_model_caches();

    bool take_first_mark();
    bool first_mark_due() const { return !mem_marked_; }
    void prefetch_queued(const MatchContext& ctx);
    void begin_frame(const MatchContext& ctx);

    void fill_content(const MatchContext& ctx, HudPass& pass);
    void fill_minimap(const MatchContext& ctx, HudPass& pass);
    CameraFootprint camera_quad(const MatchContext& ctx, const HudPass& pass, const Control& ctrl);
    void trace_map(const HudPass& pass);
    void lay_out(const MatchContext& ctx, HudPass& pass, const std::vector<std::uint32_t>& ordered);
    void render_frame(const MatchContext& ctx, HudPass& pass, const CameraFootprint& cam, const MinimapBackdrop& backdrop);

    void render_status(const MatchContext& ctx, HudPass& pass, const std::vector<std::uint32_t>& shown,
                       std::unordered_map<std::string, float>& display_heights);
    static bool veiled(const MatchContext& ctx, const HudPass& pass);
    static void draw_veil(const MatchContext& ctx, HudPass& pass, const Control& ctrl);
    void compose_banded(HudPass& pass) const;
    void compose_status(HudPass& pass) const;
    void compose_frame(HudPass& pass) const;

    struct HarvestSpot {
        int sx, sy, cur, ideal, res;
    };
    static std::vector<HarvestSpot> harvest_spots(const MatchContext& ctx, const HudPass& pass, const Control& ctrl);
    static void draw_placement(const MatchContext& ctx, HudPass& pass, const Control& ctrl);
    void draw_paths_old(const MatchContext& ctx, HudPass& pass, const Control& ctrl);

    void draw_group_portrait(const MatchContext& ctx, HudPass& pass);
    void draw_unit(const MatchContext& ctx, HudPass& pass);
    void draw_progress(const MatchContext& ctx, HudPass& pass);
    void draw_resource_icons(const MatchContext& ctx, HudPass& pass);
    void draw_harvest_labels(const MatchContext& ctx, HudPass& pass, const std::vector<HarvestSpot>& spots);
    void draw_menu_bar(const MatchContext& ctx, HudPass& pass, double bottom = 1200.0 - 267.0, double inset = 0.0);
    void draw_touch_plus(const MatchContext& ctx, HudPass& pass);
    void draw_console_widgets(const MatchContext& ctx, HudPass& pass);
    void draw_control_groups(const MatchContext& ctx, HudPass& pass);
    void draw_alerts(const MatchContext& ctx, HudPass& pass);
    void draw_page_buttons(const MatchContext& ctx, HudPass& pass);
    void draw_group_pane(const MatchContext& ctx, HudPass& pass);
    void draw_behaviors(const MatchContext& ctx, HudPass& pass);
    void draw_single_slots(const MatchContext& ctx, HudPass& pass);
    void draw_card(const MatchContext& ctx, HudPass& pass, const CommandCard& card,
                   const std::array<HudCardMark, CommandCard::kSlots>& marks);
    void draw_tooltip(const MatchContext& ctx, HudPass& pass, const std::optional<TooltipInfo>& tip);

private:
    struct StatusRows {
        std::vector<float> anchor_z, bar_w, bar_off;
        std::vector<std::uint8_t> rows_off, cargo_ok;
    };
    struct UnitLook {
        std::uint32_t id = 0;
        int race = 0;
        float life = 1.0f;
        std::string name;
        HudRect panel;
    };
    struct PaneText {
        double sc = 1.0;
        bool solved = false;
        int x0 = 0, x1 = 0;
        double centre = 0.0;
        std::uint32_t view_h = 0;
        int centred_x(int w, int em_px) const;
    };
    struct CellLook {
        HudRect at;
        bool active = false, grey = false;
        HudCardMark mark;
    };
    struct TipText {
        LabelLook head, body, req, res;
        double sc = 1.0;
        std::string hotkey, time;
        std::vector<std::pair<std::string, std::string>> costs;
        std::vector<std::string> req_lines, tip_lines;
        float line_ref = 0.0f;
        CommandTooltipBox box;
        int race = 0;
        std::string suffix;
    };

    void lead_race(const MatchContext& ctx, HudPass& pass) const;
    void neutral_summary(const MatchContext& ctx, HudPass& pass) const;
    void message_styles(const MatchContext& ctx, HudPass& pass);
    static void message_lines(HudPass& pass);
    void message_pings(const MatchContext& ctx, HudPass& pass) const;
    void minimap_radar(const MatchContext& ctx, HudPass& pass);
    void minimap_priority(const MatchContext& ctx, HudPass& pass);
    void minimap_colours(const MatchContext& ctx, HudPass& pass) const;
    void minimap_flashes(const MatchContext& ctx, HudPass& pass);
    void minimap_look(const MatchContext& ctx, HudPass& pass);
    void pick_group_pane(const MatchContext& ctx, HudPass& pass, const std::vector<std::uint32_t>& ordered);

    StatusRows status_rows(const MatchContext& ctx, const HudPass& pass, std::unordered_map<std::string, float>& display_heights);
    float overhead_top(const MatchContext& ctx, const std::string& type, const formats::Model& m, float top);
    float bar_offset(const MatchContext& ctx, const std::string& type);
    float bar_width(const MatchContext& ctx, const std::string& type);
    std::uint8_t bar_rows_off(const MatchContext& ctx, const std::string& type);
    void check_cargo(const MatchContext& ctx, const HudPass& pass, StatusRows& rows);
    void advance_trails(const MatchContext& ctx);
    void status_over(std::uint8_t* row, int y, int view_w) const;

    void draw_portrait(const MatchContext& ctx, HudPass& pass, const std::string& type);
    std::vector<std::uint8_t> portrait_image(const MatchContext& ctx, HudPass& pass, const MeleeModels::Portrait& p, std::uint32_t w,
                                             std::uint32_t h);
    void console_over_portrait(HudPass& pass, const HudGroupButton::Rect& at) const;

    void draw_vitals(const MatchContext& ctx, HudPass& pass, const UnitLook& u);
    void draw_unit_text(const MatchContext& ctx, HudPass& pass, const UnitLook& u);
    void draw_unit_name(const MatchContext& ctx, HudPass& pass, const PaneText& text, const HudUnitPane& pane);
    void draw_unit_info(const MatchContext& ctx, HudPass& pass, const UnitLook& u, const PaneText& text, HudUnitPane& pane);
    void draw_unit_kills(const MatchContext& ctx, HudPass& pass, const UnitLook& u, const PaneText& text, const LabelLook& look,
                         HudUnitPane& pane);
    void draw_unit_type(const MatchContext& ctx, HudPass& pass, const UnitLook& u, const PaneText& text, HudUnitPane& pane);
    bool draw_unit_wireframe(const MatchContext& ctx, HudPass& pass, const UnitLook& u);
    void draw_unit_mask(const MatchContext& ctx, HudPass& pass, const UnitLook& u, const formats::Model& model);

    std::string harvest_text(const MatchContext& ctx, const HarvestSpot& spot, std::string& icon_ref, std::size_t& value_at) const;
    void draw_harvest_label(const MatchContext& ctx, HudPass& pass, const HarvestSpot& spot, int font_px, const std::string& suffix);

    const render::OverlayFont* style_font(const MatchContext& ctx, const char* style, const char* fallback, int race);
    void draw_minimap_buttons(const MatchContext& ctx, HudPass& pass);
    void draw_helper_buttons(const MatchContext& ctx, HudPass& pass);
    void draw_helper_count(const MatchContext& ctx, HudPass& pass, double left, double top, int count);
    void draw_clock(const MatchContext& ctx, HudPass& pass);
    void draw_alliance_button(const MatchContext& ctx, HudPass& pass);
    void draw_social_badge(const MatchContext& ctx, HudPass& pass, double x0, double y0);
    void draw_menu_label(const MatchContext& ctx, HudPass& pass, double x0, double y0, double width);

    std::string group_button_art(const MatchContext& ctx, HudPass& pass);
    void draw_group_index(const MatchContext& ctx, HudPass& pass, const char* index, float bx, float by);
    void draw_group_count(const MatchContext& ctx, HudPass& pass, const char* count, float bx, float by);
    bool draw_group_wireframe(const MatchContext& ctx, HudPass& pass, const std::string& type, float life, const HudRect& s);

    void draw_slot_icon(const MatchContext& ctx, HudPass& pass, const HudRect& s, const std::string& id);
    bool draw_queue_border(const MatchContext& ctx, HudPass& pass, const HudRect& s, int slot, const int tint[3]);
    void draw_queue_rest(const MatchContext& ctx, HudPass& pass);
    void draw_queue_activity(const MatchContext& ctx, HudPass& pass);
    void draw_queue_slots(const MatchContext& ctx, HudPass& pass, const int border[3]);
    void draw_equipment(const MatchContext& ctx, HudPass& pass);
    void draw_equipment_level(const MatchContext& ctx, HudPass& pass, const HudRect& s, int level);
    void draw_cargo(const MatchContext& ctx, HudPass& pass, const int border[3]);

    void draw_cell_base(const MatchContext& ctx, HudPass& pass, const CommandButton& btn, const CellLook& cell);
    void draw_cell_icon(const MatchContext& ctx, HudPass& pass, const CommandButton& btn, const CellLook& cell);
    void draw_cell_charges(const MatchContext& ctx, HudPass& pass, const CommandButton& btn, const CellLook& cell);
    void draw_cell_shade(HudPass& pass, const CommandButton& btn, const CellLook& cell) const;

    float width_ref(const MatchContext& ctx, const LabelLook& l, double sc, const std::string& text);
    std::vector<std::string> wrap_label(const MatchContext& ctx, const LabelLook& l, double sc, const std::string& text, float width);
    bool tooltip_styles(const MatchContext& ctx, const HudPass& pass, TipText& text);
    bool tooltip_measure(const MatchContext& ctx, const TooltipInfo& tip, TipText& text);
    void tooltip_place(const HudPass& pass, const TipText& text, int w, int h);
    void tooltip_back(const MatchContext& ctx, HudPass& pass, const TipText& text, int w, int h);
    void tooltip_icon(const MatchContext& ctx, HudPass& pass, const TipText& text, const std::string& frame, const std::string& ref);
    void tooltip_label(const MatchContext& ctx, HudPass& pass, const TipText& text, const std::string& frame, const LabelLook& l,
                       const std::vector<std::string>& lines, float step);
    bool draw_command_tooltip(const MatchContext& ctx, HudPass& pass, const TooltipInfo& tip);
    static void draw_plain_tooltip(HudPass& pass, const TooltipInfo& tip);
    void draw_button_tooltip(const MatchContext& ctx, HudPass& pass);

    render::OverlayFont overlay_font_;
    bool overlay_font_tried_ = false;
    std::map<std::string, render::OverlayFont> style_faces_;
    ui::StyleSet style_;
    bool style_tried_ = false;
    std::set<std::string> traced_styles_;

    bool console_tried_ = false;
    int console_race_ = -1;
    std::uint32_t console_view_w_ = 0, console_view_h_ = 0;
    int console_left_ = 0, console_right_ = 0;
    std::uint32_t edges_h_ = 0, moved_h_ = 0;
    HudEdges moved_edges_;
    HudAuthoredRects moved_;
    const HudAuthoredRects* moved_from_ = nullptr;

    IconResampleCache resample_;
    std::map<std::string, IconAtlas::Icon> alliance_halves_;
    HudFrame frame_;
    int quad_traced_ = 0;
    bool map_traced_ = false;
    bool clock_traced_ = false;

    std::unordered_map<std::uint64_t, WireMask> wire_masks_;
    std::unordered_map<std::uint64_t, float> ref_z_;
    std::unordered_map<std::string, float> bar_offsets_;
    std::unordered_map<std::string, float> bar_widths_;
    std::unordered_map<std::string, std::uint8_t> bar_rows_off_;
    std::unordered_map<std::string, std::string> load_requirements_;
    std::vector<std::uint32_t> traced_bodies_;
    render::UnitOverlay unit_overlay_;
    render::StatusLayer status_tiles_;
    std::vector<std::uint8_t> status_px_;
    int status_y0_ = 0, status_y1_ = -1;

    HudPortraitCache portrait_cache_;
    std::uint32_t portrait_lead_ = 0xFFFFFFFFu;
    double portrait_start_ms_ = 0.0;
    std::uint32_t told_w_ = 0, told_h_ = 0;

    std::uint32_t prefetch_tick_ = 0;
    std::set<std::string> prefetched_types_;
    bool mem_marked_ = false;

public:
    IconResampleCache& resample() { return resample_; }
};

}
