#include "omc/app/room_walk.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <utility>

#include "omc/app/dialog_view.hpp"
#include "omc/app/front_end.hpp"
#include "omc/app/melee_game.hpp"
#include "omc/app/mission_overlay.hpp"
#include "omc/campaign/mission_script.hpp"
#include "omc/campaign/script_sounds.hpp"
#include "omc/render/project.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

namespace {

constexpr std::int64_t kSecond = script::Vm::kTicksPerSecond;
constexpr std::int64_t kSettle = 2 * kSecond, kQuiet = kSecond, kHold = 3 * kSecond, kEscapeGap = 3 * kSecond / 2;
constexpr std::int64_t kGiveUp = 90 * kSecond;
constexpr int kHoverTicks = 2, kHoverFrames = 3, kHoldFrames = 2, kMostAsides = 4, kMostEscapes = 3;
constexpr std::size_t kMostRows = 1000;

enum : unsigned {
    kTalk = 1, kWindow = 2, kQuestion = 4, kFilm = 8, kScene = 16, kFade = 32, kSkippable = 64, kShut = 128, kCamera = 256, kRoom = 512
};

const char* window_name(campaign::StoryPanel panel) {
    switch (panel) {
        case campaign::StoryPanel::Store: return "window store";
        case campaign::StoryPanel::Research: return "window research";
        case campaign::StoryPanel::Troops: return "window troops";
        case campaign::StoryPanel::Report: return "window archive";
        default: return "window";
    }
}

std::string signal_names(unsigned on) {
    constexpr const char* kNames[] = {"talk", "window", "question", "film", "scene", "fade", "skippable part", "nothing clickable", "camera", "other room"};
    std::string out;
    for (unsigned k = 0; k < std::size(kNames); ++k)
        if (on & (1u << k)) out += (out.empty() ? "" : ", ") + std::string(kNames[k]);
    return out;
}

const campaign::RoomCamera* camera_of(const campaign::MissionScript& script, int player) {
    const auto& cameras = script.room_state().cameras;
    const auto it = cameras.find(player);
    return it == cameras.end() ? nullptr : &it->second;
}

bool enabled_trigger(const script::ScriptRuntime& rt, std::int64_t trigger) {
    const script::TriggerObj* t = rt.trigger(trigger);
    return t && t->enabled && !t->destroyed;
}

std::string cell(std::string text) {
    for (char& c : text)
        if (c == '\t' || c == '\n' || c == '\r') c = ' ';
    return text.empty() ? "-" : text;
}

}

RoomWalk::RoomWalk(std::string file) : file_(std::move(file)) {
    if (std::FILE* f = file_.empty() ? nullptr : std::fopen(file_.c_str(), "wb")) std::fclose(f);
    say("room\tmissions won\tkind\twhat\thandler\tfollowed\tnot bound\troom came back\tscript errors");
}

void RoomWalk::say(const std::string& line) {
    std::FILE* f = file_.empty() ? nullptr : std::fopen(file_.c_str(), "ab");
    if (!f) return;
    std::fprintf(f, "%s\n", line.c_str());
    std::fclose(f);
}

void RoomWalk::write(const RoomWalkRow& row) {
    rows_.push_back(row);
    say(cell(row.room) + "\t" + std::to_string(row.missions) + "\t" + (row.button ? "button" : "thing") + "\t" + cell(row.what) + "\t" + cell(row.handler) + "\t" +
        cell(row.followed) + "\t" + cell(row.missing) + "\t" + cell(row.back) + "\t" + std::to_string(row.errors));
}

std::string RoomWalk::room_name(const campaign::MissionScript& script, int player) {
    const campaign::RoomCamera* camera = camera_of(script, player);
    return camera ? script.unit_type(camera->unit) : std::string();
}

