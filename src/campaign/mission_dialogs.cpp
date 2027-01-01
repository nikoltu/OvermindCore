#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <map>
#include <string>
#include <utility>

#include "omc/campaign/mission_natives_state.hpp"
#include "omc/campaign/mission_script.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

namespace {

constexpr int kPropText = 1, kPropStyle = 3, kPropImage = 4, kPropImageType = 5, kPropTooltip = 11, kPropVisible = 12,
              kPropEnabled = 13, kPropWidth = 14, kPropHeight = 15, kPropHoverImage = 31, kPropDesaturated = 37, kPropAlpha = 59;

DialogAnchor anchor_of(std::int64_t v) {
    return v >= 0 && v <= std::int64_t(DialogAnchor::BottomRight) ? DialogAnchor(v) : DialogAnchor::TopLeft;
}

DialogImageShape shape_of(std::int64_t v) {
    switch (v) {
    case 2: return DialogImageShape::Border;
    case 3: return native_switch("OMC_DIALOG_BUTTON_OLD") ? DialogImageShape::EndCap : DialogImageShape::Across;
    case 4: return DialogImageShape::EndCap;
    case 5: return DialogImageShape::NineSlice;
    default: return DialogImageShape::Stretch;
    }
}

std::int32_t whole(const NativeCall& c, int i) { return std::int32_t(c.i(i)); }

template <typename T, typename Change>
void change_for(const PerPlayer<T>& now, PlayerMask players, const Change& change) {
    if (now.own().empty() || native_switch("OMC_DIALOG_PART_OLD")) return change(players, now.of(0));
    for (int p = 0; p < kPlayers; ++p)
        if (players & player_bit(p)) change(player_bit(p), T(now.of(p)));
}

DialogColor color_value(std::int64_t v) {
    const auto part = [v](int shift) { return std::uint8_t(((v >> shift) & 0x3fff) * 255 / 10000); };
    return {part(42), part(28), part(14), true};
}

}

script::NativeFn traced_dialog_call(const char* name, script::NativeFn fn) {
    if (!native_switch("OMC_DIALOG_CALL_TRACE")) return fn;
    return [name = std::string(name), fn = std::move(fn), told = std::map<std::string, bool>()](NativeCall& c) mutable {
        const bool words = name == "DialogControlSetPropertyAsText" || name == "DialogControlAddItem";
        std::string line = name;
        for (int k = 0; k < c.argc; ++k) line += " " + (!c.args[k].s ? std::to_string(c.i(k)) : words ? "(text)" : "\"" + c.s(k) + "\"");
        const Value out = fn(c);
        line += " -> " + std::to_string(out.i);
        if (!std::exchange(told[line], true)) std::fprintf(stderr, "[dialog call] %s\n", line.c_str());
        return out;
    };
}

void MissionScript::step_dialogs() {
    step_story_overlay();
    dialogs_.begin_tick();
    DialogEvent e;
    while (dialogs_.next_event(e)) {
        if (custom_dialog_pressed(e)) continue;
        int type = -1;
        switch (e.type) {
        case DialogEventType::Clicked: type = 0; break;
        case DialogEventType::Checked: type = 1; break;
        case DialogEventType::ValueChanged: type = 2; break;
        case DialogEventType::SelectionChanged: type = 3; break;
        case DialogEventType::TextChanged: type = 5; break;
        case DialogEventType::MouseEntered: type = 6; break;
        case DialogEventType::MouseLeft: type = 7; break;
        }
        script::EventContext ev;
        ev.player = e.player;
        ev.target = e.item;
        ev.property = type;
        rt_.fire(
            "DialogControl",
            [this, &e, type](const script::EventReg& r) {
                if (r.args.size() < 4) return true;
                if (new_events() && !any_player(r.args[1].i) && r.args[1].i != e.player) return false;
                return (r.args[2].i == 0 || r.args[2].i == e.item) && (r.args[3].i < 0 || r.args[3].i == type);
            },
            ev);
    }
}

