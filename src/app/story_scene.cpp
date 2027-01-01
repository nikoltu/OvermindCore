#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <exception>
#include <map>
#include <set>

#include "omc/app/scene_ahead.hpp"
#include "omc/app/unit_pictures.hpp"
#include "omc/app/room_view.hpp"
#include "omc/app/melee_game.hpp"
#include "omc/app/melee_models.hpp"
#include "match/match_internal.hpp"
#include "omc/app/player_options.hpp"
#include "omc/app/script_sound_player.hpp"
#include "omc/audio/mixer.hpp"
#include "omc/campaign/mission_natives_state.hpp"
#include "omc/core/frame_prof.hpp"
#include "omc/core/xml.hpp"
#include "omc/render/anim.hpp"
#include "omc/render/clip_clock.hpp"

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
    int set_clip = -1;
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

bool scene_set_clip_old() {
    static const bool old = std::getenv("OMC_SCENE_SET_CLIP_OLD") != nullptr;
    return old;
}

struct Playing {
    int seq = 0;
    float time = 0.0f;
    int turns = -1;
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
        if (std::size_t(seq) < model.sequences.size() && model.sequences[std::size_t(seq)].length_ms() > 0) {
            const float length = float(model.sequences[std::size_t(seq)].length_ms());
            local = std::fmod(now, length);
            if (!campaign::native_switch("OMC_SCENE_TURNS_OLD")) out.turns = render::clip_clock(now, double(length)).turns;
        }
    }
    if (std::size_t(seq) < model.sequences.size()) local = std::min(local, float(model.sequences[std::size_t(seq)].length_ms()));
    out.seq = seq;
    out.time = local;
    return out;
}

const core::XmlNode* actor_state(const core::XmlNode& root) {
    if (root.name == "ActorState") return &root;
    for (const core::XmlNode& c : root.children)
        if (c.name == "ActorState") return &c;
    return nullptr;
}

std::vector<std::string> anim_files(const core::XmlNode& node) {
    std::vector<std::string> files;
    for (const core::XmlNode& child : node.children)
        if (child.name == "FileNode" && child.attr("filePath")) files.push_back(*child.attr("filePath"));
    return files;
}

void follow_set_clips(std::vector<SceneActor>& actors, const sim::World& world, MatchScene& units, MeleeModels& models) {
    for (SceneActor& actor : actors) {
        actor.set_clip = -1;
        const formats::Model& shown = actor.model->model;
        if (shown.lights.empty() || scene_set_clip_old()) continue;
        for (const sim::Unit& u : world.units()) {
            if (!u.alive || u.id >= units.driver.actors.size()) continue;
            const render::AnimSlot* slot = units.driver.actors[u.id].top_slot();
            const formats::Model* own = slot ? models.model_for(u.catalog_id) : nullptr;
            if (!own || own->name != shown.name || slot->sequence < 0 || std::size_t(slot->sequence) >= own->sequences.size()) continue;
            actor.set_clip = sequence_named(shown, own->sequences[std::size_t(slot->sequence)].name);
            break;
        }
    }
}

}

struct StoryScene {
    std::vector<SceneActor> actors;
    int camera = -1;
    double time_ms = 0.0;
};

struct StoryFile {
    core::XmlNode root;
    std::vector<std::pair<std::string, std::vector<std::string>>> models;

    explicit StoryFile(const std::vector<std::uint8_t>& xml);
    const core::XmlNode* state() const { return actor_state(root); }
};

struct StoryWanted {
    std::shared_ptr<std::vector<StoryFile>> files = std::make_shared<std::vector<StoryFile>>();
    std::shared_ptr<void> reading;
    std::size_t at = 0;
    double time_ms = 0.0;
};

StoryFile::StoryFile(const std::vector<std::uint8_t>& xml) {
    try {
        root = core::xml_parse(xml);
    } catch (const std::exception&) {
        return;
    }
    if (const core::XmlNode* from = state())
        for (const core::XmlNode& node : from->children)
            if (node.name == "ActorNode" && node.attr_or("enabled", "true") != "false" && !node.attr_or("model", "").empty())
                models.emplace_back(node.attr_or("model", ""), anim_files(node));
}

