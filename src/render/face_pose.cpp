#include "omc/render/face_pose.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <utility>

#include "omc/audio/vorbis.hpp"
#include "omc/formats/face_file.hpp"
#include "omc/render/clip_tracks.hpp"
#include "omc/render/mat4_fast.hpp"

namespace omc::render {

namespace {

constexpr float kOwnBlendIn = 0.16f, kOwnBlendOut = 0.22f;
constexpr float kOwnQuietest = 0.003f, kOwnQuietPart = 0.1f;

bool undo(const Mat4& a, Mat4& out) {
    const auto& m = a.m;
    const float c0 = m[5] * m[10] - m[6] * m[9], c1 = m[6] * m[8] - m[4] * m[10], c2 = m[4] * m[9] - m[5] * m[8];
    const float det = m[0] * c0 + m[1] * c1 + m[2] * c2;
    if (!(std::fabs(det) > 1e-18f)) return false;
    const float k = 1.0f / det;
    out = Mat4::identity();
    out.m[0] = c0 * k;
    out.m[1] = (m[2] * m[9] - m[1] * m[10]) * k;
    out.m[2] = (m[1] * m[6] - m[2] * m[5]) * k;
    out.m[4] = c1 * k;
    out.m[5] = (m[0] * m[10] - m[2] * m[8]) * k;
    out.m[6] = (m[2] * m[4] - m[0] * m[6]) * k;
    out.m[8] = c2 * k;
    out.m[9] = (m[1] * m[8] - m[0] * m[9]) * k;
    out.m[10] = (m[0] * m[5] - m[1] * m[4]) * k;
    for (int r = 0; r < 3; ++r) out.m[std::size_t(12 + r)] = -(out.m[std::size_t(r)] * m[12] + out.m[std::size_t(4 + r)] * m[13] + out.m[std::size_t(8 + r)] * m[14]);
    return true;
}

formats::FacePlace place_of(const Mat4& a) {
    formats::FacePlace p;
    float r[3][3];
    for (std::size_t c = 0; c < 3; ++c) {
        const float* v = &a.m[c * 4];
        p.move[c] = a.m[12 + c];
        p.size[c] = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    }
    const auto& m = a.m;
    if (m[0] * (m[5] * m[10] - m[6] * m[9]) + m[1] * (m[6] * m[8] - m[4] * m[10]) + m[2] * (m[4] * m[9] - m[5] * m[8]) < 0.0f) p.size[0] = -p.size[0];
    for (std::size_t c = 0; c < 3; ++c)
        for (std::size_t k = 0; k < 3; ++k) r[k][c] = a.m[c * 4 + k] / p.size[c];
    const float trace = r[0][0] + r[1][1] + r[2][2];
    if (trace > 0.0f) {
        const float s = 2.0f * std::sqrt(trace + 1.0f);
        p.turn[3] = 0.25f * s;
        p.turn[0] = (r[2][1] - r[1][2]) / s;
        p.turn[1] = (r[0][2] - r[2][0]) / s;
        p.turn[2] = (r[1][0] - r[0][1]) / s;
        return p;
    }
    const std::size_t i = r[0][0] >= r[1][1] && r[0][0] >= r[2][2] ? 0 : r[1][1] >= r[2][2] ? 1 : 2, j = (i + 1) % 3, k = (i + 2) % 3;
    const float s = 2.0f * std::sqrt(std::max(1e-12f, 1.0f + r[i][i] - r[j][j] - r[k][k]));
    p.turn[i] = 0.25f * s;
    p.turn[j] = (r[j][i] + r[i][j]) / s;
    p.turn[k] = (r[k][i] + r[i][k]) / s;
    p.turn[3] = (r[k][j] - r[j][k]) / s;
    return p;
}

}

void FaceLine::values(double seconds, std::vector<float>& channels) const {
    channels.assign(node_channel.size(), 0.0f);
    if (!clip) {
        const float loud = loudness.at(seconds);
        if (loud <= 0.0f || open < 0) return;
        channels = beside_open;
        channels[std::size_t(open)] = loud;
        return;
    }
    for (std::size_t n = 0; n < node_channel.size(); ++n)
        if (node_channel[n] >= 0) channels[n] = formats::face_value(clip->channels[std::size_t(node_channel[n])], float(seconds));
}

float FaceLine::weight(double seconds) const {
    if (clip) return formats::face_weight(*clip, float(seconds));
    return std::clamp(std::min(float(seconds) / kOwnBlendIn, (loudness.seconds() - float(seconds)) / kOwnBlendOut), 0.0f, 1.0f);
}

float VoiceLoudness::at(double seconds) const {
    const double t = seconds / double(kStep) - 0.5;
    if (levels.empty() || !(t > -1.0) || t >= double(levels.size())) return 0.0f;
    const double low = std::floor(t);
    const std::ptrdiff_t i = std::ptrdiff_t(low), n = std::ptrdiff_t(levels.size());
    const float a = i >= 0 ? levels[std::size_t(i)] : 0.0f, b = i + 1 < n ? levels[std::size_t(i + 1)] : 0.0f;
    return a + float(t - low) * (b - a);
}

VoiceLoudness voice_loudness(const std::int16_t* samples, std::size_t frames, int channels, std::uint32_t rate) {
    VoiceLoudness out;
    const std::size_t window = std::size_t(float(rate) * VoiceLoudness::kStep), wide = std::size_t(channels > 0 ? channels : 0);
    if (!samples || !window || !wide) return out;
    float peak = 0.0f;
    for (std::size_t from = 0; from < frames; from += window) {
        const std::size_t to = std::min(frames, from + window);
        double sum = 0.0;
        for (std::size_t i = from * wide; i < to * wide; ++i) sum += double(samples[i]) * double(samples[i]);
        out.levels.push_back(float(std::sqrt(sum / double((to - from) * wide)) / 32768.0));
        peak = std::max(peak, out.levels.back());
    }
    const float quiet = std::max(kOwnQuietest, peak * kOwnQuietPart);
    for (float& v : out.levels) v = peak > quiet ? std::clamp((v - quiet) / (peak - quiet), 0.0f, 1.0f) : 0.0f;
    std::vector<float> smooth(out.levels.size());
    for (std::size_t i = 0; i < smooth.size(); ++i) {
        const float before = i ? out.levels[i - 1] : 0.0f, after = i + 1 < smooth.size() ? out.levels[i + 1] : 0.0f;
        smooth[i] = 0.25f * before + 0.5f * out.levels[i] + 0.25f * after;
    }
    out.levels = std::move(smooth);
    return out;
}

bool face_old() {
    static const bool old = std::getenv("OMC_FACE_OLD") != nullptr;
    return old;
}

bool face_loudness_on() {
    static const bool on = [] {
        const char* e = std::getenv("OMC_FACE_LOUDNESS");
        return !e || std::string(e) != "0";
    }();
    return on;
}

std::shared_ptr<const FaceLine> face_line(std::shared_ptr<const formats::FaceActor> actor, VoiceLoudness loudness) {
    const int open = actor && !loudness.levels.empty() && face_loudness_on() ? formats::face_node(*actor, "open") : -1;
    if (open < 0) return nullptr;
    auto out = std::make_shared<FaceLine>();
    out->open = open;
    out->loudness = std::move(loudness);
    out->node_channel.assign(actor->nodes.size(), -1);
    out->beside_open.assign(actor->nodes.size(), 0.0f);
    for (const formats::FaceNode& node : actor->nodes) {
        const auto takes = [open](const formats::FaceNode::Input& in) { return in.node == open; };
        if (!node.product || std::none_of(node.inputs.begin(), node.inputs.end(), takes)) continue;
        for (const formats::FaceNode::Input& in : node.inputs)
            if (in.node != open && in.factor != 0.0f) out->beside_open[std::size_t(in.node)] = (1.0f - in.offset) / in.factor;
    }
    out->actor = std::move(actor);
    return out;
}

std::shared_ptr<const FaceLine> face_line(std::shared_ptr<const formats::FaceActor> actor, std::string_view line) {
    if (!actor) return nullptr;
    auto out = std::make_shared<FaceLine>();
    out->clip = formats::face_clip(*actor, line);
    if (!out->clip) return nullptr;
    for (const formats::FaceNode& node : actor->nodes) out->node_channel.push_back(formats::face_channel(*out->clip, node.name));
    out->actor = std::move(actor);
    return out;
}

void FaceTalk::leave() {
    heard_ = false;
    left_ = over_.channels;
    left_ms_ = step_ms_;
    left_weight_ = over_.weight;
}

void FaceTalk::start(std::shared_ptr<const FaceLine> line, int voice) {
    if (heard_) leave();
    if (line && over_.actor != line->actor) {
        over_ = {};
        over_.actor = line->actor;
        left_.clear();
        left_weight_ = 0.0f;
    }
    line_ = std::move(line);
    voice_ = voice;
}

void FaceTalk::step(const VoicePlace& place, double now_ms) {
    const double played = line_ && voice_ >= 0 ? place.played_seconds(voice_) : -1.0;
    const bool heard = played >= 0.0;
    if (heard_ && !heard) leave();
    const double gone = std::max(0.0, now_ms - left_ms_);
    const float rest = float(std::max(0.0, 1.0 - gone / kCloseMs));
    const float stay = left_weight_ * float(std::clamp(1.0 - (gone - kCloseMs) / kLeaveMs, 0.0, 1.0));
    if (heard) line_->values(played, over_.channels);
    else over_.channels.assign(left_.size(), 0.0f);
    if (rest > 0.0f)
        for (std::size_t l = 0; l < over_.channels.size() && l < left_.size(); ++l) over_.channels[l] += rest * left_[l];
    over_.weight = heard ? std::max(stay, line_->weight(played)) : stay;
    heard_ = heard;
    step_ms_ = now_ms;
}

std::vector<int> face_bones(const formats::Model& model, const formats::FaceActor& actor) {
    std::vector<int> out(model.bones.size(), -1);
    for (std::size_t f = 0; f < actor.bones.size(); ++f)
        for (std::size_t b = 0; b < out.size(); ++b)
            if (out[b] < 0 && formats::face_name_same(model.bones[b].name, actor.bones[f].name)) {
                out[b] = int(f);
                break;
            }
    return out;
}

FaceWorn face_worn(const formats::Model& model, std::uint32_t unit) {
    struct Known {
        std::uint64_t model = 0;
        std::shared_ptr<const formats::FaceActor> actor;
        std::shared_ptr<const std::vector<int>> bones;
    };
    static thread_local std::vector<Known> known;
    const std::vector<SceneFace>& faces = scene_faces();
    if (faces.empty()) return {};
    const auto face = std::find_if(faces.begin(), faces.end(), [&](const SceneFace& f) {
        if (!f.over.any()) return false;
        if (f.model) return f.model == &model;
        if (unit != 0) return f.unit == unit;
        return model.file_key != 0 && std::find(f.looks.begin(), f.looks.end(), model.file_key) != f.looks.end();
    });
    if (face == faces.end()) return {};
    const std::uint64_t id = model.identity.value();
    auto at = std::find_if(known.begin(), known.end(), [&](const Known& k) { return k.model == id && k.actor == face->over.actor; });
    if (at == known.end()) {
        if (known.size() >= 16) known.erase(known.begin());
        at = known.insert(known.end(), {id, face->over.actor, std::make_shared<const std::vector<int>>(face_bones(model, *face->over.actor))});
    }
    return {&face->over, at->bones};
}

formats::FacePlace face_on_body(const formats::FacePlace& body, const formats::FaceBone& bone, const std::vector<float>& values, float weight) {
    static const bool from_rest = std::getenv("OMC_FACE_FROM_REST") != nullptr;
    if (!from_rest) return formats::face_changed(body, formats::face_change(bone, values, weight));
    formats::FacePlace out = formats::face_changed(bone.rest, formats::face_change(bone, values, 1.0f));
    float side = 0.0f, length = 0.0f;
    for (int k = 0; k < 4; ++k) side += out.turn[k] * body.turn[k];
    for (int k = 0; k < 3; ++k) out.move[k] = body.move[k] + weight * (out.move[k] - body.move[k]);
    for (int k = 0; k < 3; ++k) out.size[k] = body.size[k] + weight * (out.size[k] - body.size[k]);
    for (int k = 0; k < 4; ++k) {
        out.turn[k] = body.turn[k] + weight * ((side < 0.0f ? -out.turn[k] : out.turn[k]) - body.turn[k]);
        length += out.turn[k] * out.turn[k];
    }
    length = std::sqrt(length);
    for (int k = 0; k < 4; ++k) out.turn[k] = length > 1e-6f ? out.turn[k] / length : body.turn[k];
    return out;
}

void face_apply(const formats::Model& model, const std::vector<int>& bones, const FaceOver& over, std::vector<Mat4>& world) {
    const std::size_t n = world.size();
    const std::shared_ptr<const BoneOrder> order = bone_order(model);
    if (!over.any() || bones.size() != n || model.bones.size() != n || order->order.size() < n) return;
    static thread_local std::vector<float> values;
    static thread_local std::vector<Mat4> moved;
    static thread_local std::vector<int> by;
    formats::face_graph(*over.actor, over.channels, values);
    by.assign(n, -1);
    moved.clear();
    for (const int i : order->order) {
        const std::size_t b = std::size_t(i);
        const int p = order->parent[b];
        const bool root = p < 0 || std::size_t(p) >= n;
        const int with = root ? -1 : by[std::size_t(p)];
        Mat4 back, parent = Mat4::identity(), parent_back = Mat4::identity();
        if (bones[b] >= 0 && undo(world[b], back)) {
            if (!root) parent = world[std::size_t(p)];
            if (undo(parent, parent_back)) {
                const Mat4 now = with < 0 ? world[b] : mul4(moved[std::size_t(with)], world[b]);
                const formats::FacePlace at = face_on_body(place_of(mul4(parent_back, now)), over.actor->bones[std::size_t(bones[b])], values, over.weight);
                world[b] = mul4(parent, place4(at.move, at.turn, at.size));
                by[b] = int(moved.size());
                moved.push_back(mul4(world[b], back));
                continue;
            }
        }
        by[b] = with;
        if (with >= 0) world[b] = mul4(moved[std::size_t(with)], world[b]);
    }
}

FaceStage::~FaceStage() {
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        over_ = true;
    }
    wake_.notify_all();
    if (worker_.joinable()) worker_.join();
}

