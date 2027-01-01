#include "omc/app/flyer_helper.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "omc/app/melee_models.hpp"
#include "omc/app/order_cues.hpp"
#include "omc/campaign/mission_natives_state.hpp"
#include "omc/data/actor_model.hpp"
#include "omc/data/catalog.hpp"
#include "omc/render/actor.hpp"

namespace omc::app {

static constexpr const char* kSplatActor = "FlyerHelperSplat";
static constexpr const char* kBeamActor = "FlyerHelperBeam";
static constexpr double kBlinkMs = 150.0, kClearMs = 100.0;
static constexpr std::array<float, 3> kBlinkFrom{1.0f, 64.0f / 255.0f, 0.0f}, kBlinkTo{1.0f, 0.0f, 0.0f};

bool FlyerHelper::old() {
    static const bool off = campaign::native_switch("OMC_FLYER_HELPER_OLD");
    return off;
}

const std::vector<const char*>& FlyerHelper::names() {
    static const std::vector<const char*> k = {"None", "Selected", "Always"};
    return k;
}

bool FlyerHelper::wanted(Show show, bool under_cursor, bool selected) {
    return show == Show::Always || (show == Show::Selected && int(under_cursor) + int(selected) > 0);
}

FlyerHelper::Show FlyerHelper::now(std::int32_t script, bool scene) const {
    if (old() || scene) return Show::None;
    return script >= std::int32_t(Show::None) && script <= std::int32_t(Show::Always) ? Show(script) : option;
}

void FlyerHelper::read(MeleeModels& models, casc::Storage& store, const data::Catalog& cat) {
    if (look.read) return;
    look.read = true;
    std::string model_id;
    float actor_scale = 1.0f;
    for (const char* family : {"CActorSelection", "CActorSplat", "CActorModel", "CActorSimple"}) {
        if (!cat.find(family, kSplatActor)) continue;
        model_id = cat.expand_entry_tokens(family, kSplatActor, cat.scalar(family, kSplatActor, "Model").value_or(kSplatActor));
        actor_scale = float(cat.scalar_num(family, kSplatActor, "Scale").value_or(1.0));
        break;
    }
    if (!model_id.empty()) {
        look.splat_scale = actor_scale * data::resolve_model_scale(cat, model_id)[0];
        const formats::Model* flat = models.actor_splat(store, model_id);
        if (flat && !flat->projectors.empty()) {
            const formats::M3Projector& p = flat->projectors.front();
            const float extent = std::max(std::fabs(p.x_right - p.x_left), std::fabs(p.y_back - p.y_front));
            if (extent > 1e-3f) {
                look.quad = cursor_quad(*flat, extent);
                look.splat = &look.quad;
            }
        } else if (const formats::Model* mesh = models.cmodel(store, model_id)) {
            look.splat = mesh;
            look.splat_seq = render::select_sequence(*mesh, {"Stand"}, 0);
        }
        if (look.splat)
            for (int k = 0; k < 2; ++k) look.splat_reach = std::max({look.splat_reach, std::fabs(look.splat->bounds_min[k]), std::fabs(look.splat->bounds_max[k])});
        look.splat_reach *= look.splat_scale;
    }
    const MeleeModels::BeamModel beam = models.actor_beam_model(store, kBeamActor);
    if (!beam.model) return;
    look.beam = beam.model;
    look.beam_scale = beam.scale;
    look.beam_seq = render::select_sequence(*beam.model, {"Stand"}, 0);
    for (std::size_t i = 0; i < beam.model->bones.size() && look.beam_bone < 0; ++i)
        if (beam.model->bones[i].name == "Attacher") look.beam_bone = int(i);
}

FlyerHelper::Mark& FlyerHelper::mark(std::uint32_t unit) {
    if (unit >= marks.size()) marks.resize(std::size_t(unit) + 1);
    return marks[unit];
}

std::array<float, 3> FlyerHelper::tint(Mark& m, bool aimed, double clock_ms, const std::array<float, 3>& own) const {
    const auto between = [](const std::array<float, 3>& a, const std::array<float, 3>& b, float part) {
        std::array<float, 3> c{};
        for (std::size_t k = 0; k < 3; ++k) c[k] = a[k] + (b[k] - a[k]) * part;
        return c;
    };
    if (aimed) {
        if (!m.aimed) m.aimed_ms = clock_ms;
        const double phase = std::fmod(clock_ms - m.aimed_ms, 2.0 * kBlinkMs) / kBlinkMs;
        m.last = between(kBlinkFrom, kBlinkTo, float(phase > 1.0 ? 2.0 - phase : phase));
        m.aimed = true;
        return m.last;
    }
    if (m.aimed) m.left_ms = clock_ms;
    m.aimed = false;
    const double gone = clock_ms - m.left_ms;
    return gone >= 0.0 && gone < kClearMs ? between(m.last, own, float(gone / kClearMs)) : own;
}

}
