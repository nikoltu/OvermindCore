#include "omc/campaign/mission_script.hpp"

#include <algorithm>
#include <cstdlib>
#include <string>

#include "omc/campaign/bank_files.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {

namespace {

bool unit_event_matches(const script::ScriptRuntime& rt, const script::EventReg& r, std::int64_t handle, int player) {
    constexpr std::int64_t kAnyPlayer = 16;
    if (r.args.size() > 1 && r.args[1].i != 0 && rt.resolve_unitref(r.args[1].i) != handle) return false;
    return r.args.size() <= 2 || r.args[2].i == kAnyPlayer || r.args[2].i == player;
}

bool any_unit_event(const script::ScriptRuntime& rt, const std::string& event, std::int64_t handle, int player) {
    for (const script::EventReg& r : rt.registrations())
        if (!r.done && r.event == event && unit_event_matches(rt, r, handle, player)) return true;
    return false;
}

}

void MissionScript::change_lighting(const std::string& id, double seconds) {
    if (id.empty()) return;
    story_lighting_ = id;
    lighting_since_ = rt_.vm().now();
    lighting_ticks_ = std::int64_t(std::clamp(seconds, 0.0, 3600.0) * script::Vm::kTicksPerSecond);
    rt_.log("lighting", id);
}

void MissionScript::bind_story_view() {
    const char* old = std::getenv("OMC_STORY_VIEW_OLD");
    if (old && *old && *old != '0') return;
    rt_.vm().bind_since(script::kRunVersion, "CameraUseModel", [this](script::NativeCall& c) {
        if (c.i(0) == 1) {
            camera_.model_unit = c.i(1);
            const char* name_old = std::getenv("OMC_STORY_CAMERA_NAME_OLD");
            camera_.model_camera = name_old && *name_old && *name_old != '0' ? std::string() : c.s(2);
            ++camera_.seq;
        }
        if (room_rules_ && unit(c.i(1)) && !native_switch("OMC_ROOM_CAMERA_OLD")) {
            hub_.looks.erase(int(c.i(0)));
            room_.use_camera(std::int32_t(c.i(0)), c.i(1), c.s(2), rt_.vm().now(), room_ticks(c.argc > 3 ? c.f(3) : 0.0));
            rt_.log("room_camera", std::to_string(c.i(0)) + " " + c.s(2));
        }
        return script::Value{};
    });
    rt_.vm().bind_since(script::kRunVersion, "GameSetLighting", [this](script::NativeCall& c) {
        change_lighting(c.s(0), c.f(1));
        return script::Value{};
    });
    if (!native_switch("OMC_MISSION_LIGHT_OLD"))
        rt_.vm().bind_since(script::kRunVersion, "GameSetToDLighting", [this](script::NativeCall& c) {
            change_lighting(c.s(0), 0.0);
            return script::Value{};
        });
}

void MissionScript::bind_story_anims() {
    const char* old = std::getenv("OMC_STORY_ANIMS_OLD");
    if (old && *old && *old != '0') return;
    const auto path_of = [](std::string path) {
        for (char& c : path)
            if (c == '\\') c = '/';
        return path;
    };
    const auto load = [this, path_of](const std::string& type, const std::string& path, bool replace) {
        if (type.empty() || path.empty()) return;
        auto& files = type_anims_[type];
        const std::pair<std::string, bool> file{path_of(path), replace};
        if (std::find(files.begin(), files.end(), file) != files.end()) return;
        files.push_back(file);
        ++type_anim_seq_;
    };
    rt_.vm().bind_since(script::kRunVersion, "UnitTypeAnimationLoad", [load](script::NativeCall& c) {
        load(c.s(0), c.s(1), false);
        return script::Value{};
    });
    rt_.vm().bind_since(script::kRunVersion, "UnitTypeAnimationLoadOverriding", [load](script::NativeCall& c) {
        load(c.s(0), c.s(1), true);
        return script::Value{};
    });
    rt_.vm().bind_since(script::kRunVersion, "UnitTypeAnimationUnload", [this, path_of](script::NativeCall& c) {
        const auto it = type_anims_.find(c.s(0));
        if (it == type_anims_.end()) return script::Value{};
        const std::string path = path_of(c.s(1));
        const std::size_t before = it->second.size();
        it->second.erase(std::remove_if(it->second.begin(), it->second.end(), [&](const std::pair<std::string, bool>& f) { return f.first == path; }),
                         it->second.end());
        if (it->second.size() != before) ++type_anim_seq_;
        return script::Value{};
    });
    rt_.vm().bind_since(script::kRunVersion, "UnitLoadModel", [](script::NativeCall&) { return script::Value{}; });
}