void FaceStage::warm() {
    if (!face_old()) put({}, true);
}

void FaceStage::ask(const FaceName& who, const FaceVoice& voice, bool now) {
    if (!face_old() && !who.none() && !voice.line.empty()) put({{who, voice.line}, voice}, now);
}

void FaceStage::put(Job job, bool now) {
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (lines_.count(job.key)) return;
        const auto at = std::find_if(jobs_.begin(), jobs_.end(), [&](const Job& j) { return j.key == job.key; });
        if (at != jobs_.end() && !now) return;
        if (at != jobs_.end()) jobs_.erase(at);
        if (now) jobs_.push_front(std::move(job));
        else jobs_.push_back(std::move(job));
        if (!worker_.joinable()) worker_ = std::thread([this] { work(); });
    }
    wake_.notify_all();
}

FaceStage::Line FaceStage::make(const Job& job, Known& known) const {
    const auto [who, fresh] = known.found.try_emplace(job.key.first);
    if (fresh) who->second = find_(job.key.first);
    if (who->second.file.empty()) return {};
    const auto [line, first] = known.lines.try_emplace({who->second.file, job.key.second});
    if (first) line->second = read(who->second.file, job.voice, known);
    return {line->second, who->second.looks};
}

std::shared_ptr<const FaceLine> FaceStage::read(const std::string& file, const FaceVoice& voice, Known& known) const {
    const auto [at, fresh] = known.actors.try_emplace(file);
    if (fresh) {
        auto actor = std::make_shared<formats::FaceActor>();
        std::string error;
        std::vector<std::uint8_t> bytes;
        try {
            bytes = load_(file);
        } catch (const std::exception&) {
        }
        if (formats::read_face_actor(bytes, *actor, error)) at->second = std::move(actor);
        else std::fprintf(stderr, "[face] %s: %s\n", file.c_str(), error.c_str());
    }
    if (!at->second) return nullptr;
    if (std::shared_ptr<const FaceLine> line = face_line(at->second, voice.line)) return line;
    if (!face_loudness_on() || !voice.sound) return nullptr;
    const audio::VorbisPcm pcm = audio::decode_ogg_vorbis(voice.sound());
    return face_line(at->second, voice_loudness(pcm.interleaved.data(), pcm.frames(), pcm.channels, pcm.rate));
}