std::vector<std::uint32_t> RoomWalk::things(const campaign::MissionScript& script, const sim::World& world, int player) {
    const script::ScriptRuntime& rt = script.runtime();
    bool any = false;
    std::set<std::int64_t> named;
    for (const script::EventReg& r : rt.registrations()) {
        if (r.done || r.event != "UnitClick" || !enabled_trigger(rt, r.trigger)) continue;
        if (r.args.size() > 1 && r.args[1].i != 0) named.insert(rt.resolve_unitref(r.args[1].i));
        else any = true;
    }
    std::vector<std::uint32_t> out;
    for (const sim::Unit& u : world.units()) {
        if (!u.alive || u.hidden || !script.unit_cursorable(u.id) || !script.wants_unit_click(u.id, player)) continue;
        if (named.count(script.unit_handle(u.id)) || (any && !script.unit_cursor(u.id).empty())) out.push_back(u.id);
    }
    return out;
}

std::vector<std::int32_t> RoomWalk::buttons(const campaign::MissionScript& script, int player) {
    const campaign::DialogSystem& dialogs = script.dialogs();
    const std::int32_t question = script.hub_view().custom_dialog.dialog;
    std::vector<std::int32_t> out;
    for (const auto& [id, item] : dialogs.items())
        if (item.type == campaign::DialogItemType::Button && dialogs.shown(id, player) && (!question || item.dialog != question)) out.push_back(id);
    return out;
}

std::string RoomWalk::label(const campaign::MissionScript& script, std::int32_t item, int player) {
    const campaign::DialogItem* i = script.dialogs().item(item);
    if (!i) return {};
    for (const std::string& text : {i->text.of(player), i->tooltip.of(player), i->image.of(player).ref})
        if (std::string plain = strip_text_markup(text); !plain.empty()) return plain;
    int place = 1;
    for (const auto& [id, other] : script.dialogs().items())
        if (id < item && other.dialog == i->dialog) ++place;
    return "button " + std::to_string(place);
}

unsigned RoomWalk::signals(const campaign::MissionScript& script, const sim::World& world) const {
    const std::int64_t now = script.runtime().vm().now();
    unsigned on = 0;
    if (script.talking() || !script.captions().empty()) on |= kTalk;
    if (script.planet_panel_shown() || script.story_panel_shown() != campaign::StoryPanel::Count) on |= kWindow;
    if (script.question_open()) on |= kQuestion;
    const campaign::MissionScript::ScriptScene& scene = script.scene();
    if (!scene.path.empty() && now < scene.start_tick + scene.length) on |= kFilm;
    if (script.presentation().cinematic) on |= kScene;
    if (script.presentation().fade(double(now)) > 0.0) on |= kFade;
    if (script.skippable()) on |= kSkippable;
    if (!room_known_) return on;
    const campaign::RoomCamera* camera = camera_of(script, player_);
    if (room_name(script, player_) != room_) return on | kRoom | kCamera;
    if (camera && (camera->unit != camera_unit_ || camera->camera != camera_)) on |= kCamera;
    if (had_things_ && things(script, world, player_).empty()) on |= kShut;
    return on;
}

std::vector<std::int64_t> RoomWalk::listeners(const campaign::MissionScript& script, const Target& target) const {
    const script::ScriptRuntime& rt = script.runtime();
    std::set<std::int64_t> out;
    for (const script::EventReg& r : rt.registrations()) {
        if (r.done || !enabled_trigger(rt, r.trigger)) continue;
        if (target.button) {
            if (r.event != "DialogControl") continue;
            if (r.args.size() >= 4 && ((r.args[2].i != 0 && r.args[2].i != target.item) || r.args[3].i > 0)) continue;
        } else {
            if (r.event != "UnitClick") continue;
            if (r.args.size() > 1 && r.args[1].i != 0 && rt.resolve_unitref(r.args[1].i) != script.unit_handle(target.unit)) continue;
        }
        out.insert(r.trigger);
    }
    return {out.begin(), out.end()};
}

RoomWalk::Runs RoomWalk::runs(const campaign::MissionScript& script) const {
    Runs out;
    out.heard = !heard_by_.empty();
    for (const std::int64_t id : heard_by_) {
        const script::TriggerObj* t = script.runtime().trigger(id);
        if (!t) continue;
        out.tried += t->eval_count;
        out.ran += t->exec_count;
        out.going = out.going || script.runtime().trigger_running(id);
    }
    return out;
}

