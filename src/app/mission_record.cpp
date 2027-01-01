#include "omc/app/melee_game.hpp"
#include "omc/render/actor_support.hpp"

#include <utility>

namespace omc::app {

void MeleeGame::start_mission_record(MissionRecord record, bool feed) {
    replay_.log.has_mission = true;
    replay_.log.mission = std::move(record);
    if (!feed) replay_.log.mission.samples.clear();
    mission_view_.feed = feed;
    mission_view_.cursor = 0;
    mission_view_.answer_cursor = 0;
    if (!feed) replay_.log.mission.attach_answers.clear();
    mission_view_.now = MissionSample{};
}

bool MeleeGame::script_attach_point(std::uint32_t unit, const std::string& name, double out[3]) {
    if (unit >= world_.units().size()) return false;
    std::vector<AttachAnswer>& answers = replay_.log.mission.attach_answers;
    AttachAnswer a;
    if (mission_view_.answer_cursor < answers.size() && answers[mission_view_.answer_cursor].unit == unit) {
        a = answers[mission_view_.answer_cursor++];
    } else {
        float at[3];
        a.unit = unit;
        const std::string ref = "Ref_" + name;
        a.found = scene_.unit_attach_world(ctx_, camera_, world_.units()[unit], name.c_str(), ref.c_str(), at, true);
        a.x = sim::Fixed::from_double(double(at[0]));
        a.y = sim::Fixed::from_double(double(at[1]));
        a.z = sim::Fixed::from_double(double(at[2]));
        if (replay_.log.has_mission) {
            answers.resize(mission_view_.answer_cursor);
            answers.push_back(a);
            ++mission_view_.answer_cursor;
        }
    }
    if (!a.found) return false;
    out[0] = a.x.to_double();
    out[1] = a.y.to_double();
    out[2] = a.z.to_double();
    return true;
}

void MeleeGame::finish_mission_feed() {
    render::actor_during_replay() = replay_drive_;
    if (!mission_view_.feed) return;
    mission_view_.feed = false;
    const MissionRecord& m = replay_.log.mission;
    if (!m.samples.empty()) mission_view_.now = m.samples.back();
    std::vector<std::uint32_t> sel;
    for (std::uint32_t id : m.selection)
        if (id < world_.units().size() && world_.units()[id].alive) sel.push_back(id);
    set_selection(std::move(sel));
    take_speed(m.speed);
    if (m.unit_count) focus_camera(float(m.view_x.to_double()), float(m.view_y.to_double()));
}

void MeleeGame::name_mission_player(const OrderLog* saved, const std::string& profile) {
    const int human = cfg_.human_player;
    if (human < 0 || human >= 16) return;
    std::vector<std::string> names = saved ? saved->player_names : std::vector<std::string>{};
    if (names.empty()) {
        names.resize(std::size_t(human) + 1);
        names.back() = profile;
    }
    for (std::size_t p = 0; p < names.size(); ++p) set_player_name(int(p), names[p]);
    set_replay_players(std::move(names), -1);
}

void MeleeGame::take_speed(int index) {
    if (index >= int(GameClock::Speed::Slower) && index <= int(GameClock::Speed::Faster)) set_speed(GameClock::Speed(index));
}

void MeleeGame::take_script_speed(int index) {
    take_speed(index);
    replay_.speed_from_script = true;
}

void MeleeGame::settings_speed(GameClock::Speed s, bool only_note) {
    const bool changed = replay_.settings_speed != int(s);
    replay_.settings_speed = int(s);
    if (only_note || speed_locked()) return;
    if (OMC_ENV_ONCE("OMC_SETTINGS_SPEED_OLD") || (changed && !replay_.speed_from_script)) set_speed(GameClock::Speed(std::max(int(s), speed_floor())));
}

void MeleeGame::note_speed(OrderLog& log) const {
    const int speed = int(ctx_.clock.speed());
    if (replay_drive_ || log.has_mission || !replay_.recorder || OMC_ENV_ONCE("OMC_REPLAY_SPEED_OLD")) return;
    if (log.speeds.empty() || log.speeds.back().speed != speed) log.speeds.push_back({world_.tick(), speed});
}

bool MeleeGame::script_speed() const {
    return replay_.log.has_mission ? replay_.log.mission.script_speed : !OMC_ENV_ONCE("OMC_SCRIPT_SPEED_OLD");
}

const MissionSample& MeleeGame::mission_sample(int tick) {
    if (mission_view_.feed) {
        const std::vector<MissionSample>& samples = replay_.log.mission.samples;
        const bool first = mission_view_.cursor == 0;
        const int before = mission_view_.now.speed;
        while (mission_view_.cursor < samples.size() && samples[mission_view_.cursor].tick <= tick) mission_view_.now = samples[mission_view_.cursor++];
        if (script_speed() && mission_view_.cursor > 0 && (first || mission_view_.now.speed != before)) take_speed(mission_view_.now.speed);
        return mission_view_.now;
    }
    const int speed = int(ctx_.clock.speed());
    const bool first = replay_.log.has_mission && replay_.log.mission.samples.empty();
    if (first || mission_view_.now.speed != speed || mission_view_.now.selection != selection_) {
        mission_view_.now = MissionSample{tick, speed, selection_};
        if (replay_.log.has_mission) replay_.log.mission.samples.push_back(mission_view_.now);
    }
    return mission_view_.now;
}

void MeleeGame::note_mission_input(const MissionInput& in) {
    LogRecorder* rec = replay_.log.has_mission ? ctx_.match.recorder() : nullptr;
    if (!rec || rules_depth_ > 0) return;
    ReplayNote n;
    n.kind = NoteKind::MissionInput;
    n.minerals = std::int32_t(in.kind);
    n.target = in.id;
    n.vespene = in.value;
    n.abil = in.text;
    rec->add_note(world_.tick(), cfg_.human_player, std::move(n));
}

bool MeleeGame::run_mission_input(const MissionInput& in) {
    if (in.kind == MissionInputKind::Surrender) {
        surrender(in.value);
        return true;
    }
    LogRecorder::Script script(ctx_.match.recorder(), ReplayPhase::Input);
    ++rules_depth_;
    const bool taken = in.kind == MissionInputKind::CinematicSkip ? mission_view_.cinematic_skip && mission_view_.cinematic_skip() : mission_view_.hooks.input && mission_view_.hooks.input(in);
    --rules_depth_;
    return taken;
}

bool MeleeGame::mission_input(const MissionInput& in) {
    if (replay_drive_) return false;
    if (in.kind != MissionInputKind::Surrender) note_mission_input(in);
    mission_view_.hooks.touch.note(in);
    return run_mission_input(in);
}

}
