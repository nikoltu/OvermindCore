#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <set>
#include <utility>

#include "melee_models_internal.hpp"
#include "model_parts.hpp"
#include "omc/campaign/texture_defs.hpp"
#include "omc/casc/storage.hpp"
#include "omc/core/frame_prof.hpp"
#include "omc/data/catalog.hpp"

namespace omc::app {

struct ModelWaits {
    ModelWork work;
    std::map<std::string, ModelAttempt> attempts;
    std::uint64_t clock = 0;
    std::set<std::string> no_unit, late;
    struct Apart {
        std::shared_ptr<ModelWork::Job> job;
        std::shared_ptr<std::unique_ptr<data::Catalog>> made;
    };
    std::shared_ptr<ModelWork::Job> ids_job;
    Apart catalogs[2];
    std::shared_ptr<std::optional<std::unordered_set<std::string>>> ids;
};

MeleeModels::MeleeModels() = default;
MeleeModels::~MeleeModels() { waits_.reset(); }

bool MeleeModels::attempt(const std::string& key, const std::function<void(ModelAttempt&)>& run) {
    constexpr std::size_t kHeld = 16;
    if (!waits_) waits_ = std::make_unique<ModelWaits>();
    ModelAttempt& a = waits_->attempts.try_emplace(key, waits_->work).first->second;
    a.waiting = a.twice = a.every_file = false;
    a.used = ++waits_->clock;
    try {
        OMC_PROF_SCOPE("models.finish");
        const ModelAttempt::Scope scope(&a);
        run(a);
    } catch (const ModelPending&) {
        const auto oldest = std::min_element(waits_->attempts.begin(), waits_->attempts.end(), [](const auto& x, const auto& y) { return x.second.used < y.second.used; });
        if (waits_->attempts.size() > kHeld && waits_->clock - oldest->second.used > 4 * waits_->attempts.size()) waits_->attempts.erase(oldest);
        return false;
    }
    waits_->attempts.erase(key);
    return true;
}

bool MeleeModels::story_ids_apart(casc::Storage& store, const std::vector<std::string>& roots) {
    ModelAttempt* a = ModelAttempt::now();
    if (!a) return false;
    if (!waits_->ids_job) {
        waits_->ids = std::make_shared<std::optional<std::unordered_set<std::string>>>();
        waits_->ids_job = waits_->work.start([&store, roots, to = waits_->ids] { *to = data::Catalog::ids_in_roots(store, roots); });
    }
    a->wait_for(waits_->ids_job);
    a->hold();
    story_ids_ = std::move(*waits_->ids);
    story_ids_ready_ = true;
    waits_->ids_job.reset();
    return true;
}

bool MeleeModels::story_catalog_apart(casc::Storage& store, const std::vector<std::string>& roots, bool glue) {
    static const bool glue_old = std::getenv("OMC_GLUE_MODELS_OLD") != nullptr;
    ModelAttempt* a = ModelAttempt::now();
    if (!a || (glue && glue_old)) return false;
    ModelWaits::Apart& apart = waits_->catalogs[glue];
    if (!apart.job) {
        apart.made = std::make_shared<std::unique_ptr<data::Catalog>>(std::make_unique<data::Catalog>());
        apart.job = waits_->work.start([&store, roots, to = apart.made] { (*to)->load_campaign(store, roots); });
    }
    a->wait_for(apart.job);
    a->hold();
    (glue ? glue_story_catalog_ : story_catalog_) = std::move(*apart.made);
    (glue ? glue_story_ready_ : story_ready_) = true;
    apart = {};
    return true;
}

void MeleeModels::let_go_waits() {
    if (!waits_) return;
    waits_->work.settle();
    waits_->attempts.clear();
    waits_->no_unit.clear();
    waits_->late.clear();
    waits_->ids_job.reset();
    for (ModelWaits::Apart& apart : waits_->catalogs) apart = {};
}

std::shared_ptr<void> MeleeModels::aside(std::function<void()> run) {
    if (!waits_) waits_ = std::make_unique<ModelWaits>();
    return waits_->work.start(std::move(run));
}

bool MeleeModels::aside_done(const std::shared_ptr<void>& job) { return waits_->work.done(std::static_pointer_cast<ModelWork::Job>(job)); }

bool MeleeModels::missing_unit(const std::string& token) const { return waits_ && waits_->no_unit.count(token); }

static bool at_once() { return room_models_old() || std::getenv("OMC_MODEL_DECODE_SYNC") != nullptr; }

bool MeleeModels::camera_ready(casc::Storage& store, const std::string& model_id, const std::string& light_id, const std::string& camera, bool late) {
    const std::string key = "camera|" + model_id + "|" + light_id + "|" + camera;
    return model_id.empty() || at_once() || attempt(key, [&](ModelAttempt&) { camera_model(store, model_id, light_id, camera); }) || let_go(key, late);
}

bool MeleeModels::let_go(const std::string& key, bool late) {
    if (late && waits_->late.insert(key).second) std::fprintf(stderr, "models: waited too long, going on without %s\n", key.c_str());
    return given_up(key);
}

bool MeleeModels::given_up(const std::string& key) const { return waits_ && !ModelAttempt::now() && waits_->late.count(key); }

bool MeleeModels::unit_late(casc::Storage& store, const std::string& token) { return given_up("unit|" + token) && !unit_ready(store, token, 0); }

static bool late_models_old() {
    static const bool old = std::getenv("OMC_LATE_MODELS_OLD") != nullptr;
    return old || at_once();
}

bool MeleeModels::build_ready(casc::Storage& store, const std::string& token) {
    const std::string key = "build|" + token;
    if (token.empty() || late_models_old() || models_.count(token + "\x1f" "BuildModel") || missing_unit(key)) return true;
    const bool done = attempt(key, [&](ModelAttempt& a) {
        a.every_file = true;
        ensure_build(store, token);
    });
    if (done && !models_.count(token + "\x1f" "BuildModel")) waits_->no_unit.insert(key);
    return done;
}

bool MeleeModels::variation_ready(casc::Storage& store, const std::string& token, unsigned pick) {
    const std::string key = "variation|" + token + "|" + std::to_string(pick);
    if (token.empty() || late_models_old() || missing_unit(key)) return true;
    const bool done = attempt(key, [&](ModelAttempt& a) {
        a.every_file = a.twice = true;
        ensure_variation(store, token, pick);
    });
    if (done) waits_->no_unit.insert(key);
    return done;
}

bool MeleeModels::scene_ready(casc::Storage& store, const std::string& path, const std::vector<std::string>& anim_files, bool late) {
    if (at_once()) return true;
    std::string key = "scene|" + path;
    for (const std::string& f : anim_files) key += "|" + f;
    return attempt(key, [&](ModelAttempt&) { scene_model(store, path, anim_files); }) || let_go(key, late);
}

bool MeleeModels::speaker_ready(casc::Storage& store, const std::string& unit_id, const std::string& model_id, const std::string& camera) {
    return at_once() || attempt("speaker|" + unit_id + "|" + model_id + "|" + camera, [&](ModelAttempt&) { speaker_portrait(store, unit_id, model_id, camera); });
}

bool MeleeModels::unit_ready(casc::Storage& store, const std::string& token, std::size_t limit_bytes) {
    if (token.empty() || at_once() || models_.count(token) || missing_unit(token)) return true;
    if (limit_bytes && memory_bytes(nullptr) >= limit_bytes) return true;
    const bool done = attempt("unit|" + token, [&](ModelAttempt& a) {
        bool story = false, from_story = false;
        std::string model_id;
        const std::vector<std::string> names = unit_candidates(store, token, story, model_id);
        a.need(store, names, ModelAttempt::Until::Solid);
        a.need_anims(store, unit_catalog(store, token, from_story), model_id, story);
        a.hold();
        a.twice = !texture_prop_.empty();
        for (const std::string& name : names) {
            Decoded d;
            if (!try_decode(store, name, d.model)) continue;
            d.name = name;
            decoded_[token] = std::move(d);
            break;
        }
        resolve_one(store, token);
        decoded_.erase(token);
    });
    if (done && !models_.count(token)) waits_->no_unit.insert(token);
    return done;
}

bool MeleeModels::effect_ready(casc::Storage& store, ModelUse use, const std::string& id, unsigned pick, std::vector<const formats::Model*>& made) {
    if (id.empty() || at_once()) return true;
    return attempt("effect|" + std::to_string(int(use)) + "|" + id + "|" + std::to_string(pick), [&](ModelAttempt& a) {
        a.every_file = a.twice = true;
        made.clear();
        switch (use) {
            case ModelUse::Weapon: made = {launch_model(store, id), missile_model(store, id), impact_model(store, id), beam_model(store, id).model}; break;
            case ModelUse::Effect: made = {effect_cmodel(store, id)}; break;
            case ModelUse::Beam: made = {actor_beam_model(store, id).model}; break;
            case ModelUse::Death: made = {death_model(store, id, pick)}; break;
            default: break;
        }
    });
}

}
