#include "upload_slices.hpp"

#include <algorithm>
#include <cstdlib>
#include <iterator>
#include <map>

#include "omc/core/frame_prof.hpp"

namespace omc::render {

bool upload_slices_old() {
    static const bool off = std::getenv("OMC_UPLOAD_SLICES_OLD") != nullptr;
    return off;
}

void UploadSlices::begin() {
    constexpr std::uint64_t kForgotten = 600;
    ++frame_;
    left_ = kFrameBytes;
    any_ = false;
    since_ = std::chrono::steady_clock::now();
    for (auto it = steps_.begin(); it != steps_.end();) it = it->second.alive.expired() || frame_ - it->second.seen > kForgotten ? steps_.erase(it) : std::next(it);
}

bool UploadSlices::spent() const {
    return any_ && (left_ == 0 || std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - since_).count() >= kFrameMs);
}

bool UploadSlices::shown(SceneRenderer& to, const formats::Model& m, std::uint64_t version, const casc::Storage* storage, const std::string& texture_root) {
    constexpr int kMissedMost = 2;
    const auto decoded = [&] { return SceneRenderer::request_model_textures(m, storage, texture_root, 0); };
    if (upload_slices_old() || !m.vertex_count || m.indices.empty()) return decoded();
    const std::uint64_t key = SceneRenderer::model_key(m);
    Step& step = steps_[key];
    step.alive = m.identity.watch();
    step.seen = frame_;
    if (!step.decoded && !decoded()) return false;
    step.decoded = true;
    if (spent()) return false;
    OMC_PROF_SCOPE("upload.slice");
    any_ = true;
    PictureSlice slice{[this] { return spent(); }, step.taken, step.missed < kMissedMost};
    if (!to.upload_pictures(m, left_, slice)) {
        if (slice.missing) {
            ++step.missed;
            step.decoded = false;
        }
        return false;
    }
    if (spent()) return false;
    left_ -= std::min(left_, to.upload_mesh(m, version));
    steps_.erase(key);
    return true;
}

namespace {

struct Awaited {
    const formats::Model* model = nullptr;
    std::weak_ptr<const std::uint64_t> alive;
    bool asked = false, done = false;
};

std::map<std::uint64_t, Awaited>& awaited() {
    static std::map<std::uint64_t, Awaited> models;
    return models;
}

}

bool model_uploaded(const formats::Model& m) {
    if (upload_slices_old() || !m.vertex_count || m.indices.empty()) return true;
    Awaited& a = awaited()[SceneRenderer::model_key(m)];
    a.model = &m;
    a.alive = m.identity.watch();
    a.asked = true;
    return a.done;
}

void UploadSlices::serve_awaited(SceneRenderer& to, const casc::Storage* storage, const std::string& texture_root) {
    std::map<std::uint64_t, Awaited>& all = awaited();
    for (auto it = all.begin(); it != all.end();) it = it->second.asked && !it->second.alive.expired() ? std::next(it) : all.erase(it);
    for (auto& [key, a] : all) {
        a.asked = false;
        if (!a.done) a.done = to.has_mesh(a.model) || shown(to, *a.model, 0, storage, texture_root);
    }
}

}
