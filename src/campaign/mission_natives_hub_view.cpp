#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "omc/campaign/mission_script.hpp"
#include "omc/data/catalog.hpp"
#include "omc/script/script_math.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

namespace {

constexpr int kCustomQuery = 1;
constexpr int kResultYes = 1, kResultNo = 2;

std::int32_t id32(const NativeCall& c, int i) { return std::int32_t(c.i(i)); }

std::int32_t seen_int(double v) { return std::int32_t(std::lround(v)); }

DialogAnchor anchor_value(std::int64_t v) {
    return v >= 0 && v <= std::int64_t(DialogAnchor::BottomRight) ? DialogAnchor(v) : DialogAnchor::TopLeft;
}

}

PlayerMask MissionScript::players_of(std::int64_t group) const {
    PlayerMask m = 0;
    if (const auto* g = rt_.vm().as<script::PlayerGroupObj>(group))
        for (const auto p : g->players) m |= player_bit(int(p));
    return m;
}

std::string MissionScript::external_or(const std::string& key, const char* otherwise) const {
    const std::string* found = rt_.external(key);
    return found ? *found : std::string(otherwise);
}

std::int32_t MissionScript::add_label(std::int32_t dialog, PlayerMask players, DialogItemType type, DialogAnchor anchor, int x, int y, int w,
                                      int h, const std::string& text) {
    const std::int32_t item = dialogs_.create_item(dialog, type);
    dialogs_.set_size(item, players, w, h);
    dialogs_.set_place(item, players, anchor, x, y);
    dialogs_.set_text(item, players, text);
    return item;
}

void MissionScript::show_custom_dialog(PlayerMask players, int type, const std::string& title, const std::string& text, bool pause) {
    close_custom_dialog();
    CustomDialog& d = hub_.custom_dialog;
    d.paused = pause;
    if (!native_switch("OMC_DIALOG_LOOK_OLD")) {
        constexpr int kWidth = 804, kSide = 60, kTop = 45, kTitle = 36, kLine = 28, kLettersInLine = 62, kButtonW = 341, kButtonH = 75;
        const int words = title.empty() || text.empty() ? 0 : 10 + kLine * (1 + int(text.size()) / kLettersInLine);
        const int height = kTop + kTitle + words + 30 + kButtonH + 50;
        d.dialog = dialogs_.create_dialog(kWidth, height, DialogAnchor::Center, 0, 0);
        const auto line = [&](int y, int h, const std::string& said, const char* style) {
            dialogs_.set_style(add_label(d.dialog, players, DialogItemType::Label, DialogAnchor::Top, 0, y, kWidth - 2 * kSide, h, said), players, style);
        };
        line(kTop, kTitle, title.empty() ? text : title, "StandardDialogTitle_Terr");
        if (words) line(kTop + kTitle + 10, words - 10, text, "StandardDialogMessage_Terr");
        const auto button = [&](DialogAnchor anchor, int x, const std::string& said) {
            const std::int32_t id = add_label(d.dialog, players, DialogItemType::Button, anchor, x, 50, kButtonW, kButtonH, said);
            dialogs_.set_style(id, players, "StandardButton");
            return id;
        };
        if (type == kCustomQuery) {
            d.yes = button(DialogAnchor::BottomLeft, 50, external_or("UI/Yes", "Yes"));
            d.no = button(DialogAnchor::BottomRight, 50, external_or("UI/No", "No"));
        } else {
            d.yes = button(DialogAnchor::Bottom, 0, external_or("UI/Ok", "Ok"));
        }
        dialogs_.set_dialog_visible(d.dialog, players, true);
        return;
    }
    d.dialog = dialogs_.create_dialog(700, 440, DialogAnchor::Center, 0, 0);
    add_label(d.dialog, players, DialogItemType::Label, DialogAnchor::Top, 0, 24, 640, 48, title);
    add_label(d.dialog, players, DialogItemType::Label, DialogAnchor::Center, 0, 0, 640, 240, text);
    if (type == kCustomQuery) {
        d.yes = add_label(d.dialog, players, DialogItemType::Button, DialogAnchor::Bottom, -130, 28, 220, 56, external_or("UI/Yes", "Yes"));
        d.no = add_label(d.dialog, players, DialogItemType::Button, DialogAnchor::Bottom, 130, 28, 220, 56, external_or("UI/No", "No"));
    } else {
        d.yes = add_label(d.dialog, players, DialogItemType::Button, DialogAnchor::Bottom, 0, 28, 220, 56, external_or("UI/Ok", "Ok"));
    }
    dialogs_.set_dialog_visible(d.dialog, players, true);
}

