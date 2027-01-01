#include "match_internal.hpp"

namespace omc::app {

double HudPass::scale() const {
    return double(pen.view_h) / double(ref_height());
}

HudView::~HudView() {
    if (draw::active_font() == &overlay_font_) draw::set_active_font(nullptr);
    for (const auto& kv : style_faces_)
        if (draw::active_font() == &kv.second) draw::set_active_font(nullptr);
}

void HudView::ensure_overlay_font(const MatchContext& ctx) {
    load_overlay_font(ctx);
    if (overlay_font_.valid()) draw::set_active_font(&overlay_font_);
}

void HudView::load_overlay_font(const MatchContext& ctx) {
    if (overlay_font_tried_) return;
    overlay_font_tried_ = true;
    if (!ctx.store) return;
    if (const ui::StyleSet* ss = style_set(ctx)) {
        const ui::FontStyle rp = ss->resolve(kHudReadoutStyle);
        if (!rp.font.empty()) {
            try {
                auto bytes = ctx.store->read_by_name("mods/core.sc2mod/base.sc2data/" + rp.font);
                if (overlay_font_.load(bytes)) return;
            } catch (const std::exception&) {   }
        }
    }
    static const char* kCandidates[] = {
        "mods/core.sc2mod/base.sc2data/UI/Fonts/Eurostile-Reg.otf",
        "mods/core.sc2mod/base.sc2data/UI/Fonts/Eurostile-Bol.otf",
        "mods/core.sc2mod/base.sc2data/UI/Fonts/BLQ55.ttf",
        "mods/core.sc2mod/base.sc2data/UI/Fonts/BLQ85.ttf",
        "mods/core.sc2mod/base.sc2data/UI/Fonts/bl.ttf",
    };
    for (const char* path : kCandidates) {
        try {
            auto bytes = ctx.store->read_by_name(path);
            if (overlay_font_.load(bytes)) return;
        } catch (const std::exception&) {   }
    }
}

const render::OverlayFont* HudView::style_face(const MatchContext& ctx, const std::string& font_path) {
    if (font_path.empty() || !ctx.store || OMC_ENV_ONCE("OMC_NO_HEADER_FACE")) return nullptr;
    auto it = style_faces_.find(font_path);
    if (it == style_faces_.end()) {
        it = style_faces_.emplace(font_path, render::OverlayFont{}).first;
        std::string p = font_path;
        for (char& ch : p)
            if (ch == '\\') ch = '/';
        try {
            auto bytes = ctx.store->read_by_name("mods/core.sc2mod/base.sc2data/" + p);
            it->second.load(bytes);
        } catch (const std::exception&) {   }
        if (std::getenv("OMC_LABEL_FACE_TRACE"))
            std::fprintf(stderr, "[labelface] %s loaded %d\n", p.c_str(), int(it->second.valid()));
    }
    return it->second.valid() ? &it->second : nullptr;
}

const ui::StyleSet* HudView::style_set(const MatchContext& ctx) {
    if (!style_tried_) {
        style_tried_ = true;
        if (ctx.store) {
            try {
                auto b = ctx.store->read_by_name(
                    "mods/core.sc2mod/base.sc2data/UI/FontStyles.SC2Style");
                style_.ingest(std::string(b.begin(), b.end()));
            } catch (const std::exception&) {   }
        }
    }
    return style_.style_count() ? &style_ : nullptr;
}

LabelLook HudView::look(const MatchContext& ctx, const std::string& authored_id, int race) {
    LabelLook out;
    const ui::StyleSet* const styles = style_set(ctx);
    if (!styles || authored_id.empty()) return out;
    std::size_t at = 0;
    while (at < authored_id.size() && authored_id[at] == '@') ++at;
    const std::string bare = authored_id.substr(at);
    if (bare.empty()) return out;
    const char* suffix = ui::layout_race_suffix(race);
    ui::FontStyle st;
    if (suffix && *suffix) st = styles->resolve(bare + "_" + suffix);
    if (!st.ok()) st = styles->resolve(bare);
    if (!st.ok()) return out;
    out.set = true;
    out.centred = st.hjustify == "Center";
    if (st.has_color) { out.r = st.r; out.g = st.g; out.b = st.b; }
    out.font = st.font;
    out.height = st.height;
    out.shadow = st.shadow;
    out.shadow_offset = st.shadow_offset;
    if (std::getenv("OMC_LABEL_FACE_TRACE") && traced_styles_.insert(bare).second)
        std::fprintf(stderr, "[labelface] style %s font %s height %d vjustify %s hjustify %s\n", bare.c_str(), st.font.c_str(), st.height,
                     st.vjustify.c_str(), st.hjustify.c_str());
    return out;
}

void HudView::refresh_edges(const MatchContext& ctx, std::uint32_t view_w, std::uint32_t view_h) {
    if (!view_w || !view_h) return;
    edges = hud_edges(ctx.store ? hud_authored_rects(*ctx.store, float(view_w) / float(view_h)) : nullptr, view_w, view_h);
    edges_h_ = view_h;
}

void HudView::ensure_console(const MatchContext& ctx, int race, bool race_open, std::uint32_t view_w, std::uint32_t view_h) {
    refresh_edges(ctx, view_w, view_h);
    const bool resized = console_renderer && ctx.cat && view_w && view_h && console_view_w_ && console_view_h_ &&
                         (view_w != console_view_w_ || view_h != console_view_h_ ||
                          edges.left + edges.right != console_left_ + console_right_);
    static const bool kFromHallOld = std::getenv("OMC_HUD_RACE_FROM_HALL_OLD") != nullptr;
    const bool race_changed = !kFromHallOld && console_tried_ && console_race_ != race;
    if (console_view_w_ && !resized && console_tex.ok() && edges.left != console_left_) {
        console_tex = console_between(console_inner(console_tex, console_left_, console_right_), edges.left, edges.right);
        console_left_ = edges.left;
        console_right_ = edges.right;
    }
    if (console_tried_ && !resized && !race_changed) return;
    if (race_open) return;
    console_tried_ = true;
    console_race_ = race;
    if (!ctx.store) return;
    if (console_renderer && ctx.cat) {
        console_tex = console_renderer(*ctx.store, *ctx.cat,
                                         console_skin_id_for_race(race), view_w ? view_w - std::uint32_t(edges.left + edges.right) : kConsoleFrameWidth, view_h);
        render::mem_mark("hud: console picture (offscreen render of the console models)");
        if (console_tex.ok()) {
            console_view_w_ = view_w;
            console_view_h_ = view_h;
            console_left_ = edges.left;
            console_right_ = edges.right;
            if (console_left_ || console_right_) console_tex = console_between(console_tex, console_left_, console_right_);
            return;
        }
    }
    console_tex = load_console(*ctx.store, race, ctx.cat);
}

ConsolePanel HudView::console_view(int race) const {
    ConsolePanel p;
    if (console_tex.ok()) {
        p.rgba = &console_tex.rgba;
        p.tw = int(console_tex.w);
        p.th = int(console_tex.h);
        p.race = race;
        p.picture = console_tex.picture;
    }
    p.authored = authored;
    return p;
}

void HudView::refresh_layout(const MatchContext& ctx, std::uint32_t view_w, std::uint32_t view_h) {
    if (!ctx.store || !view_w || !view_h) return;
    const bool first = authored == nullptr;
    refresh_edges(ctx, view_w, view_h);
    authored = hud_authored_rects(*ctx.store, float(view_w - std::uint32_t(edges.left + edges.right)) / float(view_h));
    if (authored && edges.any()) {
        if (moved_from_ != authored || moved_edges_ != edges || moved_h_ != view_h) {
            const float unit = ref_height() / float(view_h);
            moved_ = *authored;
            hud_move(moved_, float(edges.left) * unit, float(edges.left - (edges.top_right - edges.right)) * unit);
            moved_from_ = authored;
            moved_edges_ = edges;
            moved_h_ = view_h;
        }
        authored = &moved_;
    }
    if (first && authored) render::mem_mark("hud: layout set + GameUI solve");
}

void HudView::clear_model_caches() {
    wire_masks_.clear();
    ref_z_.clear();
    bar_offsets_.clear();
    bar_widths_.clear();
    bar_rows_off_.clear();
    load_requirements_.clear();
}

bool HudView::take_first_mark() {
    const bool first = !mem_marked_;
    mem_marked_ = true;
    return first;
}

void HudView::prefetch_queued(const MatchContext& ctx) {
    if (!portrait_async || !ctx.models || !ctx.store || (++prefetch_tick_ % 15) != 1) return;
    std::unordered_map<std::string, int> queued;
    for (std::int32_t pl = 0; pl < 16; ++pl) ctx.world.pending_by_type(pl, queued);
    for (const auto& kv : queued)
        if (prefetched_types_.insert(kv.first).second) ctx.models->prefetch(*ctx.store, kv.first);
}

void HudView::begin_frame(const MatchContext& ctx) {
    unit_pane = HudUnitPane{};
    harvest_labels.clear();
    equipment.clear();
    portrait = HudPortrait{};
    ensure_overlay_font(ctx);
}

}
