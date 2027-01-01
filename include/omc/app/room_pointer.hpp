#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "omc/app/drawn_body.hpp"

namespace omc::app {

struct RoomPointer {
    std::map<std::int32_t, std::uint32_t> label_things;

    void follow(const std::vector<LabelBox>& labels, std::uint32_t over);
    std::uint32_t thing_of(const LabelBox& label) const;
    std::uint32_t choose(const BodyClick& click, std::uint32_t answer, const std::vector<DrawnBody>& bodies,
                         const std::function<bool(std::uint32_t)>& listens) const;
};

std::uint32_t drawn_thing(const BodyClick& click, std::uint32_t answer, const std::vector<DrawnBody>& bodies, const std::function<bool(std::uint32_t)>& listens);

std::uint32_t listener_first(const BodyClick& click, std::uint32_t answer, const std::vector<DrawnBody>& bodies, const std::function<bool(std::uint32_t)>& listens);

void trace_room_click(const BodyClick& click, std::uint32_t answer, const std::vector<DrawnBody>& bodies, const std::function<bool(std::uint32_t)>& listens,
                      const std::function<std::string(std::uint32_t)>& name);

}