void RoomWalk::turn(Stage stage, std::int64_t tick) {
    stage_ = stage;
    stage_tick_ = tick;
    stage_frames_ = 0;
    quiet_tick_ = -1;
}

void RoomWalk::begin_room(const campaign::MissionScript& script, const sim::World& world, unsigned kept) {
    room_known_ = true;
    room_ = room_name(script, player_);
    const campaign::RoomCamera* camera = camera_of(script, player_);
    camera_unit_ = camera ? camera->unit : 0;
    camera_ = camera ? camera->camera : std::string();
    ignored_ = kept;
    had_things_ = !things(script, world, player_).empty();
    closed_.clear();
    for (const std::int32_t id : buttons(script, player_))
        if (!script.dialogs().item(id)->enabled.of(player_)) closed_.insert(label(script, id, player_));
    if (walked_.insert(room_).second) say("# room " + cell(room_) + ": " + std::to_string(things(script, world, player_).size()) + " things, " +
                                          std::to_string(buttons(script, player_).size()) + " buttons" + (kept ? ", always on: " + signal_names(kept) : std::string()));
    choose(script, world);
}

void RoomWalk::choose(const campaign::MissionScript& script, const sim::World& world) {
    const std::int64_t now = script.runtime().vm().now();
    moving_on_ = aside_ = false;
    pending_ = false;
    turn(Stage::Done, now);
    if (rows_.size() >= kMostRows) return say("# stopped: too many rows");
    std::map<std::string, int> seen;
    for (const std::uint32_t id : things(script, world, player_)) {
        const std::string& type = script.unit_type(script.unit_handle(id));
        if (seen[type]++ < tried_[key_of(type)]) continue;
        ++tried_[key_of(type)];
        target_ = Target{false, id, 0, type};
        return turn(Stage::Hover, now);
    }
    seen.clear();
    for (const std::int32_t id : buttons(script, player_)) {
        const std::string name = label(script, id, player_);
        const std::string key = "button|" + name;
        if (seen[key]++ < tried_[key_of(key)]) continue;
        ++tried_[key_of(key)];
        if (!script.dialogs().item(id)->enabled.of(player_)) {
            RoomWalkRow row;
            row.room = room_;
            row.missions = missions_;
            row.button = true;
            row.what = name;
            row.handler = "not clicked";
            row.followed = "locked";
            write(row);
            continue;
        }
        target_ = Target{true, sim::kNoTarget, id, name};
        return turn(Stage::Hover, now);
    }
    for (const std::int32_t id : buttons(script, player_)) {
        const auto leads = leads_to_.find(label(script, id, player_));
        if (leads == leads_to_.end() || walked_.count(leads->second) || !script.dialogs().item(id)->enabled.of(player_)) continue;
        target_ = Target{true, sim::kNoTarget, id, leads->first};
        moving_on_ = true;
        return turn(Stage::Hover, now);
    }
    say("# done: " + std::to_string(rows_.size()) + " rows, " + std::to_string(walked_.size()) + " rooms");
}

bool RoomWalk::aim(const RoomWalkHand& hand, std::string& over) {
    return target_.button ? hand.button && hand.button(target_.item, x_, y_) : hand.thing && hand.thing(target_.unit, x_, y_, over);
}

void RoomWalk::note_start(const campaign::MissionScript& script) {
    row_ = RoomWalkRow{};
    row_.room = room_;
    row_.missions = missions_;
    row_.button = target_.button;
    row_.what = target_.name;
    pending_ = true;
    followed_.clear();
    new_room_.clear();
    escapes_ = asides_ = 0;
    heard_by_ = listeners(script, target_);
    before_ = runs(script);
    missing_before_ = script.runtime().vm().stats().unimplemented;
    errors_before_ = script.runtime().vm().stats().errors.size();
    scene_before_ = script.scene().seq;
    music_before_ = script.music().seq;
    sounds_before_ = script.heard_sounds() ? std::size_t(script.heard_sounds()->last()) : 0;
    click_tick_ = script.runtime().vm().now();
}

