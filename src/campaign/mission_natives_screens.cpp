#include <algorithm>
#include <cmath>
#include <functional>
#include <set>
#include <utility>

#include "omc/campaign/mission_script.hpp"
#include "omc/campaign/script_sounds.hpp"
#include "omc/data/audio.hpp"
#include "omc/data/catalog.hpp"
#include "omc/script/script_math.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

namespace {

std::int64_t length_ticks(double seconds) { return script::whole_number(std::ceil(seconds * script::Vm::kTicksPerSecond)); }

}

void MissionScript::bind_screen_natives() {
    bind_loading_screens();
    bind_campaign_progress();
    bind_character_sheet();
    bind_moving_marks();
    bind_score_values();
    bind_sound_waits();
    if (!native_switch("OMC_HELP_TIPS_OLD")) bind_help_tips();
}

void MissionScript::bind_help_tips() {
    bind_room("HelpPanelAddTip", [this](NativeCall& c) {
        HelpTip tip;
        tip.id = ++hub_.screens.tips_made;
        tip.players = players_of(c.i(0));
        tip.title = c.s(1);
        tip.text = c.s(2);
        tip.alert = c.s(3);
        tip.icon = c.s(4);
        if (!tip.alert.empty()) tip.alerted = tip.players;
        hub_.screens.tips.push_back(std::move(tip));
        return Value{};
    });
    bind_room("HelpPanelAddHint", [this](NativeCall& c) {
        HelpTip tip;
        tip.id = ++hub_.screens.tips_made;
        tip.players = players_of(c.i(0));
        tip.title = c.s(1);
        tip.text = c.s(2);
        tip.icon = c.s(3);
        hub_.screens.tips.push_back(std::move(tip));
        return Value{};
    });
    bind_room("HelpPanelLastCreatedHelpItem", [this](NativeCall&) { return Value::of_int(hub_.screens.tips_made); });
    bind_room("HelpPanelDestroyHelpItem", [this](NativeCall& c) {
        std::vector<HelpTip>& tips = hub_.screens.tips;
        tips.erase(std::remove_if(tips.begin(), tips.end(), [&c](const HelpTip& t) { return t.id == c.i(0); }), tips.end());
        return Value{};
    });
    bind_room("HelpPanelDestroyAllTips", [this](NativeCall&) {
        hub_.screens.tips.clear();
        return Value{};
    });
    bind_room("TipAlertPanelClear", [this](NativeCall& c) {
        const PlayerMask players = players_of(c.i(0));
        for (HelpTip& tip : hub_.screens.tips) tip.alerted &= ~players;
        return Value{};
    });
}

void MissionScript::see_tip(std::int64_t id, int player) {
    if (player < 0 || player >= kPlayers) return;
    for (HelpTip& tip : hub_.screens.tips)
        if (tip.id == id) tip.alerted &= ~player_bit(player);
}

void MissionScript::bind_loading_screens() {
    bind_room("UISetNextLoadingScreenImageScale", [this](NativeCall& c) {
        hub_.screens.loading.image_scale = std::int32_t(c.i(0));
        return Value{};
    });
    bind_room("UISetNextLoadingScreenTextPosition", [this](NativeCall& c) {
        LoadingLayout& l = hub_.screens.loading;
        l.placed = true;
        l.anchor = std::int32_t(c.i(0));
        l.x = std::int32_t(c.i(1));
        l.y = std::int32_t(c.i(2));
        l.w = std::int32_t(c.i(3));
        l.h = std::int32_t(c.i(4));
        return Value{};
    });
    bind_room("UISetRestartLoadingScreen", [this](NativeCall& c) {
        hub_.screens.loading.restart_help = c.s(0);
        return Value{};
    });
}

void MissionScript::bind_campaign_progress() {
    const auto change = [this](const NativeCall& c, const std::function<void(CampaignShown&)>& set) {
        const PlayerMask players = players_of(c.i(0));
        for (int p = 0; p < kPlayers; ++p) {
            if (!(players & player_bit(p))) continue;
            auto all = hub_.screens.campaigns.of(p);
            set(all[std::to_string(c.i(1))]);
            hub_.screens.campaigns.set(player_bit(p), all);
        }
        return Value{};
    };
    bind_room("CampaignProgressSetText", [change](NativeCall& c) { return change(c, [&c](CampaignShown& s) { s.text = c.s(2); }); });
    bind_room("CampaignProgressSetImageFilePath", [change](NativeCall& c) { return change(c, [&c](CampaignShown& s) { s.image = c.s(2); }); });
    bind_room("CampaignProgressSetCampaignFinished",
              [change](NativeCall& c) { return change(c, [&c](CampaignShown& s) { s.finished = c.b(2); }); });
    bind_room("BankDeleteCampaignBanks", [this](NativeCall& c) {
        const std::int64_t player = c.i(0);
        if (player >= 0 && player < kPlayers) delete_campaign_banks(int(player));
        return Value{};
    });
}

