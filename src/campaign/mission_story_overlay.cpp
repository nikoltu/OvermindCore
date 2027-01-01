#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <string>

#include "omc/campaign/mission_script.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

namespace {

constexpr int kColorBackground = -2;
constexpr int kTimeDuration = 0, kTimeFadeOut = 1, kTimeFadeDuration = 2;

DialogColor color_of(std::int64_t v) {
    auto part = [&](int shift) { return std::uint8_t(((v >> shift) & 0x3fff) * 255 / 10000); };
    return {part(42), part(28), part(14), true};
}

DialogAnchor anchor_at(std::int64_t v) {
    return v >= 0 && v <= std::int64_t(DialogAnchor::BottomRight) ? DialogAnchor(v) : DialogAnchor::TopLeft;
}

DialogItemType hookup_type(std::int64_t v) {
    if (!native_switch("OMC_DIALOG_HOOKUP_KIND_OLD")) return dialog_item_type(v);
    return v == 2 ? DialogItemType::Image : v == 3 ? DialogItemType::Button : v == 4 ? DialogItemType::CheckBox : DialogItemType::Label;
}

std::int64_t ticks_of(double seconds) { return std::max<std::int64_t>(0, std::int64_t(std::llround(seconds * sim::World::kTicksPerSecond))); }

struct Binder {
    script::Vm& vm;
    void operator()(const std::string& name, script::NativeFn fn) const {
        if (!vm.bound(name)) vm.bind_since(script::kRunVersion, name, std::move(fn));
    }
};

std::int32_t id_of(const NativeCall& c, int i) { return std::int32_t(c.i(i)); }

PlayerMask mask_of(script::Vm& vm, const NativeCall& c, int i) {
    PlayerMask m = 0;
    if (const auto* g = vm.as<script::PlayerGroupObj>(c.i(i)))
        for (const auto p : g->players) m |= player_bit(int(p));
    return m;
}

TagPoint point_of(script::Vm& vm, const NativeCall& c, int i, double height) {
    TagPoint out;
    if (const script::PointObj* p = vm.as<script::PointObj>(c.i(i))) {
        out.x = sim::Fixed::from_double(p->x);
        out.y = sim::Fixed::from_double(p->y);
    }
    out.z = sim::Fixed::from_double(height);
    return out;
}

bool unit_of(const sim::World& world, const NativeCall& c, int i, std::uint32_t& out) {
    const std::int64_t handle = c.i(i);
    if (handle < 1 || handle > std::int64_t(world.units().size())) return false;
    out = std::uint32_t(handle - 1);
    return true;
}

}

bool MissionScript::film_in_portrait(std::int32_t portrait) {
    const Portrait* p = portraits_->portrait(portrait);
    if (!p || p->full_screen || !(p->visible & people()) || ending_.left || native_switch("OMC_PORTRAIT_FILM_OLD") || native_switch("OMC_LINE_FACE_OLD")) return false;
    portraits_->set_film(portrait, ending_.film, false, rt_.vm().now());
    ending_.film.clear();
    return true;
}

void MissionScript::seat_lines() {
    for (auto it = marks_.lines.begin(); it != marks_.lines.end();) {
        auto& [index, seat] = *it;
        if (index < 0 || index >= std::int64_t(transmissions_.size()) || transmissions_[std::size_t(index)].end_tick <= rt_.vm().now()) {
            const std::int32_t portrait = seat.portrait;
            it = marks_.lines.erase(it);
            const Portrait* p = portraits_->portrait(portrait);
            const bool more = std::any_of(marks_.lines.begin(), marks_.lines.end(), [&](const auto& l) {
                return l.second.portrait == portrait && l.first < std::int64_t(transmissions_.size()) && transmissions_[std::size_t(l.first)].end_tick > rt_.vm().now();
            });
            if (p && !more && p->source == PortraitSource::Film) portraits_->set_model(portrait, std::string(p->model), rt_.vm().now());
            continue;
        }
        transmissions_[std::size_t(index)].portrait.placed = true;
        const Portrait* p = portraits_->portrait(seat.portrait);
        seat.seen = seat.seen || (p && (p->visible & people()) && (p->source == PortraitSource::Film || !p->model.empty()));
        ++it;
    }
}