void RoomWalk::note_seen(const campaign::MissionScript& script, unsigned now_on) {
    const auto add = [this](const std::string& what) {
        if (std::find(followed_.begin(), followed_.end(), what) == followed_.end()) followed_.push_back(what);
    };
    if (now_on & kTalk) add("talk");
    if (now_on & kWindow) add(script.planet_panel_shown() ? "window missions" : window_name(script.story_panel_shown()));
    if (now_on & kQuestion) add("question");
    if ((now_on & kFilm) || script.scene().seq != scene_before_) add("film");
    if (now_on & kScene) add("scene");
    if (now_on & kRoom) {
        new_room_ = room_name(script, player_);
        add("room " + new_room_);
    } else if (now_on & kCamera) add("camera");
    if (script.music().seq != music_before_) add("music");
    if (script.heard_sounds() && std::size_t(script.heard_sounds()->last()) != sounds_before_) add("sound");
    for (const campaign::UnitFilm& film : script.room_state().films)
        if (film.start_tick > click_tick_) add("screen film");
}

void RoomWalk::finish(const campaign::MissionScript& script, bool back) {
    if (!pending_) return;
    pending_ = false;
    const Runs after = runs(script);
    row_.handler = !before_.heard                                                                     ? "nobody listens"
                   : after.ran > before_.ran || (after.tried > before_.tried && after.going) ? "ran"
                   : after.tried > before_.tried                                                     ? "refused"
                                                                                                      : "not called";
    for (const auto& [name, count] : script.runtime().vm().stats().unimplemented) {
        const auto it = missing_before_.find(name);
        if (it == missing_before_.end() || it->second != count) row_.missing += (row_.missing.empty() ? "" : ", ") + name;
    }
    row_.errors = script.runtime().vm().stats().errors.size() - errors_before_;
    for (const std::string& what : followed_) row_.followed += (row_.followed.empty() ? "" : ", ") + what;
    if (followed_.empty()) row_.followed = "nothing";
    row_.back = back ? "yes" : "no";
    if (target_.button && !new_room_.empty()) leads_to_[target_.name] = new_room_;
    write(row_);
}

void RoomWalk::outside(const std::string& map) {
    if (away_ || !script_seen_) return;
    away_ = true;
    script_seen_ = nullptr;
    if (!pending_) return;
    pending_ = false;
    row_.handler = "ran";
    row_.followed = "other map " + map;
    row_.back = "left";
    write(row_);
}

const RoomWalk::Target* RoomWalk::way_back(const campaign::MissionScript& script) {
    for (const std::int32_t id : buttons(script, player_)) {
        const std::string name = label(script, id, player_);
        if (!closed_.count(name) || !script.dialogs().item(id)->enabled.of(player_)) continue;
        back_ = Target{true, sim::kNoTarget, id, name};
        return &back_;
    }
    return nullptr;
}

void RoomWalk::press_aside(Target target, std::int64_t tick) {
    std::swap(target, target_);
    back_ = std::move(target);
    aside_ = true;
    ++asides_;
    turn(Stage::Hover, tick);
}

void RoomWalk::watch(const campaign::MissionScript& script, const sim::World& world, RoomWalkMove& move) {
    const std::int64_t now = script.runtime().vm().now(), passed = now - click_tick_;
    const unsigned on = signals(script, world) & ~ignored_;
    note_seen(script, on);
    const unsigned rest = on & ~(kRoom | kCamera);
    const bool elsewhere = (on & kRoom) != 0;
    const bool still = on == 0 || (elsewhere && rest == 0);
    if (!still) quiet_tick_ = -1;
    else if (quiet_tick_ < 0) quiet_tick_ = now;
    if (still && passed >= kSettle && now - quiet_tick_ >= kQuiet) {
        if (!elsewhere) {
            if (moving_on_) walked_.insert(leads_to_[target_.name]);
            finish(script, true);
            return choose(script, world);
        }
        if (!moving_on_) {
            if (!target_.button && escapes_ < kMostEscapes) {
                ++escapes_;
                quiet_tick_ = -1;
                move.escape = true;
                return;
            }
            const Target* back = asides_ >= kMostAsides ? nullptr : way_back(script);
            if (back) return press_aside(*back, now);
            walked_.erase(room_);
        }
        finish(script, false);
        return begin_room(script, world, ignored_);
    }
    if (passed >= kGiveUp) {
        finish(script, false);
        if (rest == 0) return begin_room(script, world, ignored_);
        say("# stopped: the room stays busy with " + signal_names(on));
        for (const std::uint32_t id : things(script, world, player_)) say("# not tried or not repeated: " + cell(script.unit_type(script.unit_handle(id))));
        return turn(Stage::Done, now);
    }
    if (still || passed < kHold || now - escape_tick_ < kEscapeGap) return;
    escape_tick_ = now;
    const campaign::CustomDialog& question = script.hub_view().custom_dialog;
    if ((on & kQuestion) && escapes_ >= 2 && question.dialog) return press_aside(Target{true, sim::kNoTarget, question.no ? question.no : question.yes, "answer"}, now);
    ++escapes_;
    move.escape = true;
}

