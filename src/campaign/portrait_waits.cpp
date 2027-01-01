#include "omc/campaign/portrait_waits.hpp"

#include <algorithm>

#include "omc/campaign/mission_script.hpp"
#include "omc/script/state.hpp"

namespace omc::campaign {

void PortraitWaits::save(script::StateWriter& w) const {
    w.flag(watched);
    w.i32(last);
    w.count(open.size());
    for (const PortraitWait& each : open) {
        w.u32(each.thread);
        w.i32(each.portrait);
        w.i32(each.ticket);
    }
}

void PortraitWaits::restore(script::StateReader& r) {
    watched = r.flag();
    last = r.i32();
    open.clear();
    for (std::size_t n = r.count(1), k = 0; k < n && r.ok(); ++k) {
        PortraitWait each;
        each.thread = r.u32();
        each.portrait = r.i32();
        each.ticket = r.i32();
        open.push_back(each);
    }
}

bool MissionScript::wait_for_portrait(script::NativeCall& c) {
    PortraitWaits& waits = marks_.scene.portrait_waits;
    const std::int64_t id = c.i(0);
    const bool panel = id == kPlanetPortrait && !planet_panel_.contact_model.empty();
    if (!waits.watched || (!panel && !portraits_->portrait(std::int32_t(id)))) return false;
    waits.open.push_back({c.th.id, std::int32_t(id), ++waits.last});
    c.block();
    return true;
}

void MissionScript::portrait_loaded(const PortraitReport& in) {
    PortraitWaits& waits = marks_.scene.portrait_waits;
    waits.watched = true;
    step_portrait_waits(in.serial);
}

void MissionScript::step_portrait_waits(std::int32_t loaded) {
    std::vector<PortraitWait>& open = marks_.scene.portrait_waits.open;
    open.erase(std::remove_if(open.begin(), open.end(), [&](const PortraitWait& w) {
        const script::Thread* t = rt_.vm().thread(w.thread);
        const bool held = t && t->state == script::ThreadState::Blocked;
        if (held && w.ticket != loaded && (w.portrait == kPlanetPortrait || portraits_->portrait(w.portrait))) return false;
        if (held) rt_.vm().wake(w.thread);
        return true;
    }), open.end());
}

}