SpeakerRef MissionScript::window_face(std::size_t line) const {
    SpeakerRef face = transmissions_[line].portrait;
    if (!face.placed) return face;
    const auto seat = marks_.lines.find(std::int64_t(line));
    if (seat == marks_.lines.end() || seat->second.seen || !console_shown(*this, rt_.vm().now())) return {};
    const Portrait* p = portraits_->portrait(seat->second.portrait);
    if (p && !face.found()) face.model = p->model;
    return face;
}

void MissionScript::step_story_overlay() {
    const std::int64_t tick = rt_.vm().now();
    tags_.advance(tick);
    seat_lines();
    if (!marks_.scene.portrait_waits.open.empty()) step_portrait_waits();
    if (portraits_->portraits().empty()) return;
    std::vector<PortraitTalk> talks = talks_of(*this);
    if (const std::optional<PortraitTalk> line = spoken_line(); line && speaker_seated(line->speaker)) talks.push_back({line->speaker, {}, {}, line->start_tick, line->sound});
    portraits_->advance(tick, talks);
    PortraitEvent done;
    while (portraits_->next_event(done)) {
    }
}

bool MissionScript::tell_portrait(const std::string& actor, const std::string& msg) {
    if (actor.rfind(kPortraitActor, 0) != 0) return false;
    const std::int32_t id = std::int32_t(std::atoi(actor.c_str() + kPortraitActor.size()));
    std::string plain;
    for (const char ch : msg)
        if (ch != '{' && ch != '}') plain += ch;
    std::istringstream in(plain);
    std::vector<std::string> words;
    for (std::string w; in >> w;) words.push_back(w);
    const std::string verb = words.empty() ? std::string() : words[0];
    const std::int64_t tick = rt_.vm().now();
    bool taken = !native_switch("OMC_PORTRAIT_CLIPS_OLD") && portraits_->clip_message(id, msg, tick);
    if (taken) return true;
    if (verb.rfind("Texture", 0) == 0) {
        taken = !native_switch("OMC_PORTRAIT_SCREEN_OLD") && tell_film(-std::int64_t(id), msg);
    } else if (verb == "AnimPlay" && words.size() > 2) {
        std::string props;
        bool forever = false;
        for (std::size_t k = 2; k < words.size(); ++k) {
            forever = forever || words[k] == "PlayForever";
            if (words[k] == "PlayForever" || words[k] == "NonLooping" || words[k] == "FullMatch" || words[k] == "IGNORE") break;
            if (std::isdigit(static_cast<unsigned char>(words[k][0]))) break;
            props += (props.empty() ? "" : " ") + words[k];
        }
        taken = portraits_->play(id, props, forever, tick);
    } else if (verb == "AnimClear" || verb == "AnimBracketStop") {
        const Portrait* p = portraits_->portrait(id);
        taken = p && portraits_->play(id, p->idle, true, tick);
    } else if (verb == "ModelSwap" && words.size() > 1) {
        taken = portraits_->set_model(id, words[1], tick);
    } else if (verb == "SetOpacity" && words.size() > 1) {
        const double part = std::clamp(std::atof(words[1].c_str()), 0.0, 1.0);
        taken = portraits_->set_transparency(id, std::int32_t(std::lround((1.0 - part) * 100.0)));
    } else if (verb == "SetTintColor" && words.size() > 1) {
        int r = 255, g = 255, b = 255;
        if (std::sscanf(words[1].c_str(), "%d,%d,%d", &r, &g, &b) == 3) {
            const auto part = [](int v) { return std::uint8_t(std::clamp(v, 0, 255)); };
            taken = portraits_->set_tint(id, {part(r), part(g), part(b), true});
        }
    }
    if (!taken) rt_.log("portrait_message_dropped", std::to_string(id) + " " + msg);
    return true;
}

void MissionScript::bind_story_overlay() {
    const char* old = std::getenv("OMC_STORY_OVERLAY_OLD");
    if (old && *old && *old != '0') return;
    portraits_->set_instant_load(true);
    bind_story_tags();
    bind_story_portraits();
    bind_story_controls();
}