RoomWalkMove RoomWalk::step(const campaign::MissionScript& script, const sim::World& world, const RoomWalkHand& hand) {
    RoomWalkMove move;
    if (stage_ == Stage::Done && script_seen_ == &script) return move;
    player_ = hand.player;
    missions_ = hand.missions;
    const std::int64_t now = script.runtime().vm().now();
    if (script_seen_ != &script || now < last_tick_) {
        if (script_seen_) outside("");
        if (away_) say("# back from the other map");
        away_ = false;
        script_seen_ = &script;
        room_known_ = moving_on_ = aside_ = false;
        escape_tick_ = now;
        turn(Stage::Settle, now);
    }
    last_tick_ = now;
    ++stage_frames_;
    move.active = true;
    move.x = x_;
    move.y = y_;
    if (stage_ == Stage::Settle) {
        const unsigned on = signals(script, world);
        if (on) quiet_tick_ = -1;
        else if (quiet_tick_ < 0) quiet_tick_ = now;
        if ((!on && now - quiet_tick_ >= kSettle) || now - stage_tick_ >= kGiveUp) begin_room(script, world, on);
        else if (on && now - stage_tick_ >= kHold && now - escape_tick_ >= kEscapeGap) {
            escape_tick_ = now;
            move.escape = true;
        }
        return move;
    }
    if (stage_ == Stage::Watch) {
        watch(script, world, move);
        return move;
    }
    move.unit = target_.unit;
    move.item = target_.item;
    if (stage_ == Stage::Hover) {
        const bool rested = stage_frames_ > kHoverFrames && now - stage_tick_ >= kHoverTicks;
        if (stage_frames_ > 1 && !rested) return move;
        std::string over;
        if (!aim(hand, over)) {
            if (aside_) {
                aside_ = false;
                std::swap(target_, back_);
                turn(Stage::Watch, now);
            } else if (moving_on_) {
                walked_.insert(leads_to_[target_.name]);
                choose(script, world);
            } else {
                note_start(script);
                row_.handler = "not clicked";
                row_.followed = over.empty() ? "not on the screen" : "behind " + over;
                write(row_);
                choose(script, world);
            }
            return move;
        }
        move.x = x_;
        move.y = y_;
        if (!rested) return move;
        if (!aside_) {
            note_start(script);
            if (moving_on_) pending_ = false;
        }
        move.pressed = move.down = true;
        turn(Stage::Hold, now);
        return move;
    }
    if (stage_frames_ <= kHoldFrames) {
        move.down = true;
        return move;
    }
    move.released = true;
    if (aside_) {
        aside_ = false;
        std::swap(target_, back_);
        escape_tick_ = now;
    }
    turn(Stage::Watch, now);
    return move;
}

