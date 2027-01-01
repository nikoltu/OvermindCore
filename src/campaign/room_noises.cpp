#include "omc/campaign/room_noises.hpp"

#include <algorithm>

#include "omc/campaign/mission_natives_state.hpp"
#include "omc/campaign/script_sounds.hpp"
#include "omc/data/catalog.hpp"
#include "omc/sim/fixed_math.hpp"

namespace omc::campaign {

namespace {

std::string sound_of(const data::Catalog& cat, const std::string& actor) {
    std::string sound;
    for (const core::XmlNode& n : cat.resolved("CActorSound", actor))
        if (n.name == "Sound") sound = n.attr_or("value", sound);
    return sound;
}

SoundNoise noise_at(const BornThing& born, const BirthStep& step, bool muted) {
    SoundNoise n;
    n.actor = step.actor;
    n.host = born.host;
    n.muted = muted;
    n.placed = born.placed;
    const sim::Fixed turn = sim::Fixed::from_double(born.facing * 180.0 / 3.14159265358979323846 + 90.0);
    const sim::Fixed c = sim::cos_degrees(turn), s = sim::sin_degrees(turn);
    const sim::Fixed dx = sim::Fixed::from_double(step.offset[0]), dy = sim::Fixed::from_double(step.offset[1]);
    n.x = born.x + dx * c - dy * s;
    n.y = born.y + dx * s + dy * c;
    return n;
}

void bear(const BirthRoom& in, ActorRefs& refs, const BornThing& born, const ActorBirths& births, BirthLog& log) {
    const bool noises = in.sounds && !native_switch("OMC_ROOM_NOISE_OLD");
    const bool named = std::any_of(births.steps.begin(), births.steps.end(), [](const BirthStep& s) { return s.kind == BirthStep::Kind::Refer; });
    std::vector<std::string> loaded;
    for (const BirthStep& step : births.steps) {
        switch (step.kind) {
            case BirthStep::Kind::Refer:
                if (!scope_actor(step.text)) refs.names[step.text] = {born.host, step.actor, 0};
                break;
            case BirthStep::Kind::Forget:
                if (!scope_actor(step.text)) refs.names[step.text] = {};
                break;
            case BirthStep::Kind::Tell:
                if (noises && std::find(loaded.begin(), loaded.end(), step.actor) == loaded.end()) in.sounds->tell_noise(born.host, step.actor, step.text);
                break;
            case BirthStep::Kind::Make: {
                if (!noises || step.family != "CActorSound" || !(in.room || named || born.host < 0)) break;
                const SoundNoise n = noise_at(born, step, in.again);
                refs.made = true;
                if (in.again && in.sounds->adopt_noise(n)) {
                    loaded.push_back(step.actor);
                    break;
                }
                const std::string sound = sound_of(*in.catalog, step.actor);
                const bool there = in.sounds->start_noise(sound, n) != 0;
                log.emplace_back(there ? "noise" : "noise_missing", step.actor + " of " + born.type + (there ? "" : ", sound " + sound + " cannot be read"));
                break;
            }
        }
    }
    for (const std::string& row : births.unread) log.emplace_back("noise_missing", born.type + ": " + row + " is not understood");
}

}

void bear_actors(const BirthRoom& in, ActorRefs& refs, const BornThing& born, BirthLog& log) {
    bear(in, refs, born, born.host > 0 ? unit_births(*in.catalog, born.type) : doodad_births(*in.catalog, born.type), log);
}

void bear_one(const BirthRoom& in, ActorRefs& refs, const BornThing& born, BirthLog& log) { bear(in, refs, born, actor_births(*in.catalog, born.type), log); }

}