void MissionScript::delete_campaign_banks(int player) {
    std::set<std::string> names;
    for (const std::string& name : rt_.vm().program().strings)
        if (bank_name_allowed(name)) names.insert(name);
    for (const std::string& name : names) {
        const std::string file = bank_file_name(name, player);
        BankStore* open = bank(name, player);
        std::string xml;
        const bool stored = !hub_.screens.banks_deleted.count(file) && (saved_banks_.count(file) || read_bank(name, player, xml));
        if (!open && !stored) continue;
        if (open) {
            open->sections.clear();
            open->exists = false;
        }
        saved_banks_.erase(file);
        hub_.screens.banks_deleted.insert(file);
        rt_.log("bank", "delete " + file);
        if (bank_writes_ && !bank_dir_.empty() && !delete_bank_file(bank_dir_, file)) ++bank_write_failures_;
    }
}

void MissionScript::bind_character_sheet() {
    const auto change = [this](const NativeCall& c, std::string CharacterSheet::*field) {
        const PlayerMask players = players_of(c.i(0));
        for (int p = 0; p < kPlayers; ++p) {
            if (!(players & player_bit(p))) continue;
            CharacterSheet sheet = hub_.screens.character.of(p);
            sheet.*field = c.s(1);
            hub_.screens.character.set(player_bit(p), sheet);
        }
        return Value{};
    };
    bind_room("CharacterSheetPanelSetNameText", [change](NativeCall& c) { return change(c, &CharacterSheet::name); });
    bind_room("CharacterSheetPanelSetPortraitModelLink", [change](NativeCall& c) { return change(c, &CharacterSheet::portrait); });
}

void MissionScript::bind_moving_marks() {
    bind_room("TextTagSetVelocity", [this](NativeCall& c) {
        const double speed = c.f(1);
        const std::int64_t angle = c.i(2);
        const auto across = std::int32_t(script::whole_number(speed * script::cosine_degrees(angle)));
        const auto up = std::int32_t(script::whole_number(speed * script::sine_degrees(angle)));
        tags_.set_screen_velocity(std::int32_t(c.i(0)), across, -up, rt_.vm().now());
        return Value{};
    });
    bind_room("UnitFlashSelection", [this](NativeCall& c) {
        const sim::Unit* u = unit(c.i(0));
        if (!u) return Value{};
        const auto id = std::uint32_t(c.i(0) - 1);
        const std::int64_t period = room_ticks(c.f(1));
        if (c.i(1) <= 0) hub_.screens.ring_flashes.erase(id);
        else hub_.screens.ring_flashes[id] = {std::max<std::int64_t>(period, 2), rt_.vm().now()};
        return Value{};
    });
}

void MissionScript::count_score() {
    constexpr std::uint8_t kOwner = 0x1f, kSeen = 0x20, kAlive = 0x40, kStructure = 0x80;
    ScoreTally& score = hub_.screens.score;
    if (!score.counting && score.seen.empty()) return;
    score.counts.resize(std::size_t(kPlayers));
    const std::vector<sim::Unit>& units = world_.units();
    if (score.seen.size() < units.size()) score.seen.resize(units.size(), 0);
    const auto counted = [&score](std::uint8_t mark) -> ScoreCount* {
        const int owner = int(mark & kOwner) - 1;
        return score.counting & player_bit(owner) ? &score.counts[std::size_t(owner)] : nullptr;
    };
    for (std::size_t i = 0; i < units.size(); ++i) {
        std::uint8_t& mark = score.seen[i];
        const sim::Unit& u = units[i];
        if (!(mark & kSeen)) {
            const int owner = script_player(u.player);
            const bool structure = (u.attributes & sim::kAttrStructure) != 0;
            mark = std::uint8_t(kSeen | (structure ? kStructure : 0) | (owner >= 0 && owner < kPlayers ? owner + 1 : 0));
            if (ScoreCount* n = u.alive ? counted(mark) : nullptr) ++(structure ? n->structures_made : n->units_made);
        } else if ((mark & kAlive) && !u.alive) {
            if (ScoreCount* n = counted(mark)) ++(mark & kStructure ? n->structures_lost : n->units_lost);
        }
        mark = std::uint8_t(u.alive ? mark | kAlive : mark & ~kAlive);
    }
}

void MissionScript::bind_score_values() {
    bind_room("PlayerScoreValueEnableAll", [this](NativeCall& c) {
        count_score();
        const PlayerMask player = player_bit(int(c.i(0)));
        PlayerMask& counting = hub_.screens.score.counting;
        counting = c.b(1) ? counting | player : counting & ~player;
        count_score();
        return Value{};
    });
    bind_room("PlayerScoreValueGetAsInt", [this](NativeCall& c) {
        const std::int64_t player = c.i(0);
        if (player < 0 || player >= kPlayers) return Value::of_int(0);
        const std::string& name = c.s(1);
        const int seat = world_player(int(player));
        if (name == "MineralsCurrent" || name == "VespeneCurrent") {
            if (seat < 0) return Value::of_int(0);
            const sim::Player& p = std::as_const(world_).player(seat);
            return Value::of_int(name == "MineralsCurrent" ? p.minerals : p.gas);
        }
        count_score();
        const ScoreCount n = hub_.screens.score.counts.empty() ? ScoreCount{} : hub_.screens.score.counts[std::size_t(player)];
        if (name == "UnitsProduced") return Value::of_int(n.units_made);
        if (name == "UnitsLostCount") return Value::of_int(n.units_lost);
        if (name == "StructuresBuiltCount") return Value::of_int(n.structures_made);
        if (name == "StructuresLostCount") return Value::of_int(n.structures_lost);
        note_unsupported("score value " + name);
        return Value::of_int(0);
    });
}