void FrontEnd::walk_room(render::InputState& in) {
    static const char* const file = std::getenv("OMC_ROOM_WALK");
    if (!file || !*file) return;
    if (!room_walk_) room_walk_ = std::make_shared<RoomWalk>(file);
    if (!campaign_.mission_match || !skirmish_ || !in.view_w || !in.view_h) return;
    if (!campaign_.story_match) return room_walk_->outside(load_.match_map_path);
    if (router_.top() != ScreenId::InGame) return;
    const campaign::MissionScript& script = campaign_.mission_match->script();
    MeleeGame& game = *skirmish_;
    const float w = float(in.view_w), h = float(in.view_h);
    DialogView dialogs(1, DialogHost{});
    RoomWalkHand hand;
    hand.player = script.script_player(std::max(0, skirmish_->human_player()));
    hand.missions = int(campaign_.camp_done.size());
    hand.button = [&](std::int32_t item, float& x, float& y) {
        dialogs.update(script.dialogs(), in.view_w, in.view_h);
        const ui::Rect r = dialogs.item_rect(item);
        x = r.x + r.w * 0.5f;
        y = r.y + r.h * 0.5f;
        return r.w > 0.0f && r.h > 0.0f && x >= 0.0f && y >= 0.0f && x < w && y < h;
    };
    hand.thing = [&](std::uint32_t unit, float& x, float& y, std::string& over) {
        dialogs.update(script.dialogs(), in.view_w, in.view_h);
        const auto& poses = game.pick_poses();
        if (unit >= poses.size() || !poses[unit].model) return false;
        const formats::Model& model = *poses[unit].model;
        const render::Mat4 view = (campaign_.story_cam ? *campaign_.story_cam : game.camera_control().camera()).view_proj(w / h) * poses[unit].world;
        float x0 = w, y0 = h, x1 = 0.0f, y1 = 0.0f;
        for (int k = 0; k < 8; ++k) {
            float px = 0.0f, py = 0.0f;
            const auto side = [&](int axis) { return k & (1 << axis) ? model.bounds_max[axis] : model.bounds_min[axis]; };
            if (!render::project(view, side(0), side(1), side(2), in.view_w, in.view_h, px, py)) continue;
            x0 = std::min(x0, px);
            x1 = std::max(x1, px);
            y0 = std::min(y0, py);
            y1 = std::max(y1, py);
        }
        std::map<std::string, int> others;
        const auto search = [&](float ax, float ay, float bx, float by, int steps) {
            float best = -1.0f;
            const float mx = (ax + bx) * 0.5f, my = (ay + by) * 0.5f;
            for (int j = 0; j < steps; ++j)
                for (int i = 0; i < steps; ++i) {
                    const float px = ax + (bx - ax) * (float(i) + 0.5f) / float(steps), py = ay + (by - ay) * (float(j) + 0.5f) / float(steps);
                    const float far = (px - mx) * (px - mx) + (py - my) * (py - my);
                    if (dialogs.covers(px, py) || (best >= 0.0f && far >= best)) continue;
                    const std::uint32_t hit = game.mission_unit_at(px, py, in.view_w, in.view_h);
                    if (hit == unit) {
                        best = far;
                        x = px;
                        y = py;
                    } else if (hit != sim::kNoTarget) {
                        ++others[script.unit_type(script.unit_handle(hit))];
                    }
                }
            return best >= 0.0f;
        };
        x0 = std::max(x0, 0.0f);
        y0 = std::max(y0, 0.0f);
        x1 = std::min(x1, w);
        y1 = std::min(y1, h);
        if (x1 > x0 && y1 > y0 && search(x0, y0, x1, y1, 16)) return true;
        const std::map<std::string, int> near = others;
        if (search(0.0f, 0.0f, w, h, 40)) return true;
        int most = 0;
        for (const auto& [name, times] : near)
            if (times > most) {
                most = times;
                over = name;
            }
        return false;
    };
    const RoomWalkMove move = room_walk_->step(script, game.world(), hand);
    if (!move.active) return;
    in.mouse_x = move.x;
    in.mouse_y = move.y;
    in.mouse_dx = in.mouse_dy = in.wheel = 0.0f;
    in.left_down = move.down;
    in.left_pressed = move.pressed;
    in.left_released = move.released;
    in.right_down = in.right_pressed = in.right_released = false;
    in.quit = move.escape;
    in.key_tokens.clear();
}

}