void MissionScript::dialog_input(const DialogInput& in) { dialogs_.submit(in); }

void MissionScript::bind_story_dialogs() {
    const char* old = std::getenv("OMC_STORY_DIALOGS_OLD");
    if (old && *old && *old != '0') return;
    script::Vm& vm = rt_.vm();
    auto bind = [&](const char* name, script::NativeFn fn) {
        if (!vm.bound(name)) vm.bind_since(script::kRunVersion, name, traced_dialog_call(name, std::move(fn)));
    };
    auto mask = [this](const NativeCall& c, int i) {
        PlayerMask m = 0;
        if (const auto* g = rt_.vm().as<script::PlayerGroupObj>(c.i(i)))
            for (const auto p : g->players) m |= player_bit(int(p));
        return m;
    };
    auto id = [](std::int32_t v) { return Value::of_int(v); };

    bind("DialogCreate", [this, id](NativeCall& c) {
        return id(dialogs_.create_dialog(whole(c, 0), whole(c, 1), anchor_of(c.i(2)), whole(c, 3), whole(c, 4)));
    });
    bind("DialogLastCreated", [this, id](NativeCall&) { return id(dialogs_.last_dialog()); });
    bind("DialogDestroy", [this](NativeCall& c) {
        dialogs_.destroy_dialog(whole(c, 0));
        return Value{};
    });
    bind("DialogDestroyAll", [this](NativeCall&) {
        dialogs_.destroy_all();
        return Value{};
    });
    bind("DialogSetVisible", [this, mask](NativeCall& c) {
        dialogs_.set_dialog_visible(whole(c, 0), mask(c, 1), c.b(2));
        return Value{};
    });
    bind("DialogIsVisible", [this](NativeCall& c) {
        const Dialog* d = dialogs_.dialog(whole(c, 0));
        return Value::of_bool(d && d->visible.of(int(c.i(1))));
    });
    bind("DialogSetTransparency", [this](NativeCall& c) {
        dialogs_.set_dialog_transparency(whole(c, 0), kAllPlayers, std::int32_t(c.f(1)));
        return Value{};
    });
    bind("DialogSetImage", [this](NativeCall& c) {
        DialogImage image;
        image.ref = c.s(1);
        dialogs_.set_dialog_image(whole(c, 0), kAllPlayers, image);
        return Value{};
    });
    bind("DialogSetImageVisible", [this](NativeCall& c) {
        dialogs_.set_dialog_image_visible(whole(c, 0), kAllPlayers, c.b(1));
        return Value{};
    });
    bind("DialogSetSize", [this](NativeCall& c) {
        dialogs_.set_dialog_size(whole(c, 0), kAllPlayers, whole(c, 1), whole(c, 2));
        return Value{};
    });
    bind("DialogSetPosition", [this](NativeCall& c) {
        dialogs_.set_dialog_place(whole(c, 0), kAllPlayers, anchor_of(c.i(1)), whole(c, 2), whole(c, 3));
        return Value{};
    });
    bind("DialogSetFullscreen", [this](NativeCall& c) {
        dialogs_.set_dialog_full_screen(whole(c, 0), kAllPlayers, c.b(1));
        return Value{};
    });
    bind("DialogSetSubtitlePositionOverride", [this](NativeCall& c) {
        subtitle_dialog_ = whole(c, 0);
        return Value{};
    });
    bind("DialogClearSubtitlePositionOverride", [this](NativeCall&) {
        subtitle_dialog_ = 0;
        return Value{};
    });
    bind("DialogControlCreate", [this, id](NativeCall& c) { return id(dialogs_.create_item(whole(c, 0), dialog_item_type(c.i(1)))); });
    bind("DialogControlCreateFromTemplate", [this, id](NativeCall& c) {
        const std::string look = native_switch("OMC_DIALOG_TEMPLATE_OLD") ? std::string() : c.s(2);
        if (look.empty()) note_unsupported("look of the dialog control template " + c.s(2));
        return id(dialogs_.create_item(whole(c, 0), dialog_item_type(c.i(1)), look));
    });
    bind("DialogControlHookup", [](NativeCall&) { return Value::of_int(0); });
    bind("DialogControlHookupStandard", [](NativeCall&) { return Value::of_int(0); });
    bind("DialogControlLastCreated", [this, id](NativeCall&) { return id(dialogs_.last_item()); });
    bind("DialogControlDestroy", [this](NativeCall& c) {
        dialogs_.destroy_item(whole(c, 0));
        return Value{};
    });
    bind("DialogControlSetSize", [this, mask](NativeCall& c) {
        dialogs_.set_size(whole(c, 0), mask(c, 1), whole(c, 2), whole(c, 3));
        return Value{};
    });
    bind("DialogControlSetPosition", [this, mask](NativeCall& c) {
        dialogs_.set_place(whole(c, 0), mask(c, 1), anchor_of(c.i(2)), whole(c, 3), whole(c, 4));
        return Value{};
    });
    bind("DialogControlSetPositionRelative", [this, mask](NativeCall& c) {
        dialogs_.set_place_beside(whole(c, 0), mask(c, 1), anchor_of(c.i(2)), whole(c, 3), anchor_of(c.i(4)), whole(c, 5), whole(c, 6));
        return Value{};
    });
    bind("DialogControlSetFullDialog", [this, mask](NativeCall& c) {
        const DialogItem* i = dialogs_.item(whole(c, 0));
        const Dialog* d = i ? dialogs_.dialog(i->dialog) : nullptr;
        if (d && c.b(2)) {
            const DialogSize s = d->size.of(0);
            dialogs_.set_size(whole(c, 0), mask(c, 1), s.w, s.h);
            dialogs_.set_place(whole(c, 0), mask(c, 1), DialogAnchor::Center, 0, 0);
            dialogs_.set_full(whole(c, 0), mask(c, 1), !native_switch("OMC_DIALOG_FULL_OLD"));
        } else if (i) {
            dialogs_.set_full(i->id, mask(c, 1), false);
        }
        return Value{};
    });
    bind("DialogControlSetVisible", [this, mask](NativeCall& c) {
        dialogs_.set_visible(whole(c, 0), mask(c, 1), c.b(2));
        return Value{};
    });
    bind("DialogControlSetEnabled", [this, mask](NativeCall& c) {
        dialogs_.set_enabled(whole(c, 0), mask(c, 1), c.b(2));
        return Value{};
    });
    bind("DialogControlFadeTransparency", [this, mask](NativeCall& c) {
        const std::int64_t ticks = native_switch("OMC_DIALOG_FADE_OLD") ? 0 : std::int64_t(c.f(2) * double(script::Vm::kTicksPerSecond) + 0.5);
        dialogs_.fade_transparency(whole(c, 0), mask(c, 1), std::int32_t(c.f(3)), rt_.vm().now(), ticks);
        return Value{};
    });
    const auto known = [this](const NativeCall& c, std::initializer_list<int> properties) {
        if (std::find(properties.begin(), properties.end(), int(c.i(1))) == properties.end())
            note_unsupported("dialog control property " + std::to_string(c.i(1)));
    };
    bind("DialogControlSetPropertyAsText", [this, mask, known](NativeCall& c) {
        if (c.i(1) == script_const("c_triggerControlPropertyEditText", -1) && !native_switch("OMC_DIALOG_CHECKED_OLD")) {
            dialogs_.set_text(whole(c, 0), mask(c, 2), c.s(3));
            return Value{};
        }
        known(c, {kPropText, kPropTooltip});
        if (c.i(1) == kPropText) dialogs_.set_text(whole(c, 0), mask(c, 2), c.s(3));
        else if (c.i(1) == kPropTooltip) dialogs_.set_tooltip(whole(c, 0), mask(c, 2), c.s(3));
        else note_unsupported("dialog text property " + std::to_string(c.i(1)));
        return Value{};
    });
    bind("DialogControlSetPropertyAsString", [this, mask, known](NativeCall& c) {
        known(c, {kPropImage, kPropHoverImage, kPropStyle});
        DialogImage image;
        image.ref = c.s(3);
        const DialogItem* i = dialogs_.item(whole(c, 0));
        if (i && c.i(1) == kPropImage) {
            change_for(i->image, mask(c, 2), [&](PlayerMask p, const DialogImage& now) {
                dialogs_.set_image(whole(c, 0), p, {image.ref, now.shape, now.tiled});
            });
        }
        if (c.i(1) == kPropHoverImage) dialogs_.set_hover_image(whole(c, 0), mask(c, 2), image);
        if (c.i(1) == kPropStyle) dialogs_.set_style(whole(c, 0), mask(c, 2), c.s(3));
        if (c.i(1) != kPropImage && c.i(1) != kPropHoverImage && c.i(1) != kPropStyle) note_unsupported("dialog string property " + std::to_string(c.i(1)));
        return Value{};
    });
    bind("DialogControlSetPropertyAsInt", [this, mask, known](NativeCall& c) {
        known(c, {kPropImageType, kPropWidth, kPropHeight, kPropAlpha});
        const DialogItem* i = dialogs_.item(whole(c, 0));
        if (!i) return Value{};
        const std::int32_t v = whole(c, 3);
        const PlayerMask m = mask(c, 2);
        if (c.i(1) == kPropImageType) {
            change_for(i->image, m, [&](PlayerMask p, const DialogImage& now) { dialogs_.set_image(i->id, p, {now.ref, shape_of(v), now.tiled}); });
        }
        if (c.i(1) == kPropWidth) change_for(i->size, m, [&](PlayerMask p, const DialogSize& now) { dialogs_.set_size(i->id, p, v, now.h); });
        if (c.i(1) == kPropHeight) change_for(i->size, m, [&](PlayerMask p, const DialogSize& now) { dialogs_.set_size(i->id, p, now.w, v); });
        if (c.i(1) == kPropAlpha) dialogs_.set_transparency(i->id, m, 100 - std::clamp(v, 0, 255) * 100 / 255);
        if (c.i(1) != kPropImageType && c.i(1) != kPropWidth && c.i(1) != kPropHeight && c.i(1) != kPropAlpha)
            note_unsupported("dialog whole number property " + std::to_string(c.i(1)));
        return Value{};
    });
    bind("DialogControlSetPropertyAsBool", [this, mask, known](NativeCall& c) {
        if (c.i(1) == script_const("c_triggerControlPropertyChecked", -1) && !native_switch("OMC_DIALOG_CHECKED_OLD")) {
            dialogs_.set_checked(whole(c, 0), mask(c, 2), c.b(3));
            return Value{};
        }
        known(c, {kPropVisible, kPropEnabled, kPropDesaturated});
        if (c.i(1) == kPropVisible) dialogs_.set_visible(whole(c, 0), mask(c, 2), c.b(3));
        if (c.i(1) == kPropEnabled) dialogs_.set_enabled(whole(c, 0), mask(c, 2), c.b(3));
        if (c.i(1) == kPropDesaturated) dialogs_.set_desaturated(whole(c, 0), mask(c, 2), c.b(3));
        if (c.i(1) != kPropVisible && c.i(1) != kPropEnabled && c.i(1) != kPropDesaturated)
            note_unsupported("dialog switch property " + std::to_string(c.i(1)));
        return Value{};
    });
    bind_room("DialogControlSetPropertyAsColor", traced_dialog_call("DialogControlSetPropertyAsColor", [this, mask](NativeCall& c) {
        if (c.i(1) == script_const("c_triggerControlPropertyColor", -1)) dialogs_.set_color(whole(c, 0), mask(c, 2), color_value(c.i(3)));
        else note_unsupported("dialog color property " + std::to_string(c.i(1)));
        return Value{};
    }));
    bind_room("DialogControlSetPropertyAsFixed", traced_dialog_call("DialogControlSetPropertyAsFixed", [this, mask](NativeCall& c) {
        const std::int64_t property = c.i(1);
        const PlayerMask players = mask(c, 2);
        const sim::Fixed v = sim::Fixed::from_raw(whole(c, 3));
        if (property == script_const("c_triggerControlPropertyValue", -1)) {
            dialogs_.set_value(whole(c, 0), players, v);
            return Value{};
        }
        const bool low = property == script_const("c_triggerControlPropertyMinValue", -1);
        if (!low && property != script_const("c_triggerControlPropertyMaxValue", -1)) {
            note_unsupported("dialog number property " + std::to_string(property));
            return Value{};
        }
        for (int p = 0; p < kPlayers; ++p) {
            const DialogItem* i = dialogs_.item(whole(c, 0));
            if (!i || !(players & player_bit(p))) continue;
            DialogRange r = i->range.of(p);
            (low ? r.low : r.high) = v;
            if (r.high < r.low) (low ? r.high : r.low) = v;
            dialogs_.set_range(i->id, player_bit(p), r.low, r.high, r.step);
        }
        return Value{};
    }));
    bind_room("DialogControlGetPropertyAsText", [this](NativeCall& c) {
        const DialogItem* i = dialogs_.item(whole(c, 0));
        if (!i) return Value::of_string("");
        if (c.i(1) == script_const("c_triggerControlPropertyEditText", -1)) return Value::of_string(i->text.of(whole(c, 2)));
        if (c.i(1) == kPropText) return Value::of_string(i->text.of(whole(c, 2)));
        if (c.i(1) == kPropTooltip) return Value::of_string(i->tooltip.of(whole(c, 2)));
        note_unsupported("dialog text property " + std::to_string(c.i(1)));
        return Value::of_string("");
    });
    bind("DialogControlAddItem", [this, mask](NativeCall& c) {
        dialogs_.add_entry(whole(c, 0), mask(c, 1), c.s(2));
        return Value{};
    });
    bind("DialogControlSelectItem", [this, mask](NativeCall& c) {
        dialogs_.select(whole(c, 0), mask(c, 1), whole(c, 2) - 1);
        return Value{};
    });
    bind("DialogControlGetSelectedItem", [this](NativeCall& c) {
        const DialogItem* i = dialogs_.item(whole(c, 0));
        return Value::of_int(i ? i->selected.of(int(c.i(1))) + 1 : 0);
    });
    bind("DialogControlGetWidth", [this](NativeCall& c) {
        const DialogItem* i = dialogs_.item(whole(c, 0));
        return Value::of_int(i ? i->size.of(int(c.i(1))).w : 0);
    });
    bind("DialogControlGetHeight", [this](NativeCall& c) {
        const DialogItem* i = dialogs_.item(whole(c, 0));
        return Value::of_int(i ? i->size.of(int(c.i(1))).h : 0);
    });
    bind("DialogGetWidth", [this](NativeCall& c) {
        const Dialog* d = dialogs_.dialog(whole(c, 0));
        return Value::of_int(d ? d->size.of(0).w : 0);
    });
    bind("DialogGetHeight", [this](NativeCall& c) {
        const Dialog* d = dialogs_.dialog(whole(c, 0));
        return Value::of_int(d ? d->size.of(0).h : 0);
    });
    bind("EventDialogControl", [](NativeCall& c) { return Value::of_int(c.th.ev.target); });
    bind("EventDialogControlEventType", [](NativeCall& c) { return Value::of_int(c.th.ev.property); });
    bind("EventDialogControlMouseButton", [](NativeCall&) { return Value::of_int(1); });
}

}