void MissionScript::leave_story() {
    const bool in_room = leave_room_window(1);
    hand_over_banks();
    const script::EventContext ev = [] {
        script::EventContext e;
        e.player = 1;
        return e;
    }();
    const auto all = [](const script::EventReg&) { return true; };
    std::map<std::string, std::string> held;
    for (const char* event : {"SaveGame", "SaveGameDone"}) {
        rt_.fire(event, all, ev);
        step_to(rt_.vm().now() + 1);
        if (event == std::string("SaveGameDone") || !in_room) continue;
        keep_room_banks();
        for (const auto& [key, b] : banks_)
            if (!b.sections.empty()) held[bank_file_name(b.name, b.player)] = b.to_xml();
    }
    if (bank_writes_ && !bank_dir_.empty() && !native_switch("OMC_ROOM_BANKS_OLD"))
        for (const auto& [file, text] : held)
            if (hub_.screens.banks_deleted.count(file) && !write_bank_file(bank_dir_, room_bank_name(file), text)) ++bank_write_failures_;
    if (!in_room && bank_writes_ && !bank_dir_.empty()) forget_room_banks(bank_dir_);
}

bool MissionScript::bank_changed(const BankStore& b) {
    std::string xml;
    const auto saved = saved_banks_.find(bank_file_name(b.name, b.player));
    if (saved != saved_banks_.end()) xml = saved->second;
    else if (!read_bank(b.name, b.player, xml)) return true;
    BankStore before;
    return !before.from_xml(xml) || before.to_xml() != b.to_xml();
}

void MissionScript::keep_room_banks() {
    if (!bank_writes_ || bank_dir_.empty() || native_switch("OMC_ROOM_BANKS_OLD")) return;
    const BankFiles stored = read_bank_files(bank_dir_);
    for (const auto& [key, b] : banks_) {
        const std::string file = bank_file_name(b.name, b.player);
        if (b.sections.empty() || !bank_name_allowed(b.name)) continue;
        if (find_bank_file(stored, file)) {
            if (!native_switch("OMC_ROOM_BANKS_STORED_OLD") && bank_changed(b)) write_bank(b);
            continue;
        }
        if (!write_bank_file(bank_dir_, room_bank_name(file), b.to_xml())) ++bank_write_failures_;
    }
}

void MissionScript::hand_over_banks() {
    const bool retry = bank_writes_ && !bank_dir_.empty() && !native_switch("OMC_BANK_RETRY_OLD");
    for (auto it = unwritten_banks_.begin(); retry && it != unwritten_banks_.end();) {
        if (!hub_.screens.banks_deleted.count(it->first)) {
            if (!write_bank_file(bank_dir_, it->first, it->second)) {
                ++it;
                continue;
            }
            written_banks_[it->first] = {true, it->second};
        }
        if (bank_write_failures_ > 0) --bank_write_failures_;
        it = unwritten_banks_.erase(it);
    }
    if (!bank_rerun_ || !bank_writes_ || bank_dir_.empty() || bank_files_old() || native_switch("OMC_LOADED_BANKS_OLD")) return;
    for (const auto& [file, text] : rerun_banks_) {
        if (banks_compared_.count(file) || hub_.screens.banks_deleted.count(file)) continue;
        std::vector<std::string> known{text};
        if (const BankFile* start = bank_files_ ? find_bank_file(*bank_files_, file) : nullptr) known.push_back(start->text);
        if (!keep_newer_bank(bank_dir_, file, known) || !write_bank_file(bank_dir_, file, text)) {
            ++bank_write_failures_;
            continue;
        }
        banks_compared_.insert(file);
        written_banks_[file] = {true, text};
    }
    for (const std::string& file : hub_.screens.banks_deleted)
        if (!delete_bank_file(bank_dir_, file)) ++bank_write_failures_;
        else written_banks_[file] = {false, std::string()};
}

