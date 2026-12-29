#pragma once

#include <cstdint>
#include <string>

#include "omc/session/replay.hpp"

namespace omc::app {

class MeleeGame;
class MissionMatch;

class MissionRerun {
  public:
    enum class State : std::uint8_t { Idle, Running, Done, Failed };

    void start(MeleeGame& game, MissionMatch* mission, const OrderLog& log);
    State step(double budget_ms);
    void clear() { *this = MissionRerun(); }

    State state() const { return state_; }
    bool running() const { return state_ == State::Running; }
    int tick() const;
    int total() const { return total_; }
    const std::string& message() const { return message_; }

  private:
    static constexpr int kChunkTicks = 16;
    std::string verdict() const;

    MeleeGame* game_ = nullptr;
    MissionMatch* mission_ = nullptr;
    State state_ = State::Idle;
    int total_ = 0;
    bool has_state_hash_ = false;
    std::uint64_t state_hash_ = 0;
    bool has_script_hash_ = false;
    std::uint64_t script_hash_ = 0;
    std::uint32_t units_ = 0;
    std::string message_;
};

}