void MissionScript::bind_story_tags() {
    const Binder bind{rt_.vm()};
    bind("TextTagCreate", [this](NativeCall& c) {
        const std::int64_t tick = rt_.vm().now();
        const std::int32_t id = tags_.create_at(c.s(0), std::int32_t(c.i(1)), point_of(rt_.vm(), c, 2, c.f(3)), mask_of(rt_.vm(), c, 6), tick);
        if (!c.b(4)) tags_.set_visible(id, mask_of(rt_.vm(), c, 6), false);
        return Value::of_int(id);
    });
    bind("TextTagLastCreated", [this](NativeCall&) { return Value::of_int(tags_.last()); });
    bind("TextTagDestroy", [this](NativeCall& c) {
        tags_.destroy(id_of(c, 0));
        return Value{};
    });
    bind("TextTagSetText", [this](NativeCall& c) {
        tags_.set_text(id_of(c, 0), c.s(1));
        return Value{};
    });
    bind("TextTagSetFontSize", [this](NativeCall& c) {
        tags_.set_size(id_of(c, 0), std::int32_t(c.i(1)));
        return Value{};
    });
    bind("TextTagSetPosition", [this](NativeCall& c) {
        tags_.attach_point(id_of(c, 0), point_of(rt_.vm(), c, 1, c.f(2)));
        return Value{};
    });
    bind("TextTagAttachToUnit", [this](NativeCall& c) {
        std::uint32_t u = 0;
        if (unit_of(world_, c, 1, u)) {
            tags_.attach_unit(id_of(c, 0), u);
            tags_.set_height(id_of(c, 0), sim::Fixed::from_double(c.f(2)));
        }
        return Value{};
    });
    bind("TextTagAttachToUnitPoint", [this](NativeCall& c) {
        std::uint32_t u = 0;
        if (unit_of(world_, c, 1, u)) {
            tags_.attach_unit(id_of(c, 0), u, c.s(2));
            tags_.set_offset(id_of(c, 0), std::int32_t(c.i(3)), std::int32_t(c.i(4)));
        }
        return Value{};
    });
    bind("TextTagShowBackground", [this](NativeCall& c) {
        tags_.set_background_shown(id_of(c, 0), c.b(1));
        return Value{};
    });
    bind("TextTagSetBackgroundImage", [this](NativeCall& c) {
        const TextTag* t = tags_.tag(id_of(c, 0));
        if (!t) return Value{};
        DialogImage image = t->background;
        image.ref = c.s(1);
        image.tiled = c.b(2);
        tags_.set_background(t->id, image, t->background_color);
        return Value{};
    });
    bind("TextTagShow", [this](NativeCall& c) {
        tags_.set_visible(id_of(c, 0), mask_of(rt_.vm(), c, 1), c.b(2));
        return Value{};
    });
    bind("TextTagVisible", [this](NativeCall& c) {
        const TextTag* t = tags_.tag(id_of(c, 0));
        return Value::of_bool(t && (t->visible & player_bit(int(c.i(1)))));
    });
    bind("TextTagSetColor", [this](NativeCall& c) {
        const TextTag* t = tags_.tag(id_of(c, 0));
        if (!t) return Value{};
        if (c.i(1) == kColorBackground) tags_.set_background(t->id, t->background, color_of(c.i(2)));
        else tags_.set_color(t->id, color_of(c.i(2)));
        return Value{};
    });
    bind("TextTagPause", [this](NativeCall& c) {
        if (!native_switch("OMC_TAG_PAUSE_OLD")) tags_.pause(id_of(c, 0), c.b(1), rt_.vm().now());
        return Value{};
    });
    bind("TextTagSetBackgroundBorderSize", [this](NativeCall& c) {
        if (!native_switch("OMC_TAG_BORDER_OLD")) tags_.set_border(id_of(c, 0), std::int32_t(c.i(1)), std::int32_t(c.i(2)));
        return Value{};
    });
    bind("TextTagSetTime", [this](NativeCall& c) {
        const std::int64_t tick = rt_.vm().now(), ticks = ticks_of(c.f(2));
        if (c.i(1) == kTimeDuration) tags_.set_life(id_of(c, 0), ticks, tick);
        else if (c.i(1) == kTimeFadeOut) tags_.fade_out(id_of(c, 0), ticks, tick);
        else if (c.i(1) == kTimeFadeDuration) tags_.set_fade(id_of(c, 0), ticks);
        return Value{};
    });
}