void MissionScript::close_custom_dialog() {
    if (hub_.custom_dialog.dialog) dialogs_.destroy_dialog(hub_.custom_dialog.dialog);
    hub_.custom_dialog = {};
}

void MissionScript::show_message(PlayerMask players, std::int64_t area, const std::string& text) {
    const bool areas = !native_switch("OMC_MESSAGE_AREAS_OLD");
    if (area == kAreaChat && room_rules_ && !native_switch("OMC_SCRIPT_CHAT_TEXT_OLD")) {
        room_.say(std::uint32_t(players), text);
        if (areas) return;
    }
    for (int p = 0; p < 16; ++p) {
        if (!(players & player_bit(p))) continue;
        ScriptAlert a;
        a.seq = ++natives_.alert_seq;
        a.player = p;
        a.message = text;
        if (areas) marks_.messages[a.seq] = {std::int32_t(area), rt_.vm().now()};
        natives_.alerts.push_back(std::move(a));
        if (natives_.alerts.size() > 64) natives_.alerts.erase(natives_.alerts.begin());
        marks_.messages.erase(marks_.messages.begin(), marks_.messages.lower_bound(natives_.alerts.front().seq));
    }
}

bool MissionScript::question_holds_time(int player) const {
    const CustomDialog& d = hub_.custom_dialog;
    return d.paused && dialogs_.shown(d.yes, player) && !dialogs_.queued() && !native_switch("OMC_QUESTION_PAUSE_OLD");
}

bool MissionScript::custom_dialog_pressed(const DialogEvent& e) {
    const CustomDialog d = hub_.custom_dialog;
    if (!d.dialog || e.type != DialogEventType::Clicked || e.item == 0 || (e.item != d.yes && e.item != d.no)) return false;
    const int result = e.item == d.no ? kResultNo : kResultYes;
    close_custom_dialog();
    script::EventContext ev;
    ev.player = e.player;
    ev.property = result;
    rt_.fire(
        "CustomDialogDismissed",
        [this, &e, result](const script::EventReg& r) {
            if (r.args.size() < 3) return true;
            return (any_player(r.args[1].i) || r.args[1].i == e.player) && (r.args[2].i == 0 || r.args[2].i == result);
        },
        ev);
    return true;
}

void MissionScript::chat_message(int script_player, const std::string& text) {
    if (rt_.vm().first_run_version()) return;
    auto o = std::make_unique<OrderObj>();
    o->ability = text;
    script::EventContext ev;
    ev.player = script_player;
    ev.order = rt_.vm().add_object(std::move(o));
    rt_.fire(
        "ChatMessage",
        [this, script_player, &text](const script::EventReg& r) {
            if (r.args.size() < 4) return false;
            if (!any_player(r.args[1].i) && r.args[1].i != script_player) return false;
            const std::string& want = r.args[2].str();
            return r.args[3].i != 0 ? text == want : text.find(want) != std::string::npos;
        },
        ev);
}

void MissionScript::step_hub_view() {
    const std::int64_t now = rt_.vm().now();
    count_score();
    note_music_start();
    if (hub_.crawl.dialog && hub_.crawl.end_tick > 0 && now >= hub_.crawl.end_tick) {
        dialogs_.destroy_dialog(hub_.crawl.dialog);
        hub_.crawl = {};
    }
    hub_.trigger_waits.erase(std::remove_if(hub_.trigger_waits.begin(), hub_.trigger_waits.end(),
                                            [this](const TriggerWait& w) {
                                                const script::Thread* t = rt_.vm().thread(w.thread);
                                                const script::TriggerObj* trig = rt_.trigger(w.trigger);
                                                if (t && t->state == script::ThreadState::Blocked && trig && !trig->destroyed) {
                                                    if (trig->exec_count == w.count) return false;
                                                    if (w.until_done && rt_.trigger_running(w.trigger)) return false;
                                                }
                                                rt_.vm().wake(w.thread);
                                                return true;
                                            }),
                             hub_.trigger_waits.end());
}