static bool scene_file_old() {
    static const bool old = std::getenv("OMC_SCENE_FILE_OLD") != nullptr;
    return old || room_models_old();
}

struct MeleeGame::ScriptAudio {
    std::function<std::vector<MeleeAudio::SoundRead>(const std::string&, int)> reads;
    std::unique_ptr<ScriptSoundPlayer> player;
    std::string echo;
};

void MeleeGame::play_script_sounds(const campaign::ScriptSounds& sounds, int player,
                                   const std::function<std::vector<MeleeAudio::SoundRead>(const std::string&, int)>& reads, bool running) {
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
            return sound_.speaker->script_source(sound, variation, own->reads(sound, variation));
        };
        host.admit = [this](audio::Mixer& m, const std::string& sound, float loudness, bool pinned, bool only_free) {
            return sound_.speaker->admit_script_sound(m, sound, loudness, pinned, only_free);
        };
        host.enter = [this](int id, const std::string& sound, bool pinned) { sound_.speaker->enter_script_sound(id, sound, pinned); };
        host.pin = [this](int id, bool pinned) { sound_.speaker->pin_script_sound(id, pinned); };
        host.reach = [this, player](const campaign::ScriptSound& s, const campaign::SoundNoise& n) {
            if (!n.placed) return sound_.speaker->noise_gain(s.sound, -1.0f);
            float x = camera_.control.focus.x, y = camera_.control.focus.y;
            const auto cam = mission_view_.hooks.room.cameras.find(player);
            if (story_view() && cam != mission_view_.hooks.room.cameras.end() && cam->second.unit > 0 && std::size_t(cam->second.unit) <= world().units().size()) {
                const sim::Unit& u = world().units()[std::size_t(cam->second.unit - 1)];
                x = float(u.x.to_double());
                y = float(u.y.to_double());
            }
            return sound_.speaker->noise_gain(s.sound, std::hypot(float(n.x.to_double()) - x, float(n.y.to_double()) - y));
        };
        own->player = std::make_unique<ScriptSoundPlayer>(player, std::move(host));
    }
    script_audio_->reads = reads;
    script_audio_->player->update(sounds, running);
    const campaign::RoomState& room = mission_view_.hooks.room;
    const std::string echo = player_options().reverb ? room.echo : std::string();
    if (echo == script_audio_->echo) return;
    script_audio_->echo = echo;
    sound_.speaker->with_mixer([&](audio::Mixer& m) {
        for (const char* dry : {"Music", "UI", "Alert"}) m.set_bus_dry(m.bus(dry), true);
        m.set_echo(room_echo(cat_, echo), std::uint32_t(room.echo_blend * 1000.0));
    });
}

bool MeleeGame::set_story_scene(const std::vector<std::uint8_t>& xml) {
    if (!models_ || !ui_store_) return false;
    return build_story_scene(StoryFile(xml));
}

