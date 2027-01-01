#include "match_internal.hpp"

namespace omc::app {

void MeleeGame::production_keys(const render::InputState& in, const MeleePlayerLayout& pl) {
    auto selected_worker = [&]() -> std::uint32_t {
        for (std::uint32_t id : selection_)
            if (id < world_.units().size() && world_.unit(id).alive &&
                world_.unit(id).is_worker && world_.unit(id).player == cfg_.human_player)
                return id;
        return sim::kNoTarget;
    };
    static const bool kFixedKeysOld = std::getenv("OMC_FIXED_TB_KEYS_OLD") != nullptr;
    const bool fixed_keys = kFixedKeysOld || !cat_;
    const bool do_build = fixed_keys && (in.key_build && !pointer_.prev_keys.build);
    if (do_build && !order_rules_.producer_pending && order_rules_.producer == sim::kNoTarget &&
        selected_worker() != sim::kNoTarget) {
        armed_.build = true;
        armed_.proto = order_rules_.build.producer_proto;
        armed_.cost = order_rules_.build.producer_cost;
        armed_.gas_cost = order_rules_.build.producer_gas;
        armed_.time = order_rules_.build.producer_build_time;
        armed_.clear_moves();
    }

    const bool do_train = fixed_keys && (in.key_train && !pointer_.prev_keys.train);
    if (do_train && order_rules_.producer != sim::kNoTarget) {
        const ai::BuildItem& au = pl.config.army_unit;
        train_unit(order_rules_.producer, au.proto, au.minerals, au.gas,
                             au.build_time, MeleeCommands::kPendingCap, 1);
    }
}

void MeleeGame::start_queued_builds() {
    std::vector<std::uint32_t> issued_this_frame;
    for (std::size_t i = 0; i < order_rules_.build_queue.size();) {
        const QueuedBuild& q = order_rules_.build_queue[i];
        const bool worker_free =
            q.worker < world_.units().size() && world_.unit(q.worker).alive &&
            !world_.worker_committed(q.worker) && !net_build_sent(q.worker) &&
            std::find(issued_this_frame.begin(), issued_this_frame.end(), q.worker) ==
                issued_this_frame.end();
        if (!worker_free || world_.player(cfg_.human_player).minerals < q.cost + net_build_minerals() ||
            world_.player(cfg_.human_player).gas < q.gas + net_build_gas()) {
            ++i;
            continue;
        }
        if (worker_build(q.worker, q.x, q.y, q.proto, q.cost, q.gas, q.time,
                                      sim::Fixed::from_int(2), build_verb_for(q.worker))) {
            cue_build_issued(q.worker, q.x, q.y, q.proto.catalog_id);
            if (q.is_producer) order_rules_.producer_pending = true;
        }
        issued_this_frame.push_back(q.worker);
        order_rules_.build_queue.erase(order_rules_.build_queue.begin() + i);
    }
}

void MeleeGame::group_hotkeys(const data::StringTable& hk, const render::InputState& kin) {
    for (int d = 0; d < 10; ++d) {
        const std::string n = std::to_string(d);
        if (ui_hotkey_fires(hk, ("ControlGroupAssignAndSteal" + n).c_str(), kin)) {
            steal_control_groups(d);
            set_control_group(d, selection_);
        } else if (ui_hotkey_fires(hk, ("ControlGroupAppendAndSteal" + n).c_str(), kin)) {
            steal_control_groups(d);
            groups_.append(d, selection_);
        } else if (ui_hotkey_fires(hk, ("ControlGroupAssign" + n).c_str(), kin)) {
            set_control_group(d, selection_);
        } else if (ui_hotkey_fires(hk, ("ControlGroupAppend" + n).c_str(), kin)) {
            groups_.append(d, selection_);
        } else if (ui_hotkey_fires(hk, ("ControlGroupRecall" + n).c_str(), kin)) {
            std::vector<uint32_t> g = groups_.recall(d);
            if (!g.empty()) set_selection(g);
            recall_double_tap(d);
        }
    }
}

void MeleeGame::selection_hotkeys(const render::InputState& in) {
    groups_.prune(world_);
    render::InputState kin = in;
    for (int d = 0; d < 10; ++d) {
        if (in.key_num[d] && !prev_num_[d]) kin.key_tokens.push_back(std::string(1, char('0' + d)));
        prev_num_[d] = in.key_num[d];
    }
    const data::StringTable& hk = cat_->hotkeys();
    static const bool keys_old = std::getenv("OMC_SELECT_KEYS_OLD") != nullptr;
    const std::vector<std::uint32_t> before = selection_;
    group_hotkeys(hk, kin);
    if (ui_hotkey_fires(hk, "IdleWorker", kin)) {
        float cx = 0.0f, cy = 0.0f;
        const bool found = select_next_idle_worker() != sim::kNoTarget;
        if (found && !keys_old && take_double_tap(kHeroTapSlot - 2) && selection_centre(cx, cy))
            camera_.control.focus = {cx, cy, ground_z_at(cx, cy)};
    }
    if (ui_hotkey_fires(hk, "ArmySelect", kin)) {
        const std::vector<uint32_t> army = army_units();
        set_selection(army);
        float cx = 0.0f, cy = 0.0f;
        if (!army.empty() && !OMC_ENV_ONCE("OMC_ARMY_CENTRE_OLD") && take_double_tap(kHeroTapSlot - 1) && selection_centre(cx, cy))
            camera_.control.focus = {cx, cy, ground_z_at(cx, cy)};
    }
    if (ui_hotkey_fires(hk, "TownCamera", kin)) camera_.show_next_town(ctx_);
    if (!keys_old && selection_ != before) {
        cancel_ability_cast();
        clear_armed_modals();
    }
}

void MeleeGame::selection_digits(const render::InputState& in) {
    groups_.prune(world_);
    for (int d = 0; d < 10; ++d) {
        if (in.key_num[d] && !prev_num_[d]) {
            if (in.key_ctrl) {
                set_control_group(d, selection_);
            } else {
                std::vector<uint32_t> g = groups_.recall(d);
                if (!g.empty()) set_selection(g);
                recall_double_tap(d);
            }
        }
        prev_num_[d] = in.key_num[d];
    }
}

void MeleeGame::view_hotkeys(const data::StringTable& hk, const render::InputState& in) {
    if (ui_hotkey_fires(hk, "SubgroupNext", in) || ui_hotkey_fires(hk, "SubgroupPrev", in)) {
        rebuild_subgroups();
        const std::size_t n = armed_.groups.subgroups.size();
        if (n > 1) {
            const bool next = ui_hotkey_fires(hk, "SubgroupNext", in);
            armed_.groups.active = next ? (armed_.groups.active + 1) % n : (armed_.groups.active + n - 1) % n;
        }
    }
    camera_.bookmark_keys(ctx_, hk, in);
    if (ui_hotkey_fires(hk, "CameraFollow", in)) {
        if (camera_.follow.active) camera_.follow.stop();
        else if (!selection_.empty()) camera_.follow.start();
    } else if (ui_hotkey_fires(hk, "CameraCenter", in)) {
        float cx = 0.0f, cy = 0.0f;
        if (selection_centre(cx, cy)) camera_.control.focus = {cx, cy, ground_z_at(cx, cy)};
    }
    const int sp = int(ctx_.clock.speed());
    if (ui_hotkey_fires(hk, "GameSpeedInc", in) && sp < int(GameClock::Speed::Faster))
        request_speed(GameClock::Speed(sp + 1));
    else if (ui_hotkey_fires(hk, "GameSpeedDec", in) && sp > int(GameClock::Speed::Slower))
        request_speed(GameClock::Speed(sp - 1));
}

}