void MissionScript::bind_story_portraits() {
    const Binder bind{rt_.vm()};
    bind("PortraitCreate", [this](NativeCall& c) {
        const std::int64_t tick = rt_.vm().now();
        const std::int32_t id = portraits_->create_model(c.s(5), anchor_at(c.i(2)), std::int32_t(c.i(0)), std::int32_t(c.i(1)), std::int32_t(c.i(3)),
                                                        std::int32_t(c.i(4)), tick);
        portraits_->set_camera(id, c.s(6));
        if (!c.s(7).empty()) portraits_->play(id, c.s(7), true, tick);
        portraits_->set_visible(id, player_bit(1), c.b(8));
        return Value::of_int(id);
    });
    bind("PortraitLastCreated", [this](NativeCall&) { return Value::of_int(portraits_->last()); });
    bind("PortraitDestroy", [this](NativeCall& c) {
        if (portraits_->destroy(id_of(c, 0))) room_.forget_films(-std::int64_t(id_of(c, 0)));
        return Value{};
    });
    bind("PortraitDestroyAll", [this](NativeCall&) {
        for (const auto& entry : portraits_->portraits()) room_.forget_films(-std::int64_t(entry.first));
        portraits_->destroy_all();
        return Value{};
    });
    bind("PortraitSetModel", [this](NativeCall& c) {
        if (!panel_portrait_model(c.i(0), c.s(1))) portraits_->set_model(id_of(c, 0), c.s(1), rt_.vm().now());
        return Value{};
    });
    bind("PortraitSetModelAnim", [this](NativeCall& c) {
        const std::int64_t tick = rt_.vm().now();
        if (panel_portrait_model(c.i(0), c.s(1))) return Value{};
        portraits_->set_model(id_of(c, 0), c.s(1), tick);
        portraits_->play(id_of(c, 0), c.s(2), true, tick);
        return Value{};
    });
    bind("PortraitSetAnim", [this](NativeCall& c) {
        portraits_->play(id_of(c, 0), c.s(1), true, rt_.vm().now());
        return Value{};
    });
    bind("PortraitSetCamera", [this](NativeCall& c) {
        portraits_->set_camera(id_of(c, 0), c.s(1));
        return Value{};
    });
    bind("PortraitSetSize", [this](NativeCall& c) {
        portraits_->set_size(id_of(c, 0), std::int32_t(c.i(1)), std::int32_t(c.i(2)));
        return Value{};
    });
    bind("PortraitSetPosition", [this](NativeCall& c) {
        portraits_->set_place(id_of(c, 0), anchor_at(c.i(1)), std::int32_t(c.i(2)), std::int32_t(c.i(3)));
        return Value{};
    });
    bind("PortraitSetFullscreen", [this](NativeCall& c) {
        portraits_->set_full_screen(id_of(c, 0), c.b(1));
        return Value{};
    });
    bind("PortraitSetVisible", [this](NativeCall& c) {
        portraits_->appear(id_of(c, 0), mask_of(rt_.vm(), c, 1), c.b(2), rt_.vm().now());
        return Value{};
    });
    bind("PortraitVisible", [this](NativeCall& c) {
        const Portrait* p = portraits_->portrait(id_of(c, 0));
        return Value::of_bool(p && (p->visible & player_bit(int(c.i(1)))));
    });
    bind("PortraitSetBorderVisible", [this](NativeCall& c) {
        portraits_->set_border_shown(id_of(c, 0), c.b(1));
        return Value{};
    });
    bind("PortraitSetBorderTexture", [this](NativeCall& c) {
        DialogImage image;
        image.ref = c.s(1);
        portraits_->set_border(id_of(c, 0), image);
        return Value{};
    });
    bind("PortraitSetBackgroundVisible", [this](NativeCall& c) {
        portraits_->set_background_shown(id_of(c, 0), c.b(1));
        return Value{};
    });
    bind("PortraitSetChannel", [this](NativeCall& c) {
        portraits_->set_channel(id_of(c, 0), std::int32_t(c.i(1)));
        return Value{};
    });
    bind("PortraitSetOffscreen", [this](NativeCall& c) {
        portraits_->set_offscreen(id_of(c, 0), c.b(1) && !native_switch("OMC_SURFACE_FILMS_OLD"));
        return Value{};
    });
    bind("PortraitSetTintColor", [this](NativeCall& c) {
        if (!panel_portrait_tint(c.i(0), color_of(c.i(1)))) portraits_->set_tint(id_of(c, 0), color_of(c.i(1)));
        return Value{};
    });
    if (!native_switch("OMC_PORTRAIT_LIGHT_OLD"))
        bind("PortraitSetLight", [this](NativeCall& c) {
            const bool panels = !native_switch("OMC_PANEL_LIGHT_OLD");
            if (panels && c.i(0) == kGamePortrait) marks_.scene.game_light = c.s(1);
            else if (panels && c.i(0) == kPlanetPortrait) marks_.scene.planet_light = c.s(1);
            else portraits_->set_light(id_of(c, 0), c.s(1));
            return Value{};
        });
    bind("PortraitSetMuted", [this](NativeCall& c) {
        portraits_->set_muted(id_of(c, 0), c.b(1));
        return Value{};
    });
}