bool MeleeGame::build_story_scene(const StoryFile& file) {
    const core::XmlNode* state = file.state();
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
        for (const core::XmlNode& child : node.children) {
            if (child.name != "AnimLayerNode") continue;
            for (const core::XmlNode& b : child.children)
                if (b.name == "AnimBlock") actor.blocks.push_back({b.attr_or("anim", ""), number(b, "time"), number(b, "duration")});
        }
        actor.model = models_->scene_model(*ui_store_, *path, anim_files(node));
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

void MeleeGame::want_story_scene(std::vector<std::vector<std::uint8_t>> files, std::function<std::vector<std::vector<std::uint8_t>>()> read) {
    mission_view_.story_wanted.reset();
    if (room_models_old()) story_scene_.reset();
    mission_view_.story_wanted = std::make_shared<StoryWanted>();
    StoryWanted& want = *mission_view_.story_wanted;
    mission_view_.hooks.hold.cut = true;
    if (read && models_ && !scene_file_old()) {
        want.reading = models_->aside([read = std::move(read), to = want.files] {
            for (const std::vector<std::uint8_t>& xml : read()) to->emplace_back(xml);
        });
    } else {
        for (const std::vector<std::uint8_t>& xml : read ? read() : files) want.files->emplace_back(xml);
    }
    settle_story_scene();
}

bool MeleeGame::settle_story_scene(bool late) {
    if (!mission_view_.story_wanted || !models_ || !ui_store_) return true;
    const std::shared_ptr<StoryWanted> want = mission_view_.story_wanted;
    if (want->reading && !models_->aside_done(want->reading)) {
        if (!late) return false;
        std::fprintf(stderr, "models: waited too long, going on without the file of the scene\n");
        clear_story_scene();
        return true;
    }
    for (; want->at < want->files->size(); ++want->at) {
        const StoryFile& file = (*want->files)[want->at];
        bool ready = true;
        for (const auto& [path, files] : file.models) ready = models_->scene_ready(*ui_store_, path, files, late) && ready;
        if (!ready) return false;
        if (!build_story_scene(file)) continue;
        mission_view_.story_wanted.reset();
        set_story_scene_time(want->time_ms);
        return true;
    }
    clear_story_scene();
    return true;
}


std::vector<std::vector<unsigned char>> read_scene_files(const casc::Storage& store, const std::vector<std::string>& roots, std::string rel) {
    std::replace(rel.begin(), rel.end(), '\\', '/');
    std::vector<std::vector<unsigned char>> files;
    for (const std::string& root : roots) {
        try {
            files.push_back(store.read_by_name(root + "/" + rel));
        } catch (const std::exception&) {
        }
    }
    return files;
}

bool SceneAhead::old() {
    static const bool off = std::getenv("OMC_SCENE_AHEAD_OLD") != nullptr;
    return off || room_models_old();
}

void SceneAhead::list(const std::vector<std::string>& words, std::vector<std::string> roots) {
    constexpr const char* kFolder = "cinematicscenes";
    roots_ = std::move(roots);
    paths_.clear();
    now_.reset();
    for (const std::string& w : words) {
        std::string low = w;
        for (char& c : low) c = c == '\\' ? '/' : char(std::tolower(static_cast<unsigned char>(c)));
        if (low.rfind(kFolder, 0) == 0 && std::find(paths_.begin(), paths_.end(), w) == paths_.end()) paths_.push_back(w);
    }
}

void SceneAhead::step(MeleeModels& models, casc::Storage& store) {
    if (!now_) {
        if (paths_.empty()) return;
        if (models.memory_bytes(nullptr) >= MeleeModels::memory_limit()) return paths_.clear();
        now_ = std::make_shared<StoryWanted>();
        now_->reading = models.aside([&store, roots = roots_, rel = paths_.front(), to = now_->files] {
            for (const std::vector<unsigned char>& xml : read_scene_files(store, roots, rel)) to->emplace_back(xml);
        });
        paths_.erase(paths_.begin());
    }
    if (!models.aside_done(now_->reading)) return;
    bool ready = true;
    for (const StoryFile& file : *now_->files)
        for (const auto& [path, moves] : file.models) ready = models.scene_ready(store, path, moves) && ready;
    if (ready) now_.reset();
}

bool ModelHold::old() {
    static const bool off = std::getenv("OMC_SCENE_HOLD_OLD") != nullptr;
    return off || room_models_old();
}

bool ModelHold::films_old() {
    static const bool off = std::getenv("OMC_PORTRAIT_FILM_START_OLD") != nullptr;
    return off || old();
}

bool ModelHold::menu_old() {
    static const bool off = std::getenv("OMC_SCENE_HOLD_MENU_OLD") != nullptr;
    return off;
}

bool ModelHold::canvas_old() {
    static const bool off = std::getenv("OMC_HELD_CANVAS_OLD") != nullptr;
    return off;
}

bool ModelHold::canvas_any_old() {
    static const bool off = std::getenv("OMC_HELD_CANVAS_ANY_OLD") != nullptr;
    return off;
}

bool ModelHold::units_old() {
    static const bool off = std::getenv("OMC_SCENE_HOLD_UNITS_OLD") != nullptr;
    return off;
}

bool ModelHold::limit_old() {
    static const bool off = std::getenv("OMC_ROOM_WAIT_LIMIT_OLD") != nullptr;
    return off;
}

bool ModelHold::room_late() const { return room_since && !limit_old() && std::chrono::steady_clock::now() - *room_since >= kMost; }

bool ModelHold::sounds_old() {
    static const bool off = std::getenv("OMC_SCENE_HOLD_SOUNDS_OLD") != nullptr;
    return off;
}

bool MeleeGame::scene_units_ready(bool in_time) {
    std::set<std::string>& kinds = mission_view_.hooks.hold.kinds;
    if (ModelHold::units_old() || replay_.fast || !mission_view_.is_mission || !mission_view_.presentation.scene_on(mission_view_.story_view) || mission_view_.story_view) {
        kinds.clear();
        return true;
    }
    std::vector<std::pair<float, float>> looks = {{camera_.control.focus.x, camera_.control.focus.y}};
    if (const campaign::CameraSteps* asked = mission_view_.hooks.camera_steps)
        for (const campaign::CameraStep& s : asked->steps())
            if (s.aimed) looks.emplace_back(float(s.x), float(s.y));
    const float reach = camera_.control.distance * 1.5f + 12.0f;
    struct Want {
        std::string kind;
        bool rising = false, in_picture = false;
        unsigned pick = 0;
    };
    std::map<std::string, Want> asked;
    for (const sim::Unit& u : world_.units()) {
        const std::string& kind = world_.morph_shown_id(u.id);
        if (!u.alive || kind.empty()) continue;
        const unsigned pick = u.id < layout_.unit_variation.size() && layout_.unit_variation[u.id] >= 0 ? unsigned(layout_.unit_variation[u.id]) : unsigned(u.id);
        const std::string key = kind + (u.constructing ? "|build" : "|" + std::to_string(pick));
        if (kinds.count(key)) continue;
        const float x = float(u.x.to_double()), y = float(u.y.to_double());
        if (scene_.model_can_wait(ctx_, camera_, mission_view_.story_view, kind, x, y)) continue;
        const bool seen = !u.hidden && std::any_of(looks.begin(), looks.end(), [&](const auto& at) { return std::fabs(x - at.first) <= reach && std::fabs(y - at.second) <= reach; });
        Want& want = asked[key];
        want = {kind, u.constructing, want.in_picture || seen, pick};
    }
    bool ready = true;
    for (const auto& [key, want] : asked) {
        const std::string& kind = want.kind;
        const bool in_picture = want.in_picture;
        const bool loaded = models_->unit_ready(*ui_store_, kind, MeleeModels::memory_limit()) && (want.rising ? models_->build_ready(*ui_store_, kind) : models_->variation_ready(*ui_store_, kind, want.pick));
        if (!loaded && in_time) {
            ready = false;
            continue;
        }
        if (!loaded && !ModelHold::limit_old()) models_->let_go("unit|" + kind, true);
        const formats::Model* m = in_picture && in_time && unit_pictures() ? models_->model_for(kind) : nullptr;
        if (m && !unit_pictures()(*m, *ui_store_)) ready = false;
        else if (in_picture || !in_time) kinds.insert(key);
    }
    return ready;
}

bool MeleeGame::hold_for_models() {
    ModelHold& hold = mission_view_.hooks.hold;
    if (net_ || !models_ || !ui_store_ || ModelHold::old()) return hold.on = false;
    constexpr auto kPictures = ModelHold::kMost;
    const auto now = std::chrono::steady_clock::now();
    const std::uint32_t id = mission_view_.story_model_unit;
    const bool by_unit = mission_view_.story_view && id < world_.units().size();
    const bool late = hold.on && now - hold.since >= kPictures && !ModelHold::limit_old();
    bool ready = settle_story_scene(late);
    if (by_unit) ready = models_->camera_ready(*ui_store_, world_.units()[id].catalog_id, std::string(), mission_view_.story_model_name, late) && ready;
    if (!hold.on) hold.since = now;
    if (ready && hold.cut && unit_pictures() && now - hold.since < kPictures) {
        if (story_scene_)
            for (const SceneActor& actor : story_scene_->actors) ready = unit_pictures()(actor.model->model, *ui_store_) && ready;
        if (const formats::Model* m = by_unit ? models_->model_for(world_.units()[id].catalog_id) : nullptr) ready = unit_pictures()(*m, *ui_store_) && ready;
    }
    if (ready) hold.cut = false;
    if (hold.films) ready = hold.films() && ready;
    ready = scene_units_ready(now - hold.since < kPictures) && ready;
    if (!ready) render::frame_prof_count("world.models_waiting", 1.0);
    return hold.on = !ready;
}

bool MeleeGame::held_by_models() {
    if (!mission_view_.hooks.hold.on) return false;
    if (hold_for_models() || (pause_menu_open_ && !ModelHold::menu_old())) return mission_view_.hooks.hold.on = true;
    if (mission_view_.hooks.hold.go_on) mission_view_.hooks.hold.go_on();
    return false;
}

void MeleeGame::clear_story_scene() {
    mission_view_.story_wanted.reset();
    story_scene_.reset();
}

void MeleeGame::set_story_scene_time(double ms) {
    if (mission_view_.story_wanted) {
        mission_view_.story_wanted->time_ms = ms;
        settle_story_scene();
        return;
    }
    if (story_scene_ && std::fabs(story_scene_->time_ms - ms) > 150.0) story_scene_->time_ms = ms;
}

std::size_t MeleeGame::story_scene_actors() const { return story_scene_ ? story_scene_->actors.size() : 0; }

void MeleeGame::story_scene_frame(float dt_ms, float aspect, std::vector<render::SceneInstance>& scene, render::Camera& cam) {
    if (!story_scene_) return;
    story_scene_->time_ms += double(dt_ms);
    const float now = float(story_scene_->time_ms);
    if (models_) follow_set_clips(story_scene_->actors, world_, scene_, *models_);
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
            if (const float f = MeleeModels::story_fovy(p, std::uint32_t(at.seq), at.time); f > 0.01f) cam.fovy = campaign::native_switch("OMC_FILM_WIDE_OLD") ? f : room_fovy(f, aspect);
            if (p.znear > 0.0f) cam.znear = p.znear;
            if (p.zfar > cam.znear) cam.zfar = p.zfar;
            const MeleeModels::Focus dof = MeleeModels::camera_focus(p, std::uint32_t(at.seq), at.time);
            film_dof(cam, dof.amount, dof.focus, dof.start, dof.end);
            cam.orthographic = false;
            continue;
        }
        if (!actor.model->model.vertex_count) continue;
        render::SceneInstance inst;
        inst.model = &actor.model->model;
        inst.world = actor.world;
        inst.seq = at.seq;
        inst.time_ms = at.time;
        inst.fx_clock_ms = double(now);
        inst.looped = at.turns >= 0 && actor.set_clip < 0 ? render::clip_turns(at.turns) : now > at.time + 1.0f ? 1 : 0;
        if (actor.set_clip >= 0 && actor.set_clip != at.seq) {
            inst.global_layers.push_back({std::uint32_t(at.seq), at.time});
            inst.seq = actor.set_clip;
            inst.time_ms = std::min(now, float(actor.model->model.sequences[std::size_t(actor.set_clip)].length_ms()));
        }
        if (actor.colour >= 0) {
            inst.team = team_colour_for(cat_, actor.colour, false);
            inst.team_emissive = team_emissive_for(cat_, actor.colour);
        }
        scene.push_back(inst);
    }
}

}