void MissionScript::bind_hub_view_natives() {
    const char* old = std::getenv("OMC_HUB_VIEW_NATIVES_OLD");
    if (old && *old && *old != '0') return;
    script::Vm& vm = rt_.vm();
    auto bind = [&](const char* name, script::NativeFn fn) { vm.bind_since(script::kRunVersion, name, std::move(fn)); };
    auto nothing = [](NativeCall&) { return Value{}; };

    for (const char* quiet : {"PerfTestStart", "PerfTestStop", "PerfTestGetFPS", "TriggerDebugSetTypeFile", "SoundtrackWait",
                              "UnitUnloadModel", "TransmissionSourceSetPauseAllowed", "TransmissionSourceSetStreamingAllowed"})
        bind(quiet, nothing);
    bind("ConsoleCommand", [](NativeCall&) { return Value::of_bool(false); });
    bind("GameDataIsFullyDownloaded", [](NativeCall&) { return Value::of_bool(true); });
    bind("GameIsOnline", [](NativeCall&) { return Value::of_bool(false); });

    bind("TextTagSetBackgroundOffset", [this](NativeCall& c) {
        if (tags_.tag(id32(c, 0))) hub_.tag_looks[id32(c, 0)].background_offset = {seen_int(c.f(1)), seen_int(c.f(2))};
        return Value{};
    });
    bind("TextTagSetMaxSize", [this](NativeCall& c) {
        if (tags_.tag(id32(c, 0))) hub_.tag_looks[id32(c, 0)].max_size = {seen_int(c.f(1)), seen_int(c.f(2))};
        return Value{};
    });
    bind("TextTagSetAlignment", [this](NativeCall& c) {
        if (!tags_.tag(id32(c, 0))) return Value{};
        TextTagLook& l = hub_.tag_looks[id32(c, 0)];
        l.align_h = id32(c, 1);
        l.align_v = id32(c, 2);
        return Value{};
    });
    bind("TextTagSetTextAlignment", [this](NativeCall& c) {
        if (!tags_.tag(id32(c, 0))) return Value{};
        TextTagLook& l = hub_.tag_looks[id32(c, 0)];
        l.text_h = id32(c, 1);
        l.text_v = id32(c, 2);
        return Value{};
    });
    bind("TextTagSetEdgeImage", [this](NativeCall& c) {
        if (!tags_.tag(id32(c, 0))) return Value{};
        TextTagLook& l = hub_.tag_looks[id32(c, 0)];
        l.edge = id32(c, 1);
        l.edge_image = c.s(2);
        l.edge_offset = {id32(c, 3), id32(c, 4)};
        return Value{};
    });
    bind("TextTagSetTextShadow", [this](NativeCall& c) {
        if (tags_.tag(id32(c, 0))) hub_.tag_looks[id32(c, 0)].shadow = c.b(1) ? 1 : 0;
        return Value{};
    });

    bind("DialogSetPositionRelative", [this](NativeCall& c) {
        dialogs_.set_dialog_place_beside(id32(c, 0), kAllPlayers, anchor_value(c.i(1)), id32(c, 2), anchor_value(c.i(3)), id32(c, 4),
                                         id32(c, 5));
        return Value{};
    });
    bind("DialogGetOffsetX", [this](NativeCall& c) {
        const Dialog* d = dialogs_.dialog(id32(c, 0));
        return Value::of_int(d ? d->place.of(0).x : 0);
    });
    bind("DialogGetOffsetY", [this](NativeCall& c) {
        const Dialog* d = dialogs_.dialog(id32(c, 0));
        return Value::of_int(d ? d->place.of(0).y : 0);
    });
    bind("DialogControlGetOffsetX", [this](NativeCall& c) {
        const DialogItem* i = dialogs_.item(id32(c, 0));
        return Value::of_int(i ? i->place.of(int(c.i(1))).x : 0);
    });

    bind("UIShowTextCrawl", [this](NativeCall& c) {
        const PlayerMask players = players_of(c.i(0));
        if (hub_.crawl.dialog) dialogs_.destroy_dialog(hub_.crawl.dialog);
        hub_.crawl = {};
        hub_.crawl.dialog = dialogs_.create_dialog(900, 700, DialogAnchor::Center, 0, 0);
        add_label(hub_.crawl.dialog, players, DialogItemType::Label, DialogAnchor::Top, 0, 30, 820, 60, c.s(1));
        add_label(hub_.crawl.dialog, players, DialogItemType::Label, DialogAnchor::Center, 0, 30, 820, 540, c.s(2));
        if (!native_switch("OMC_DIALOG_LOOK_OLD")) dialogs_.set_dialog_image_visible(hub_.crawl.dialog, players, false);
        dialogs_.set_dialog_visible(hub_.crawl.dialog, players, true);
        if (c.f(3) > 0) hub_.crawl.end_tick = rt_.vm().now() + script::whole_number(std::ceil(c.f(3) * script::Vm::kTicksPerSecond));
        return Value{};
    });
    bind("UIHideTextCrawl", [this](NativeCall&) {
        if (hub_.crawl.dialog) dialogs_.destroy_dialog(hub_.crawl.dialog);
        hub_.crawl = {};
        return Value{};
    });

    bind("UIShowCustomDialog", [this](NativeCall& c) {
        show_custom_dialog(players_of(c.i(0)), id32(c, 1), c.s(2), c.s(3), c.b(4));
        return Value{};
    });
    bind("EventCustomDialogResult", [](NativeCall& c) { return Value::of_int(c.th.ev.property); });

    bind("UIDisplayMessage", [this](NativeCall& c) {
        const std::int64_t area = c.i(1);
        rt_.log("message", std::to_string(area) + " " + c.s(2));
        if (area == kAreaDebug || area == kAreaCheat) return Value{};
        show_message(players_of(c.i(0)), area, c.s(2));
        return Value{};
    });

    bind("EventChatMessage", [this](NativeCall& c) {
        const OrderObj* o = rt_.vm().as<OrderObj>(c.th.ev.order);
        if (!o) return Value::of_string("");
        if (!c.b(0)) return Value::of_string(o->ability);
        for (const script::EventReg& r : rt_.registrations())
            if (r.event == "ChatMessage" && r.trigger == c.trigger() && r.args.size() > 2 &&
                o->ability.find(r.args[2].str()) != std::string::npos)
                return Value::of_string(r.args[2].str());
        return Value::of_string("");
    });

    auto level = [this](std::int64_t index, std::string& name, bool& enabled) {
        if (!cat_) return false;
        bool found = false;
        enabled = true;
        for (const core::XmlNode& n : cat_->resolved("CGame", "Dflt")) {
            if (n.name != "DifficultyLevels") continue;
            const std::string* at = n.attr("index");
            if (!at || std::atoll(at->c_str()) != index) continue;
            found = true;
            if (const std::string* v = n.attr("Name")) name = *v;
            if (const std::string* v = n.attr("Enabled")) enabled = *v != "0";
        }
        return found;
    };
    bind("DifficultyNameCampaign", [this, level](NativeCall& c) {
        std::string key;
        bool enabled = false;
        if (!level(c.i(0), key, enabled) || key.empty()) return Value::of_string("");
        return Value::of_string(external_or(key, ""));
    });
    bind("DifficultyEnabled", [level](NativeCall& c) {
        std::string key;
        bool enabled = false;
        return Value::of_bool(level(c.i(0), key, enabled) && enabled);
    });

    bind_hub_scene_natives();
}