void MissionScript::bind_story_controls() {
    const Binder bind{rt_.vm()};
    bind("PortraitWaitForLoad", [this](NativeCall& c) {
        if (!native_switch("OMC_PORTRAIT_LOAD_WAIT_OLD")) wait_for_portrait(c);
        return Value{};
    });

    bind("PortraitUseTransition", [this](NativeCall& c) {
        if (!native_switch("OMC_PORTRAIT_TURN_OLD")) portraits_->set_turns(id_of(c, 0), c.b(1));
        return Value{};
    });
    bind("PortraitForceTransition", [this](NativeCall& c) {
        if (!native_switch("OMC_PORTRAIT_TURN_OLD") && c.b(1)) portraits_->turn(id_of(c, 0), rt_.vm().now());
        return Value{};
    });
    bind("PortraitSetPaused", [this](NativeCall& c) {
        if (!native_switch("OMC_PORTRAIT_PAUSE_OLD")) portraits_->set_paused(id_of(c, 0), c.b(1), rt_.vm().now());
        return Value{};
    });
    bind("UnitSetCursor", [this](NativeCall& c) {
        std::uint32_t u = 0;
        if (unit_of(world_, c, 0, u)) unit_cursors_[u] = c.s(1);
        return Value{};
    });
    bind("UIClearMessages", [this](NativeCall& c) {
        const std::int64_t area = c.i(1);
        if (!native_switch("OMC_MESSAGE_AREAS_OLD")) {
            const PlayerMask players = mask_of(rt_.vm(), c, 0);
            for (ScriptAlert& a : natives_.alerts)
                if (const MessageArea* m = marks_.message(a.seq); m && (players & player_bit(a.player)) && (area == kAreaAll || area == m->area)) a.cleared = true;
            if (!(players & people())) return Value{};
        }
        if (area == kAreaAll || area == kAreaSubtitle || area == kAreaCinematic)
            for (Transmission& t : transmissions_) t.text.clear();
        return Value{};
    });
    bind("DialogControlHookup", traced_dialog_call("DialogControlHookup", [this](NativeCall& c) {
        const std::int32_t under = std::int32_t(c.i(0));
        const bool part = dialogs_.item(under) && !native_switch("OMC_DIALOG_TEMPLATE_OLD");
        const std::int32_t id = part ? dialogs_.create_part(under, hookup_type(c.i(1)), c.s(2)) : dialogs_.create_item(under, hookup_type(c.i(1)));
        hookups_[c.s(2)] = id;
        return Value::of_int(id);
    }));
    bind("DialogControlHookupStandard", traced_dialog_call("DialogControlHookupStandard", [this](NativeCall& c) {
        const std::string name = c.s(1);
        const auto it = hookups_.find(name);
        if (it != hookups_.end() && dialogs_.item(it->second)) return Value::of_int(it->second);
        if (!dialogs_.dialog(hookup_dialog_)) hookup_dialog_ = dialogs_.create_dialog(0, 0, DialogAnchor::TopLeft, 0, 0);
        const std::int32_t id = dialogs_.create_item(hookup_dialog_, hookup_type(c.i(0)));
        hookups_[name] = id;
        return Value::of_int(id);
    }));
}

}
