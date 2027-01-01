#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>

#include "omc/session/replay.hpp"

namespace omc::app {

class MeleeGame;
class MissionMatch;

struct RerunFacts {
    int tick = 0, total = 0;
    std::size_t units = 0, saved_units = 0;
    bool same_state = true, same_script = true;
    bool other_build = false, ongoing = true;
};
std::string rerun_refusal(const RerunFacts& f);
std::string rerun_note(const RerunFacts& f);
bool saved_by_other_build(const OrderLog& log);

class MissionRerun {
  public:
    enum class State : std::uint8_t { Idle, Running, Done, Failed };

    void start(MeleeGame& game, MissionMatch* mission, const OrderLog& log);
    State step(double budget_ms);
    void before_live(std::function<bool()> step) { before_live_ = std::move(step); }
    void clear() { *this = MissionRerun(); }

    State state() const { return state_; }
    bool running() const { return state_ == State::Running; }
    int tick() const;
    int total() const { return total_; }
    const std::string& message() const { return message_; }
    const std::string& note() const { return note_; }
    bool by_state() const { return by_state_; }

  private:
    static constexpr int kChunkTicks = 16;
    RerunFacts facts() const;
    bool take_state(const OrderLog& log);

    MeleeGame* game_ = nullptr;
    MissionMatch* mission_ = nullptr;
    State state_ = State::Idle;
    int total_ = 0;
    bool has_state_hash_ = false;
    std::uint64_t state_hash_ = 0;
    bool has_script_hash_ = false;
    std::uint64_t script_hash_ = 0;
    std::uint32_t units_ = 0;
    std::string message_, note_;
    bool other_build_ = false, by_state_ = false;
    std::function<bool()> before_live_;
};

}
