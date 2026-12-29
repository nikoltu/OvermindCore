#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <exception>

#include "omc/app/room_view.hpp"
#include "omc/app/melee_game.hpp"
#include "omc/app/melee_models.hpp"
#include "match/match_internal.hpp"
#include "omc/app/script_sound_player.hpp"
#include "omc/audio/mixer.hpp"
#include "omc/audio/vorbis.hpp"
#include "omc/core/xml.hpp"
#include "omc/render/anim.hpp"

namespace omc::app {

namespace {

struct SceneBlock {
    std::string anim;
    float time = 0.0f;
    float duration = 0.0f;
};

struct SceneActor {
    std::string name;
    const MeleeModels::Portrait* model = nullptr;
    render::Mat4 world = render::Mat4::identity();
    std::vector<SceneBlock> blocks;
    int colour = -1;
};

bool scene_colour_old() {
    static const bool old = std::getenv("OMC_SCENE_COLOUR_OLD") != nullptr;
    return old;
}

bool same_name(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) return false;
    return true;
}

int sequence_named(const formats::Model& model, const std::string& name) {
    for (std::size_t i = 0; i < model.sequences.size(); ++i)
        if (same_name(model.sequences[i].name, name)) return int(i);
    return -1;
}

struct Playing {
    int seq = 0;
    float time = 0.0f;
};

Playing playing(const SceneActor& actor, float now) {
    const formats::Model& model = actor.model->model;
    const auto take = [&](bool running) -> const SceneBlock* {
        for (const SceneBlock& b : actor.blocks) {
            const bool active = b.duration > 0.0f && now >= b.time && now < b.time + b.duration;
            if ((active || !running) && sequence_named(model, b.anim) >= 0) return &b;
        }
        return nullptr;
    };
    const SceneBlock* block = take(true);
    if (!block) block = take(false);
    Playing out;
    float local = now;
    int seq = -1;
    if (block) {
        seq = sequence_named(model, block->anim);
        local = std::max(0.0f, now - block->time);
    }
    if (seq < 0) {
        seq = std::max(0, sequence_named(model, "Stand"));
        if (std::size_t(seq) < model.sequences.size() && model.sequences[std::size_t(seq)].length_ms() > 0)
            local = std::fmod(now, float(model.sequences[std::size_t(seq)].length_ms()));
    }
    if (std::size_t(seq) < model.sequences.size()) local = std::min(local, float(model.sequences[std::size_t(seq)].length_ms()));
    out.seq = seq;
    out.time = local;
    return out;
}

audio::PcmClip decoded(const std::vector<std::uint8_t>& bytes) {
    audio::PcmClip clip;
    try {
        audio::WavData wav;
        if (audio::decode_wav(bytes, wav)) {
            clip.samples = std::move(wav.samples);
            clip.rate = wav.rate;
            clip.channels = wav.channels;
        } else {
            audio::VorbisPcm p = audio::decode_ogg_vorbis(bytes);
            clip.samples = std::move(p.interleaved);
            clip.rate = p.rate;
            clip.channels = p.channels;
        }
    } catch (const std::exception&) {
        return audio::PcmClip{};
    }
    return clip;
}

}

struct MeleeGame::StoryScene {
    std::vector<SceneActor> actors;
    int camera = -1;
    double time_ms = 0.0;
};

struct MeleeGame::ScriptAudio {
    std::function<std::vector<std::uint8_t>(const std::string&, int)> bytes;
    std::unique_ptr<ScriptSoundPlayer> player;
    std::string echo;
};

void MeleeGame::play_script_sounds(const campaign::ScriptSounds& sounds, int player,
                                   const std::function<std::vector<std::uint8_t>(const std::string&, int)>& bytes) {
    if (!sound_.speaker) return;
    if (!script_audio_) {
        if (sounds.sounds().empty() && sounds.channels().empty() && mission_view_.hooks.room.echo.empty()) return;
        script_audio_ = std::make_shared<ScriptAudio>();
        ScriptAudio* own = script_audio_.get();
        ScriptSoundHost host;
        host.mixer = [this](const std::function<void(audio::Mixer&)>& use) {
            if (sound_.speaker) sound_.speaker->with_mixer(use);
        };
        host.clip = [this, own](const std::string& sound, int variation) {
            return sound_.speaker->sound_cache().get("script:" + sound + "#" + std::to_string(variation),
                                             [&] { return decoded(own->bytes(sound, variation)); });
        };
        own->player = std::make_unique<ScriptSoundPlayer>(player, std::move(host));
    }
    script_audio_->bytes = bytes;
    script_audio_->player->update(sounds, true);
    const campaign::RoomState& room = mission_view_.hooks.room;
    if (room.echo == script_audio_->echo) return;
    script_audio_->echo = room.echo;
    sound_.speaker->with_mixer([&](audio::Mixer& m) {
        for (const char* dry : {"Music", "UI", "Alert"}) m.set_bus_dry(m.bus(dry), true);
        m.set_echo(room_echo(cat_, room.echo), std::uint32_t(room.echo_blend * 1000.0));
    });
}