void MissionScript::note_music_start() {
    if (!room_rules_) return;
    MusicClock& m = hub_.screens.music;
    if (m.soundtrack == music_.soundtrack && m.plays == music_.plays) return;
    m = {music_.soundtrack, music_.plays, rt_.vm().now()};
}

void MissionScript::note_audience(const NativeCall& c) {
    if (!room_rules_) return;
    const script::Program& prog = rt_.vm().program();
    const std::vector<int>& params = prog.natives[std::size_t(c.native)].params;
    const bool group = !params.empty() && prog.type(params[0]).kind == script::TypeKind::Handle;
    if (!group && any_player(c.i(0))) return;
    const PlayerMask players = group ? players_of(c.i(0)) : player_bit(int(c.i(0)));
    if (players != kAllPlayers) hub_.screens.heard_by[std::int64_t(transmissions_.size())] = players;
}

void MissionScript::clear_transmissions(PlayerMask cleared) {
    PlayerMask people = 0;
    for (int p = 0; p < kPlayers; ++p)
        if (player_control_[std::size_t(p)] == 1) people |= player_bit(p);
    if (!people) people = player_bit(1);
    const std::int64_t now = rt_.vm().now();
    for (std::size_t k = 0; k < transmissions_.size(); ++k) {
        Transmission& t = transmissions_[k];
        if (t.end_tick <= now) continue;
        const std::int64_t id = std::int64_t(k) + 1;
        const auto known = hub_.screens.heard_by.find(id);
        const PlayerMask heard = known == hub_.screens.heard_by.end() ? kAllPlayers : known->second;
        if (!(heard & cleared)) continue;
        hub_.screens.heard_by[id] = heard & ~cleared;
        if (!(heard & ~cleared & people)) t.end_tick = now;
    }
}

void MissionScript::bind_sound_waits() {
    script::Vm& vm = rt_.vm();
    const auto change = [this, &vm](const char* name, const char* old, script::NativeFn fn) {
        if (!vm.bound(name) || native_switch(old)) return;
        vm.bind_since(script::kRunVersion, name, [this, fn](NativeCall& c) { return room_rules_ ? fn(c) : Value{}; });
    };
    change("SoundLengthQuery", "OMC_SOUND_LENGTH_OLD", [this](NativeCall& c) {
        const SoundLinkObj* l = rt_.vm().as<SoundLinkObj>(c.i(0));
        if (l && sound_seconds(c.i(0)) <= 0.0) note_unsupported("length of sound " + l->sound);
        return Value{};
    });
    change("TransmissionClearGroup", "OMC_TRANSMISSION_CLEAR_GROUP_OLD", [this](NativeCall& c) {
        clear_transmissions(players_of(c.i(0)));
        return Value{};
    });
    change("SoundtrackWait", "OMC_SOUNDTRACK_WAIT_OLD", [this](NativeCall& c) {
        const script::Program& prog = rt_.vm().program();
        const std::vector<int>& params = prog.natives[std::size_t(c.native)].params;
        double offset = 0.0;
        int kind = -1;
        for (int k = 2; k < c.argc && std::size_t(k) < params.size(); ++k) {
            const script::TypeKind type = prog.type(params[std::size_t(k)]).kind;
            if (type == script::TypeKind::Fixed) offset = c.f(k);
            else if (type == script::TypeKind::Int) kind = k;
        }
        const std::int64_t music = script_const("c_soundtrackCategoryMusic", -1);
        const bool heard = (players_of(c.i(0)) & player_bit(script_player(0))) && (music < 0 || c.argc < 2 || c.i(1) == music);
        if (!heard || music_.soundtrack.empty()) return Value{};
        note_music_start();
        const bool from_end = kind < 0 || c.i(kind) == script_const("c_soundOffsetEnd", -1);
        std::int64_t length = 0;
        if (from_end) {
            const data::Soundtrack track = cat_ ? data::resolve_soundtrack(*cat_, music_.soundtrack) : data::Soundtrack{};
            length = track.master_sound.empty() ? 0 : length_ticks(link_seconds(track.master_sound, 0));
            if (length <= 0) {
                note_unsupported("length of soundtrack " + music_.soundtrack);
                return Value{};
            }
        }
        const std::int64_t left = hub_.screens.music.start_tick + length + length_ticks(offset) - rt_.vm().now();
        if (left > 0) c.wait_ticks(left);
        return Value{};
    });
}

}
