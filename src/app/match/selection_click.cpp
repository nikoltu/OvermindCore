#include "match_internal.hpp"

namespace omc::app {

namespace {

std::vector<std::uint32_t> whole_brood(sim::World& world, std::uint32_t id) {
    const sim::Unit& one = world.unit(id);
    std::vector<std::uint32_t> out{id};
    if (one.spawn_parent == sim::kNoTarget) return out;
    for (const sim::Unit& u : world.units())
        if (u.id != id && u.alive && !u.loaded && !u.hidden && u.player == one.player && u.spawn_parent == one.spawn_parent && u.catalog_id == one.catalog_id) out.push_back(u.id);
    return out;
}

}

void MeleeGame::release_drag(const PointerFrame& f) {
    const render::InputState& in = f.in;
    const Control& ctrl = f.ctrl;
    pointer_.dragging = false;
    const bool marquee = pointer_.dragged_to(in.mouse_x, in.mouse_y);
    const std::vector<std::uint32_t> before = selection_;
    select_under(f, marquee);
    const bool clicked_nothing = selection_.empty();
    pointer_.select_click = !marquee;
    const bool kept = keep_owned_selection(f, before, marquee);
    if (!kept) {
        if (!marquee && selection_.size() > 1) select_nearest(f);
        static const bool add_all_type_old = std::getenv("OMC_ADD_ALL_TYPE_OLD") != nullptr;
        const bool all_typed = !add_all_type_old && in.shift && in.key_ctrl && !marquee;
        if (all_typed && selection_.size() == 1 && human_owns(selection_[0])) add_same_type(f, before);
        if (!all_typed && in.shift && !before.empty() && !selection_.empty() && human_owns(selection_[0]))
            merge_selection(before, marquee);
        else if (!all_typed && !marquee && selection_.size() == 1 && selection_[0] < world_.units().size())
            select_twice(f);
        else
            pointer_.forget_click();
        static const bool click_old = std::getenv("OMC_CLICK_PICK_OLD") != nullptr;
        if (selection_.empty() && !marquee && click_old) {
            const std::uint32_t enemy = ctrl.pick_target(world_, f.at());
            if (enemy != sim::kNoTarget) set_selection({enemy});
        }
        if (selection_.empty()) select_neutral(f);
    } else {
        pointer_.forget_click();
    }
    static const bool empty_clears_old = std::getenv("OMC_EMPTY_CLICK_CLEARS_OLD") != nullptr;
    if (!marquee && clicked_nothing && selection_.empty() && !empty_clears_old) set_selection(before);
    if (player_options().select_conjoined && !marquee && !in.shift && selection_.size() == 1 && human_owns(selection_[0])) {
        const std::vector<std::uint32_t> brood = whole_brood(world_, selection_[0]);
        if (brood.size() > 1) select_capped(brood);
    }
    if (!player_options().select_foreign && !std::all_of(selection_.begin(), selection_.end(), [&](std::uint32_t id) { return human_owns(id); })) {
        std::vector<std::uint32_t> own;
        for (const std::uint32_t id : selection_)
            if (human_owns(id)) own.push_back(id);
        set_selection(own.empty() ? before : own);
    }
}

bool MeleeGame::human_owns(std::uint32_t id) const {
    return id < world_.units().size() && world_.unit(id).player == cfg_.human_player;
}

void MeleeGame::select_under(const PointerFrame& f, bool marquee) {
    const render::InputState& in = f.in;
    const Control& ctrl = f.ctrl;
    static const bool click_old = std::getenv("OMC_CLICK_PICK_OLD") != nullptr;
    if (!marquee && !click_old) {
        const std::uint32_t hit = click_select_at(ctrl, f.at());
        set_selection(hit == sim::kNoTarget ? std::vector<std::uint32_t>{} : std::vector<std::uint32_t>{hit});
        return;
    }
    const ScreenRect box = marquee ? ScreenRect{pointer_.drag_x0, pointer_.drag_y0, in.mouse_x, in.mouse_y}
                                   : ScreenRect{in.mouse_x - 6.0f, in.mouse_y - 6.0f, in.mouse_x + 6.0f,
                                       in.mouse_y + 6.0f};
    set_selection(ctrl.box_select(world_, box, marquee));
}

bool MeleeGame::keep_owned_selection(const PointerFrame& f, const std::vector<std::uint32_t>& before, bool marquee) {
    const render::InputState& in = f.in;
    if (!pointer_.select_rules_672 || !in.shift || before.empty() || selection_.empty()) return false;
    auto owned = [&](const std::vector<std::uint32_t>& v) {
        return std::any_of(v.begin(), v.end(), [&](std::uint32_t id) { return human_owns(id); });
    };
    const bool prev_own = owned(before);
    if (prev_own && owned(selection_)) return false;
    if (!prev_own && !marquee && !in.key_ctrl && selection_.size() == 1 && before.size() == 1 &&
        selection_[0] == before[0])
        set_selection({});
    else
        set_selection(before);
    return true;
}

void MeleeGame::select_nearest(const PointerFrame& f) {
    const Control& ctrl = f.ctrl;
    sim::Fixed wx, wy;
    if (ctrl.ground_point(world_, f.at(), wx, wy)) {
        std::uint32_t best = selection_[0];
        sim::Fixed best_d2;
        bool first = true;
        for (std::uint32_t id : selection_) {
            if (id >= world_.units().size()) continue;
            const sim::Fixed dx = world_.unit(id).x - wx, dy = world_.unit(id).y - wy;
            const sim::Fixed d2 = dx * dx + dy * dy;
            if (first || d2 < best_d2) { best = id; best_d2 = d2; first = false; }
        }
        set_selection({best});
    } else {
        selection_.resize(1);
    }
}

std::vector<std::uint32_t> MeleeGame::same_type_on_screen(const PointerFrame& f, const sim::Unit& picked) const {
    const render::InputState& in = f.in;
    const Control& ctrl = f.ctrl;
    static const bool kFormSelectOld = std::getenv("OMC_FORM_SELECT_OLD") != nullptr;
    auto select_type_of = [&](const Unit& u) {
        return cat_->unit_select_alias(kFormSelectOld ? u.catalog_id : form_unit_id(*cat_, u));
    };
    std::vector<std::uint32_t> same;
    for (const Unit& u : world_.units()) {
        if (!u.alive || u.player != picked.player || u.loaded || u.in_gas_structure) continue;
        const bool same_type = !picked.catalog_id.empty()
                                   ? (cat_ ? select_type_of(u) == select_type_of(picked)
                                           : u.catalog_id == picked.catalog_id)
                                   : (u.id < layout_.unit_type.size() && picked.id < layout_.unit_type.size() &&
                                      layout_.unit_type[u.id] == layout_.unit_type[picked.id]);
        if (!same_type) continue;
        float sx = 0.0f, sy = 0.0f;
        if (!ctrl.project_on_ground(float(u.x.to_double()), float(u.y.to_double()), sx, sy)) continue;
        if (sx < 0.0f || sy < 0.0f || sx >= float(in.view_w) || sy >= float(in.view_h)) continue;
        same.push_back(u.id);
    }
    if (pointer_.select_rules_672 && same.size() > Control::kSelectionCap) same.resize(Control::kSelectionCap);
    return same;
}

void MeleeGame::select_capped(std::vector<std::uint32_t> v) {
    if (pointer_.select_rules_672 && v.size() > Control::kSelectionCap) v.resize(Control::kSelectionCap);
    set_selection(std::move(v));
}

void MeleeGame::add_same_type(const PointerFrame& f, std::vector<std::uint32_t> merged) {
    for (std::uint32_t id : same_type_on_screen(f, world_.unit(selection_[0])))
        if (std::find(merged.begin(), merged.end(), id) == merged.end()) merged.push_back(id);
    select_capped(std::move(merged));
}

void MeleeGame::merge_selection(std::vector<std::uint32_t> merged, bool marquee) {
    if (!marquee && selection_.size() == 1) {
        auto it = std::find(merged.begin(), merged.end(), selection_[0]);
        if (it != merged.end()) merged.erase(it);
        else merged.push_back(selection_[0]);
    } else {
        for (std::uint32_t id : selection_)
            if (std::find(merged.begin(), merged.end(), id) == merged.end()) merged.push_back(id);
    }
    select_capped(std::move(merged));
    pointer_.forget_click();
}

void MeleeGame::select_twice(const PointerFrame& f) {
    const render::InputState& in = f.in;
    const bool twice = in.key_ctrl || pointer_.second_click(clock_ms_, kDoubleClickMs, in.mouse_x, in.mouse_y);
    const Unit& picked = world_.unit(selection_[0]);
    if (!twice || picked.player != cfg_.human_player) {
        pointer_.keep_click(clock_ms_, in.mouse_x, in.mouse_y);
        return;
    }
    const std::vector<std::uint32_t> same = same_type_on_screen(f, picked);
    if (!same.empty()) set_selection(same);
    pointer_.forget_click();
}

void MeleeGame::select_neutral(const PointerFrame& f) {
    const Control& ctrl = f.ctrl;
    sim::Fixed wx, wy;
    if (ctrl.ground_point(world_, f.at(), wx, wy)) {
        for (const Unit& u : world_.units()) {
            if (!u.alive || u.player >= 0) continue;
            if (geyser_covered(u)) continue;
            const sim::Fixed dx = u.x - wx, dy = u.y - wy;
            const sim::Fixed rr = u.radius + sim::Fixed::from_ratio(1, 2);
            if (dx * dx + dy * dy <= rr * rr) { set_selection({u.id}); break; }
        }
    }
}

}