bool MeleeGame::set_story_scene(const std::vector<std::uint8_t>& xml) {
    if (!models_ || !ui_store_) return false;
    core::XmlNode root;
    try {
        root = core::xml_parse(xml);
    } catch (const std::exception&) {
        return false;
    }
    const core::XmlNode* state = root.name == "ActorState" ? &root : nullptr;
    for (const core::XmlNode& c : root.children)
        if (!state && c.name == "ActorState") state = &c;
    if (!state) return false;
    const auto number = [](const core::XmlNode& n, const char* key) {
        const std::string* v = n.attr(key);
        return v ? float(std::atof(v->c_str())) : 0.0f;
    };
    auto made = std::make_shared<StoryScene>();
    for (const core::XmlNode& node : state->children) {
        if (node.name != "ActorNode" || node.attr_or("enabled", "true") == "false") continue;
        const std::string* path = node.attr("model");
        if (!path || path->empty()) continue;
        SceneActor actor;
        actor.name = node.attr_or("name", "");
        if (node.attr("teamColorIndex") && !scene_colour_old()) actor.colour = int(number(node, "teamColorIndex"));
        std::vector<std::string> files;
        for (const core::XmlNode& child : node.children) {
            if (child.name == "FileNode" && child.attr("filePath")) files.push_back(*child.attr("filePath"));
            if (child.name != "AnimLayerNode") continue;
            for (const core::XmlNode& b : child.children)
                if (b.name == "AnimBlock") actor.blocks.push_back({b.attr_or("anim", ""), number(b, "time"), number(b, "duration")});
        }
        actor.model = models_->scene_model(*ui_store_, *path, files);
        if (!actor.model) continue;
        float x = 0.0f, y = 0.0f, z = 0.0f;
        if (const std::string* p = node.attr("position")) std::sscanf(p->c_str(), "%f,%f,%f", &x, &y, &z);
        actor.world = render::translation(x, y, z) * render::rotation_z(number(node, "facing") * render::kDegToRad);
        if (actor.name == "Cam_Export" && actor.model->cam_bone >= 0) made->camera = int(made->actors.size());
        made->actors.push_back(std::move(actor));
    }
    if (made->camera < 0) return false;
    story_scene_ = std::move(made);
    return true;
}

void MeleeGame::clear_story_scene() { story_scene_.reset(); }

void MeleeGame::set_story_scene_time(double ms) {
    if (story_scene_ && std::fabs(story_scene_->time_ms - ms) > 150.0) story_scene_->time_ms = ms;
}

std::size_t MeleeGame::story_scene_actors() const { return story_scene_ ? story_scene_->actors.size() : 0; }

void MeleeGame::story_scene_frame(float dt_ms, std::vector<render::SceneInstance>& scene, render::Camera& cam) {
    if (!story_scene_) return;
    story_scene_->time_ms += double(dt_ms);
    const float now = float(story_scene_->time_ms);
    scene.clear();
    for (std::size_t i = 0; i < story_scene_->actors.size(); ++i) {
        const SceneActor& actor = story_scene_->actors[i];
        const Playing at = playing(actor, now);
        if (int(i) == story_scene_->camera) {
            const MeleeModels::Portrait& p = *actor.model;
            const std::vector<render::Mat4> bones = render::pose_world(p.model, std::uint32_t(at.seq), at.time);
            if (std::size_t(p.cam_bone) >= bones.size()) continue;
            const render::Mat4 m = actor.world * bones[std::size_t(p.cam_bone)];
            cam.eye = {m.m[12], m.m[13], m.m[14]};
            cam.center = {cam.eye.x - m.m[8], cam.eye.y - m.m[9], cam.eye.z - m.m[10]};
            const float up = std::sqrt(m.m[4] * m.m[4] + m.m[5] * m.m[5] + m.m[6] * m.m[6]);
            if (up > 1e-6f) cam.up = {m.m[4] / up, m.m[5] / up, m.m[6] / up};
            if (const float f = MeleeModels::story_fovy(p, std::uint32_t(at.seq), at.time); f > 0.01f) cam.fovy = f;
            if (p.znear > 0.0f) cam.znear = p.znear;
            if (p.zfar > cam.znear) cam.zfar = p.zfar;
            cam.orthographic = false;
            continue;
        }
        if (!actor.model->model.vertex_count) continue;
        render::SceneInstance inst;
        inst.model = &actor.model->model;
        inst.world = actor.world;
        inst.seq = at.seq;
        inst.time_ms = at.time;
        if (actor.colour >= 0) {
            inst.team = team_colour_for(cat_, actor.colour, false);
            inst.team_emissive = team_emissive_for(cat_, actor.colour);
        }
        scene.push_back(inst);
    }
}

}
