#include "omc/app/melee_game.hpp"

#include <utility>

namespace omc::app {

void MeleeGame::start_mission_record(MissionRecord record, bool feed) {
    replay_log_.has_mission = true;
    replay_log_.mission = std::move(record);
    if (!feed) replay_log_.mission.samples.clear();
    mission_feed_ = feed;
    mission_cursor_ = 0;
    mission_now_ = MissionSample{};
}

void MeleeGame::finish_mission_feed() {
    if (!mission_feed_) return;
    mission_feed_ = false;
    const MissionRecord& m = replay_log_.mission;
    if (!m.samples.empty()) mission_now_ = m.samples.back();
    std::vector<std::uint32_t> sel;
    for (std::uint32_t id : m.selection)
        if (id < world_.units().size() && world_.units()[id].alive) sel.push_back(id);
    set_selection(std::move(sel));
    if (m.speed >= int(GameClock::Speed::Slower) && m.speed <= int(GameClock::Speed::Faster)) set_speed(GameClock::Speed(m.speed));
    focus_camera(float(m.view_x.to_double()), float(m.view_y.to_double()));
}

const MissionSample& MeleeGame::mission_sample(int tick) {
    if (mission_feed_) {
        const std::vector<MissionSample>& samples = replay_log_.mission.samples;
        while (mission_cursor_ < samples.size() && samples[mission_cursor_].tick <= tick) mission_now_ = samples[mission_cursor_++];
        return mission_now_;
    }
    const int speed = int(clock_.speed());
    const bool first = replay_log_.has_mission && replay_log_.mission.samples.empty();
    if (first || mission_now_.speed != speed || mission_now_.selection != selection_) {
        mission_now_ = MissionSample{tick, speed, selection_};
        if (replay_log_.has_mission) replay_log_.mission.samples.push_back(mission_now_);
    }
    return mission_now_;
}

void MeleeGame::note_mission_input(const MissionInput& in) {
    LogRecorder* rec = replay_log_.has_mission ? match_.recorder() : nullptr;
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
    LogRecorder::Script script(match_.recorder(), ReplayPhase::Input);
    ++rules_depth_;
    const bool taken = in.kind == MissionInputKind::CinematicSkip ? cinematic_skip_ && cinematic_skip_() : mission_input_ && mission_input_(in);
    --rules_depth_;
    return taken;
}

bool MeleeGame::mission_input(const MissionInput& in) {
    if (replay_drive_) return false;
    if (in.kind != MissionInputKind::Surrender) note_mission_input(in);
    return run_mission_input(in);
}

}