void MissionScript::bind_hub_scene_natives() {
    script::Vm& vm = rt_.vm();
    auto bind = [&](const char* name, script::NativeFn fn) { vm.bind_since(script::kRunVersion, name, std::move(fn)); };

    bind("FogSetColor", [this](NativeCall& c) {
        const std::int64_t v = c.i(0);
        auto part = [v](int shift) { return std::uint8_t(((v >> shift) & 0x3fff) * 255 / 10000); };
        hub_.fog.color = {part(42), part(28), part(14), true};
        hub_.fog.has_color = true;
        return Value{};
    });
    bind("FogSetDensity", [this](NativeCall& c) {
        hub_.fog.density = c.f(0);
        hub_.fog.has_density = true;
        return Value{};
    });
    bind("FogSetFallOff", [this](NativeCall& c) {
        hub_.fog.falloff = c.f(0);
        hub_.fog.has_falloff = true;
        return Value{};
    });
    bind("FogSetStartHeight", [this](NativeCall& c) {
        hub_.fog.start_height = c.f(0);
        hub_.fog.has_start_height = true;
        return Value{};
    });

    bind("FogSetEnabled", [this](NativeCall& c) {
        if (room_rules_) room_.fog_enabled = c.b(0) ? 1 : 0;
        return Value{};
    });

    const bool day_old = native_switch("OMC_ROOM_DAY_OLD");
    const auto runs = [this, day_old] { return room_rules_ && !day_old; };
    bind("GameTimeOfDaySet", [this, runs](NativeCall& c) {
        hub_.day.time = c.s(0);
        if (!runs()) return Value{};
        room_.day.set = true;
        room_.day.move(day_seconds(c.s(0)), rt_.vm().now());
        return Value{};
    });
    bind("GameTimeOfDayGet", [this, runs](NativeCall&) {
        if (!runs() || !room_.day.set || room_.day.length <= 0.0) return Value::of_string(hub_.day.time);
        return Value::of_string(room_.day.text(double(rt_.vm().now())));
    });
    bind("GameTimeOfDayPause", [this, runs](NativeCall& c) {
        hub_.day.paused = c.b(0);
        if (!runs()) return Value{};
        room_.day.move(room_.day.at(double(rt_.vm().now())), rt_.vm().now());
        room_.day.paused = c.b(0);
        return Value{};
    });
    bind("GameTimeOfDaySetLength", [this, runs](NativeCall& c) {
        hub_.day.length_seconds = c.f(0);
        if (!runs()) return Value{};
        room_.day.move(room_.day.at(double(rt_.vm().now())), rt_.vm().now());
        room_.day.length = std::max(c.f(0), 0.0);
        return Value{};
    });

    bind("CameraShakeStart", [this](NativeCall& c) {
        hub_.shakes[id32(c, 0)] = {id32(c, 1), id32(c, 2), c.f(3), c.f(4), c.f(5), c.f(6), rt_.vm().now()};
        return Value{};
    });
    bind("CameraShakeStop", [this](NativeCall& c) {
        hub_.shakes.erase(id32(c, 0));
        return Value{};
    });
    bind("CameraLookAt", [this](NativeCall& c) {
        const script::PointObj* p = rt_.vm().as<script::PointObj>(c.i(1));
        if (!p) return Value{};
        hub_.looks[id32(c, 0)] = {p->x, p->y, c.f(2), c.f(3), c.f(4), rt_.vm().now(), true};
        if (c.i(0) == 1 && !native_switch("OMC_CAMERA_LOOK_AT_OLD")) {
            CameraStep s;
            s.kind = CameraStepKind::LookAt;
            s.x = p->x;
            s.y = p->y;
            s.seconds = c.f(2);
            s.slow_part = c.f(4) / 100.0;
            step_camera(std::move(s));
        }
        return Value{};
    });

    bind("TransmissionSource", [this](NativeCall&) {
        return Value::of_handle(rt_.vm().add_object(std::make_unique<SpeakerSourceObj>()));
    });

    auto video_message = [](const char* verb, const std::string& slot, std::int64_t component) {
        return std::string(verb) + " " + slot + " " + std::to_string(component);
    };
    bind("MakeMsgTextureVideoPlay", [this, video_message](NativeCall& c) {
        hub_.videos[c.s(0)] = {id32(c, 1), id32(c, 2), id32(c, 3), id32(c, 4), c.s(5), true, rt_.vm().now()};
        return Value::of_string(video_message("TextureVideoPlay", c.s(0), c.i(1)));
    });
    bind("MakeMsgTextureVideoStop", [this, video_message](NativeCall& c) {
        const auto it = hub_.videos.find(c.s(0));
        if (it != hub_.videos.end()) it->second.playing = false;
        return Value::of_string(video_message("TextureVideoStop", c.s(0), c.i(1)));
    });
    if (!native_switch("OMC_TEXTURE_SLOT_MESSAGE_OLD"))
        bind("MakeMsgTextureSelectBySlot", [this](NativeCall& c) {
            const script::Program& program = rt_.vm().program();
            const std::vector<int>& types = program.natives[std::size_t(c.native)].params;
            std::string message = "TextureSelectBySlot";
            for (int k = 0; k < c.argc && k < int(types.size()); ++k)
                message += " " + (program.types[std::size_t(types[std::size_t(k)])].kind == script::TypeKind::String ? c.s(k) : std::to_string(c.i(k)));
            return Value::of_string(message);
        });
    bind("ActorTextureGroupApplyGlobal", [this](NativeCall& c) {
        hub_.texture_groups.push_back(c.s(0));
        if (hub_.texture_groups.size() > 32) hub_.texture_groups.erase(hub_.texture_groups.begin());
        return Value{};
    });
    bind("ActorFromPortrait", [this](NativeCall& c) {
        const bool known = room_rules_ && !native_switch("OMC_PORTRAIT_ACTOR_OLD");
        return new_actor(known ? kPortraitActor + std::to_string(c.i(0)) : std::string("Portrait"), 0, false, false);
    });

    bind("TriggerWaitForTrigger", [this](NativeCall& c) {
        const script::TriggerObj* t = rt_.trigger(c.i(0));
        if (!t || t->destroyed) return Value{};
        hub_.trigger_waits.push_back({c.th.id, c.i(0), t->exec_count, c.b(1)});
        c.block();
        return Value{};
    });
    bind("GameSaveCreate", [this](NativeCall&) {
        ++hub_.save_requests;
        hub_.save_tick = rt_.vm().now();
        return Value{};
    });
}

}