void MissionScript::set_bank_writes(bool on) {
    if (on && !bank_writes_ && bank_rerun_ && !bank_dir_.empty()) {
        live_banks_ = std::make_shared<BankFiles>(read_bank_files(bank_dir_));
        if (save_banks_untouched(*live_banks_)) {
            live_banks_ = bank_files_;
            for (const auto& [file, text] : rerun_banks_) written_banks_[file] = {true, text};
            for (const std::string& file : hub_.screens.banks_deleted) written_banks_[file] = {false, std::string()};
        }
    }
    bank_writes_ = on;
    bank_rerun_ = bank_rerun_ || !on;
}

bool MissionScript::save_banks_untouched(const BankFiles& stored) const {
    if (!bank_files_) return false;
    const auto room = [](const std::string& file) { return file.rfind(room_bank_name(std::string()), 0) == 0; };
    std::map<std::string, std::string> now, then;
    for (const BankFile& b : stored)
        if (!room(b.file)) now[b.file] = b.text;
    for (const BankFile& b : *bank_files_)
        if (!room(b.file)) then[b.file] = b.text;
    for (const auto& [file, text] : rerun_banks_) then[file] = text;
    for (const std::string& file : hub_.screens.banks_deleted) then.erase(file);
    return now == then;
}

std::vector<WrittenBank> MissionScript::banks_of_this_try() const {
    std::vector<WrittenBank> out;
    const std::shared_ptr<const BankFiles>& base = bank_rerun_ ? live_banks_ : bank_files_;
    if (!bank_writes_ || !base || bank_dir_.empty() || bank_files_old() || native_switch("OMC_RESTART_BANKS_OLD")) return out;
    for (const auto& [file, now] : written_banks_) {
        const BankFile* before = find_bank_file(*base, file);
        out.push_back({file, now.first, before != nullptr, now.second, before ? before->text : std::string()});
    }
    return out;
}

bool MissionScript::reward_ahead(MissionScript& copy, int difficulty, RewardNote& out) const {
    std::vector<std::uint8_t> state;
    std::string why;
    if (!bank_writes_ || bank_dir_.empty() || bank_files_old() || !save_state(state, why)) return false;
    copy.bank_files_ = bank_files_;
    copy.bank_dir_ = bank_dir_;
    copy.set_bank_writes(false);
    if (!copy.restore_state(state, why) || !copy.leave_victory_panel(false, difficulty)) return false;
    if (copy.ending_.left) copy.step_to(copy.rt_.vm().now() + 4 * script::Vm::kTicksPerSecond);
    std::map<std::string, std::string> texts = rerun_banks_;
    for (const auto* from : {&copy.saved_banks_, &copy.rerun_banks_})
        for (const auto& [file, text] : *from) texts[file] = text;
    const std::set<std::string>& deleted = copy.hub_.screens.banks_deleted;
    std::set<std::string> files = deleted;
    for (const auto& [file, text] : texts) files.insert(file);
    const BankFiles stored = read_bank_files(bank_dir_);
    out = RewardNote{};
    out.next_map = copy.transition_.next_map;
    for (const std::string& file : files) {
        RewardNote::Bank b;
        b.file = file;
        b.has = !deleted.count(file);
        if (b.has) b.after = texts[file];
        if (const BankFile* there = find_bank_file(stored, file)) {
            b.had = true;
            b.before = there->text;
            const auto is = [&](const std::map<std::string, std::string>& known) {
                const auto it = known.find(file);
                return it != known.end() && it->second == b.before;
            };
            const BankFile* start = bank_files_ ? find_bank_file(*bank_files_, file) : nullptr;
            b.keep = bank_rerun_ && !banks_compared_.count(file) && !is(rerun_banks_) && !is(saved_banks_) && !(start && start->text == b.before);
        }
        out.banks.push_back(std::move(b));
    }
    return !out.banks.empty();
}

