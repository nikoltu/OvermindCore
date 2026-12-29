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
constexpr int kAreaAll = 0, kAreaSubtitle = 5, kAreaCinematic = 6;
constexpr int kTimeDuration = 0, kTimeFadeOut = 1, kTimeFadeDuration = 2;

DialogColor color_of(std::int64_t v) {
    auto part = [&](int shift) { return std::uint8_t(((v >> shift) & 0x3fff) * 255 / 10000); };
    return {part(42), part(28), part(14), true};
}

DialogAnchor anchor_at(std::int64_t v) {
    return v >= 0 && v <= std::int64_t(DialogAnchor::BottomRight) ? DialogAnchor(v) : DialogAnchor::TopLeft;
}

DialogItemType hookup_type(std::int64_t v) {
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

void MissionScript::step_story_overlay() {
    const std::int64_t tick = rt_.vm().now();
    tags_.advance(tick);
    if (portraits_->portraits().empty()) return;
    portraits_->advance(tick, talks_of(*this));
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
    bool taken = false;
    if (verb == "AnimPlay" && words.size() > 2) {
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
        portraits_->destroy(id_of(c, 0));
        return Value{};
    });
    bind("PortraitDestroyAll", [this](NativeCall&) {
        portraits_->destroy_all();
        return Value{};
    });
    bind("PortraitSetModel", [this](NativeCall& c) {
        portraits_->set_model(id_of(c, 0), c.s(1), rt_.vm().now());
        return Value{};
    });
    bind("PortraitSetModelAnim", [this](NativeCall& c) {
        const std::int64_t tick = rt_.vm().now();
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
        portraits_->set_visible(id_of(c, 0), mask_of(rt_.vm(), c, 1), c.b(2));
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
        portraits_->set_tint(id_of(c, 0), color_of(c.i(1)));
        return Value{};
    });
    bind("PortraitSetMuted", [this](NativeCall& c) {
        portraits_->set_muted(id_of(c, 0), c.b(1));
        return Value{};
    });
}

void MissionScript::bind_story_controls() {
    const Binder bind{rt_.vm()};
    for (const char* quiet : {"TextTagPause", "TextTagSetBackgroundBorderSize", "PortraitWaitForLoad","PortraitSetPaused", "PortraitUseTransition", "PortraitForceTransition"})
        bind(quiet, [](NativeCall&) { return Value{}; });

    bind("UnitSetCursor", [this](NativeCall& c) {
        std::uint32_t u = 0;
        if (unit_of(world_, c, 0, u)) unit_cursors_[u] = c.s(1);
        return Value{};
    });
    bind("UIClearMessages", [this](NativeCall& c) {
        const std::int64_t area = c.i(1);
        if (area == kAreaAll || area == kAreaSubtitle || area == kAreaCinematic)
            for (Transmission& t : transmissions_) t.text.clear();
        return Value{};
    });
    bind("DialogControlHookup", [this](NativeCall& c) {
        const std::int32_t id = dialogs_.create_item(std::int32_t(c.i(0)), hookup_type(c.i(1)));
        hookups_[c.s(2)] = id;
        return Value::of_int(id);
    });
    bind("DialogControlHookupStandard", [this](NativeCall& c) {
        const std::string name = c.s(1);
        const auto it = hookups_.find(name);
        if (it != hookups_.end() && dialogs_.item(it->second)) return Value::of_int(it->second);
        if (!dialogs_.dialog(hookup_dialog_)) hookup_dialog_ = dialogs_.create_dialog(0, 0, DialogAnchor::TopLeft, 0, 0);
        const std::int32_t id = dialogs_.create_item(hookup_dialog_, hookup_type(c.i(0)));
        hookups_[name] = id;
        return Value::of_int(id);
    });
}

}