void FaceStage::work() {
    Known known;
    std::unique_lock<std::mutex> lock(mutex_);
    for (;;) {
        wake_.wait(lock, [this] { return over_ || !jobs_.empty(); });
        if (over_) return;
        const Job job = std::move(jobs_.front());
        jobs_.pop_front();
        busy_ = true;
        lock.unlock();
        Line line;
        try {
            line = make(job, known);
        } catch (const std::exception&) {
        }
        lock.lock();
        lines_[job.key] = std::move(line);
        busy_ = false;
    }
}

bool FaceStage::ready() {
    const std::lock_guard<std::mutex> lock(mutex_);
    return jobs_.empty() && !busy_;
}

void FaceStage::speak(const std::vector<FaceSpeaker>& who, const FaceVoice& line, int voice) {
    for (auto& [key, t] : talks_) {
        t.talk.stop();
        t.waiting = false;
    }
    for (const FaceSpeaker& s : who) {
        if (face_old() || s.name.none() || line.line.empty()) continue;
        Talk& t = talks_[{s.unit, s.who}];
        t.waits = {s.name, line.line};
        t.voice = voice;
        t.waiting = true;
        ask(s.name, line, true);
    }
}

void FaceStage::step(const VoicePlace& place, double now_ms, std::vector<SceneFace>& out) {
    out.clear();
    for (auto it = talks_.begin(); it != talks_.end();) {
        Talk& t = it->second;
        if (t.waiting) {
            const std::lock_guard<std::mutex> lock(mutex_);
            if (const auto line = lines_.find(t.waits); line != lines_.end()) {
                t.waiting = false;
                if (line->second.line) {
                    t.talk.start(line->second.line, t.voice);
                    t.looks = line->second.looks;
                }
            }
        }
        t.talk.step(place, now_ms);
        if (t.talk.over().any()) out.push_back({it->first.first, it->first.second, nullptr, t.talk.over(), t.looks});
        if (!t.waiting && t.talk.idle()) it = talks_.erase(it);
        else ++it;
    }
}

}