void MissionScript::take_back_banks() {
    if (!give_back_banks(bank_dir_, banks_of_this_try())) ++bank_write_failures_;
    written_banks_.clear();
}

bool MissionScript::wants_unit_click(std::uint32_t unit, int script_player) const {
    return any_unit_event(rt_, "UnitClick", unit_handle(unit), script_player);
}

bool MissionScript::wants_unit_highlight(std::uint32_t unit, int script_player) const {
    return any_unit_event(rt_, "UnitHighlight", unit_handle(unit), script_player);
}

bool MissionScript::click_handler_running(std::int64_t unit, int script_player) const {
    for (const script::EventReg& r : rt_.registrations())
        if (r.event == "UnitClick" && (!unit || unit_event_matches(rt_, r, unit, script_player)) && rt_.trigger_running(r.trigger)) return true;
    return false;
}

bool MissionScript::click_must_wait(std::uint32_t unit, int script_player) const {
    const std::int64_t now = rt_.vm().now();
    if (room_.click_sent.unit && room_.click_sent.tick == now) return true;
    const auto camera = room_.cameras.find(script_player);
    if (camera != room_.cameras.end() && camera->second.part(double(now)) < 1.0) return true;
    const Presentation& seen = presentation();
    if ((seen.fade_start <= now && now < seen.fade_end) || seen.fade(double(now)) >= 1.0) return true;
    return (talking() || !captions().empty() || !unit_cursorable(unit)) && click_handler_running();
}

void MissionScript::raise_unit_click(std::uint32_t unit, int script_player) {
    const auto camera = room_.cameras.find(script_player);
    if (!room_rules_ || camera == room_.cameras.end() || native_switch("OMC_ROOM_CLICK_HELD_OLD")) return send_unit_click(unit, script_player);
    const std::int64_t handle = unit_handle(unit);
    if (!click_must_wait(unit, script_player)) {
        room_.click_held = {};
        room_.click_sent = {handle, camera->second.unit, script_player, rt_.vm().now()};
        return send_unit_click(unit, script_player);
    }
    if (room_.click_sent.unit == handle && click_handler_running(handle, script_player)) return;
    room_.click_held = {handle, camera->second.unit, script_player, rt_.vm().now()};
}

void MissionScript::step_held_click() {
    const RoomClick& sent = room_.click_sent;
    if (sent.unit && sent.tick < rt_.vm().now() && !click_handler_running(sent.unit, sent.player)) room_.click_sent = {};
    const RoomClick held = room_.click_held;
    if (!held.unit) return;
    const auto camera = room_.cameras.find(held.player);
    const std::uint32_t id = std::uint32_t(held.unit - 1);
    const sim::Unit* u = unit(held.unit);
    if (!u || !u->alive || u->hidden || camera == room_.cameras.end() || camera->second.unit != held.room || !wants_unit_click(id, held.player)) {
        room_.click_held = {};
        return;
    }
    if (click_must_wait(id, held.player)) return;
    room_.click_held = {};
    if (!unit_cursorable(id)) return;
    room_.click_sent = {held.unit, held.room, held.player, rt_.vm().now()};
    send_unit_click(id, held.player);
}

void MissionScript::send_unit_click(std::uint32_t unit, int script_player) {
    script::EventContext ev;
    ev.unit = unit_handle(unit);
    ev.player = script_player;
    rt_.fire("UnitClick",
             [&](const script::EventReg& r) { return unit_event_matches(rt_, r, ev.unit, script_player); }, ev);
}

void MissionScript::raise_unit_highlight(std::uint32_t unit, int script_player, bool state) {
    script::EventContext ev;
    ev.unit = unit_handle(unit);
    ev.player = script_player;
    rt_.fire("UnitHighlight",
             [&](const script::EventReg& r) {
                 return unit_event_matches(rt_, r, ev.unit, script_player) && (r.args.size() <= 3 || (r.args[3].i != 0) == state);
             },
             ev);
}

}
