#include "omc/app/menu_backdrop_worker.hpp"

#include <cmath>
#include <exception>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "omc/app/melee_models.hpp"
#include "omc/data/catalog.hpp"
#include "omc/core/frame_prof.hpp"
#include "omc/render/scene_kept.hpp"

namespace omc::app {

MenuBackdropWorker::MenuBackdropWorker(casc::Storage& store, data::Catalog& catalog, GlueBackdrop::Renderer renderer, GlueBackdrop::SceneRenderer scenes)
    : store_(store), catalog_(catalog), renderer_(std::move(renderer)), scenes_(std::move(scenes)), thread_([this] { run(); }) {}

MenuBackdropWorker::~MenuBackdropWorker() {
    {
        const std::lock_guard<std::mutex> hold(lock_);
        quit_ = true;
    }
    wake_.notify_all();
    thread_.join();
}

void MenuBackdropWorker::want(const std::string& path, std::uint32_t w, std::uint32_t h, double t_ms) {
    const double t = std::floor(t_ms / GlueBackdrop::kFrameStepMs) * GlueBackdrop::kFrameStepMs;
    {
        const std::lock_guard<std::mutex> hold(lock_);
        if (path == path_ && w == w_ && h == h_ && t == t_ms_) return;
        path_ = path;
        w_ = w;
        h_ = h;
        t_ms_ = t;
        asked_ = !failed_.count(path);
        rest_ = false;
    }
    wake_.notify_all();
}

void MenuBackdropWorker::rest() {
    {
        const std::lock_guard<std::mutex> hold(lock_);
        path_.clear();
        asked_ = false;
        rest_ = true;
        shown_ = Shown{};
    }
    wake_.notify_all();
}

bool MenuBackdropWorker::failed(const std::string& path) const {
    const std::lock_guard<std::mutex> hold(lock_);
    return failed_.count(path) != 0;
}

MenuBackdropWorker::Shown MenuBackdropWorker::shown() const {
    const std::lock_guard<std::mutex> hold(lock_);
    return shown_;
}

std::uint64_t MenuBackdropWorker::drawn() const {
    const std::lock_guard<std::mutex> hold(lock_);
    return drawn_;
}

void MenuBackdropWorker::settle() {
    std::unique_lock<std::mutex> hold(lock_);
    idle_.wait(hold, [this] { return !asked_ && !busy_; });
}

void MenuBackdropWorker::run() {
    render::frame_prof_muted() = true;
    const data::CatalogShare share;
    struct Set {
        std::unique_ptr<MeleeModels> models;
        std::unique_ptr<GlueBackdrop> glue;
        bool scene = false;
        double used_ms = 0.0;
    };
    constexpr double kHoldMs = 4000.0;
    const render::SceneReleaseHooks& release = render::scene_release_hooks();
    std::map<std::string, Set> sets;
    std::vector<std::string> tags;
    const auto let_go = [&] {
        for (auto& s : sets) s.second.glue.reset();
        if (release.kept) release.kept();
        if (release.portraits) release.portraits();
        sets.clear();
    };
    const auto drop_idle = [&](const std::string& shown_base, double t_ms) {
        for (auto it = sets.begin(); it != sets.end();) {
            if (it->first == shown_base || it->first == GlueBackdrop::kCutscene || t_ms - it->second.used_ms < kHoldMs) {
                ++it;
                continue;
            }
            it->second.glue.reset();
            if (it->second.scene) {
                std::vector<std::string> keep = tags;
                keep.push_back(GlueBackdrop::kCutscene);
                if (release.kept_except) release.kept_except(keep);
            } else {
                if (release.portraits) release.portraits();
            }
            it = sets.erase(it);
        }
    };
    std::unique_lock<std::mutex> hold(lock_);
    for (;;) {
        wake_.wait(hold, [this] { return quit_ || asked_ || rest_; });
        if (quit_) break;
        if (rest_) {
            rest_ = false;
            hold.unlock();
            try {
                let_go();
            } catch (const std::exception&) {
            }
            hold.lock();
            continue;
        }
        Shown next;
        next.path = path_;
        next.w = w_;
        next.h = h_;
        next.t_ms = t_ms_;
        asked_ = false;
        busy_ = true;
        hold.unlock();
        bool ok = false;
        try {
            const std::size_t bar = next.path.find('|');
            const std::string base = next.path.substr(0, bar);
            tags.assign(1, base);
            if (bar != std::string::npos) tags.push_back(next.path.substr(bar + 1) + "!over");
            Set& set = sets[base];
            if (!set.glue) {
                set.models = std::make_unique<MeleeModels>();
                set.models->share_catalog(&catalog_);
                set.glue = std::make_unique<GlueBackdrop>(store_, *set.models, renderer_);
                set.glue->set_scene_renderer(scenes_);
                set.scene = set.glue->uses_scene(base);
            }
            set.used_ms = next.t_ms;
            ok = set.glue->layers(next.path, next.w, next.h, next.t_ms, next.back, next.over);
            drop_idle(base, next.t_ms);
        } catch (const std::exception&) {
        }
        const std::string done = next.path;
        hold.lock();
        if (!ok) failed_.insert(done);
        else if (!rest_) {
            shown_ = std::move(next);
            ++drawn_;
        }
        busy_ = false;
        idle_.notify_all();
    }
    hold.unlock();
    try {
        let_go();
    } catch (const std::exception&) {
    }
}

}
