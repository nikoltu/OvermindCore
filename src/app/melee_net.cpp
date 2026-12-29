#include <algorithm>
#include <utility>

#include "omc/app/match_result.hpp"
#include "omc/app/melee_game.hpp"
#include "omc/app/net_play.hpp"
#include "omc/rules/spawn.hpp"

namespace omc::app {

struct MeleeGame::NetBinding final : NetGame {
    MeleeGame& g;
    explicit NetBinding(MeleeGame& game) : g(game) {}

    bool make(const std::string& id, std::int32_t player, sim::Unit& out) const override {
        if (!g.cat_ || !g.cat_->find("CUnit", id)) return false;
        out = make_unit(*g.cat_, id, player);
        return true;
    }

    bool execute(std::int32_t player, const TimedOrder& t) override {
        if (player == g.cfg_.human_player && t.is_command && t.command.kind == sim::CommandKind::WorkerBuild) {
            const auto sent = std::find_if(g.net_builds_.begin(), g.net_builds_.end(),
                                           [&](const NetBuild& b) { return b.worker == t.unit_id; });
            if (sent != g.net_builds_.end()) g.net_builds_.erase(sent);
        }
        if (!t.is_command || t.command.proto.upgrades_folded == 0) return g.ctx_.match.execute(player, t);
        TimedOrder own = t;
        return g.proto_at_level(own.command.proto) && g.ctx_.match.execute(player, std::move(own));
    }

    void tick() override {
        g.scene_.prev_pos = g.scene_.curr_pos;
        if (!g.replay_drive_) g.note_speed(g.replay_.log);
        g.ctx_.match.tick(g.rules_);
    }

    void player_left(std::int32_t player, NetExit how) override {
        if (player < 0 || std::size_t(player) >= g.layout_.players.size()) return;
        TimedOrder leave;
        leave.is_action = true;
        leave.action = PlayerRules::leave_action();
        g.ctx_.match.execute(player, std::move(leave));
        g.net_exits_.push_back({player, how, g.world_.tick(), g.clock_ms_});
    }

    bool decided() const override {
        if (g.cfg_.no_victory) return false;
        if (g.world_.winning_team() != -1) return true;
        return MatchResult::evaluate(g.world_, 0, g.stalemate_ticks_) == MatchResult::Outcome::Draw;
    }

    const sim::World& world() const override { return g.world_; }
    std::uint64_t state_hash() const override { return g.ctx_.match.state_hash(); }
    const OrderLog* orders() const override { return &g.replay_.log; }
};

void MeleeGame::attach_net(NetPlay* net) {
    net_ = net;
    net_quit_ = false;
    net_builds_.clear();
    ctx_.clock.set_paused(false);
    hud_ui_.menu.paused_by_key = false;
    if (!net_) {
        ctx_.match.set_command_sender(nullptr);
        speed_lock_ = nullptr;
        return;
    }
    ctx_.match.set_command_sender([this](const TimedOrder& t) { net_->send_order(t); });
    ctx_.clock.set_speed(GameClock::Speed(net_->start().speed));
    speed_lock_ = [] { return true; };
}

bool MeleeGame::net_step(float dt_ms) {
    NetBinding game(*this);
    const int ran = net_->advance(game, double(dt_ms));
    accum_ms_ = float(net_->tick_phase_ms());
    const bool paused = net_->status().paused;
    ctx_.clock.set_paused(paused);
    hud_ui_.menu.paused_by_key = paused;
    return ran > 0;
}

bool MeleeGame::net_menu_frame(const render::InputState& in, float dt_ms, std::vector<render::SceneInstance>& scene,
                               render::Camera& cam) {
    render::InputState idle;
    idle.view_w = in.view_w;
    idle.view_h = in.view_h;
    idle.mouse_x = in.mouse_x;
    idle.mouse_y = in.mouse_y;
    idle.quit = in.quit;
    clock_ms_ -= double(dt_ms);
    pause_menu_open_ = false;
    const bool more = step(idle, dt_ms, scene, cam);
    pause_menu_open_ = outcome() == MatchResult::Outcome::Ongoing;
    return more;
}

void MeleeGame::net_toggle_pause() {
    const NetStatus s = net_->status();
    if (s.paused ? s.can_resume : s.can_pause) net_->request_pause(!s.paused);
}

bool MeleeGame::net_quit() {
    const NetStatus s = net_->status();
    if (net_quit_ || !s.running || s.decided || s.lost || s.desync) return true;
    net_quit_ = true;
    net_->surrender();
    return false;
}

bool MeleeGame::net_build_sent(std::uint32_t worker) const {
    return std::any_of(net_builds_.begin(), net_builds_.end(), [&](const NetBuild& b) { return b.worker == worker; });
}

int MeleeGame::net_build_minerals() const {
    int sum = 0;
    for (const NetBuild& b : net_builds_) sum += b.minerals;
    return sum;
}

int MeleeGame::net_build_gas() const {
    int sum = 0;
    for (const NetBuild& b : net_builds_) sum += b.gas;
    return sum;
}

bool MeleeGame::net_send_charged_build(std::uint32_t caster, sim::Fixed x, sim::Fixed y) {
    TimedOrder t;
    t.unit_id = caster;
    t.is_command = true;
    t.command.kind = sim::CommandKind::WorkerBuild;
    t.command.proto = armed_.proto;
    t.command.x = x;
    t.command.y = y;
    t.command.mineral_cost = armed_.cost;
    t.command.gas_cost = armed_.gas_cost;
    t.command.build_time = armed_.time;
    return ctx_.match.command(cfg_.human_player, t);
}

bool MeleeGame::net_send_nova(std::uint32_t caster, sim::Fixed x, sim::Fixed y) {
    ClientAction a;
    a.kind = ActionKind::CastPoint;
    a.units = {caster};
    a.abil = armed_.cast_abil;
    a.x = x;
    a.y = y;
    return act(std::move(a));
}

}
