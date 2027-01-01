#include "omc/app/room_pointer.hpp"

#include <cstdio>

#include "omc/core/env_once.hpp"
#include "omc/sim/types.hpp"

namespace omc::app {

void RoomPointer::follow(const std::vector<LabelBox>& labels, std::uint32_t over) {
    std::map<std::int32_t, std::uint32_t> now;
    for (const LabelBox& l : labels) {
        const auto had = label_things.find(l.id);
        now[l.id] = had != label_things.end() ? had->second : over;
    }
    label_things.swap(now);
}

std::uint32_t RoomPointer::thing_of(const LabelBox& label) const {
    const auto it = label_things.find(label.id);
    return it == label_things.end() ? sim::kNoTarget : it->second;
}

std::uint32_t drawn_thing(const BodyClick& click, std::uint32_t answer, const std::vector<DrawnBody>& bodies, const std::function<bool(std::uint32_t)>& listens) {
    if (click.over != sim::kNoTarget && (OMC_ENV_ONCE("OMC_ROOM_DEAF_VOLUME_OLD") || listens(click.over) || (answer != sim::kNoTarget && listens(answer)))) return answer;
    float limit = 1.0f;
    std::uint32_t front = sim::kNoTarget;
    for (const DrawnBody& b : bodies) {
        const float t = drawn_hit(b, click.o, click.d, true, limit);
        if (t < 0.0f) continue;
        limit = t;
        front = b.unit;
    }
    return front != sim::kNoTarget && listens(front) ? front : answer;
}

std::uint32_t listener_first(const BodyClick& click, std::uint32_t answer, const std::vector<DrawnBody>& bodies, const std::function<bool(std::uint32_t)>& listens) {
    if (answer != sim::kNoTarget && listens(answer)) return answer;
    float limit = 1.0f;
    std::uint32_t front = sim::kNoTarget;
    for (const DrawnBody& b : bodies) {
        if (!listens(b.unit)) continue;
        const float t = drawn_hit(b, click.o, click.d, true, limit);
        if (t < 0.0f) continue;
        limit = t;
        front = b.unit;
    }
    if (front == sim::kNoTarget && click.over != sim::kNoTarget && listens(click.over)) front = click.over;
    return front != sim::kNoTarget ? front : answer;
}

std::uint32_t RoomPointer::choose(const BodyClick& click, std::uint32_t answer, const std::vector<DrawnBody>& bodies,
                                  const std::function<bool(std::uint32_t)>& listens) const {
    if (!click.label) {
        const std::uint32_t drawn = drawn_thing(click, answer, bodies, listens);
        return OMC_ENV_ONCE("OMC_ROOM_LISTENER_FIRST") ? listener_first(click, drawn, bodies, listens) : drawn;
    }
    if (answer != sim::kNoTarget && listens(answer)) return answer;
    const std::uint32_t thing = thing_of(*click.label);
    return thing != sim::kNoTarget && listens(thing) ? thing : answer;
}

void trace_room_click(const BodyClick& click, std::uint32_t answer, const std::vector<DrawnBody>& bodies, const std::function<bool(std::uint32_t)>& listens,
                      const std::function<std::string(std::uint32_t)>& name) {
    if (!OMC_ENV_ONCE("OMC_ROOM_CLICK_TRACE")) return;
    const auto who = [&](std::uint32_t id) { return id == sim::kNoTarget ? std::string("nothing") : std::to_string(id) + " " + name(id); };
    std::fprintf(stderr, "[room click] answer %s, volume %s at %.4f, label %s\n", who(answer).c_str(), who(click.over).c_str(), double(click.volume_t),
                 click.label ? who(click.label->unit).c_str() : "none");
    for (const DrawnBody& b : bodies) {
        const float any = drawn_hit(b, click.o, click.d, false), solid = drawn_hit(b, click.o, click.d, true);
        if (any >= 0.0f) std::fprintf(stderr, "[room click]   body %s at %.4f solid %.4f%s\n", who(b.unit).c_str(), double(any), double(solid), listens(b.unit) ? " listens" : "");
    }
}

}
