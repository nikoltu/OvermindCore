#include "omc/app/mission_overlay.hpp"
#include "omc/app/plan_hand.hpp"
#include "omc/app/player_options.hpp"
#include "omc/app/scene_ahead.hpp"
#include "omc/app/script_refusal.hpp"
#include "omc/app/touch_reach.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <utility>

#include "omc/app/face_find.hpp"
#include "omc/app/film_caption.hpp"
#include "omc/app/hud_mission_boards.hpp"
#include "omc/app/hud_mission_ui.hpp"
#include "omc/rules/map_world.hpp"
#include "omc/app/melee_game.hpp"
#include "omc/campaign/bank_files.hpp"
#include "omc/campaign/good_banks.hpp"
#include "omc/campaign/mission_load.hpp"
#include "omc/campaign/mission_script.hpp"
#include "omc/core/install_ids.hpp"
#include "omc/casc/storage.hpp"
#include "omc/data/catalog.hpp"
#include "omc/platform/file.hpp"
#include "omc/sim/rule_access.hpp"

namespace omc::app {

namespace {

std::string lower_path(const std::string& s) {
    std::string out = s;
    for (char& c : out) c = c == '\\' ? '/' : char(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool is_unharmed_code(const std::string& text) { return lower_path(text) == install_ids::kCodeUnharmed; }

}

bool is_mission_map_path(const std::string& path) {
    const std::string p = lower_path(path);
    return p.find(".sc2campaign/") != std::string::npos && p.size() > 7 && p.compare(p.size() - 7, 7, ".sc2map") == 0;
}

std::string next_mission_path(const std::string& current_map_path, const std::string& next_map) {
    const std::string current = lower_path(current_map_path);
    const std::string next = lower_path(next_map);
    const std::size_t cut = current.rfind('/'), name = next.rfind('/');
    if (next.empty() || cut == std::string::npos) return std::string();
    return current.substr(0, cut + 1) + next.substr(name == std::string::npos ? 0 : name + 1) + ".sc2map";
}

std::string strip_text_markup(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '<') {
            const std::size_t e = s.find('>', i);
            if (e == std::string::npos) break;
            const std::string tag = s.substr(i, e - i + 1);
            if (tag == "<n/>" || tag == "<n />") out += ' ';
            i = e;
            continue;
        }
        out += s[i] == '\n' || s[i] == '\r' ? ' ' : s[i];
    }
    return out;
}

std::string spoken_text(const std::string& s) {
    std::string out = strip_text_markup(s);
    for (std::size_t at = 0; (at = out.find("[/", at)) != std::string::npos;) {
        const std::size_t end = out.find(']', at);
        if (end == std::string::npos) break;
        const std::string mood = out.substr(at + 2, end - at - 2);
        const std::size_t open = mood.empty() ? std::string::npos : out.rfind("[" + mood, at);
        out.erase(at, end - at + 1);
        if (open == std::string::npos) continue;
        const std::size_t shut = out.find(']', open);
        const std::string level = shut == std::string::npos ? std::string("-") : out.substr(open + 1 + mood.size(), shut - open - 1 - mood.size());
        if (level.find_first_not_of(" 0123456789") != std::string::npos) continue;
        out.erase(open, shut - open + 1);
        at -= shut - open + 1;
    }
    return out;
}

std::unique_ptr<MissionOverlay> MissionOverlay::open(const casc::Storage& store, const data::Catalog& cat,
                                                     const std::string& map_path, const std::string& bank_dir, int difficulty) {
    if (!is_mission_map_path(map_path)) return nullptr;
    const std::string prefix = lower_path(map_path);
    try {
        std::unique_ptr<MissionOverlay> mo(new MissionOverlay());
        mo->map_ = campaign::load_mission_map(store, prefix);
        mo->world_ = build_world(mo->map_, [&cat](const std::string& type, sim::Unit& u) {
            const sim::Fixed x = u.x, y = u.y;
            const int player = u.player;
            try {
                sim::Unit m = make_unit(cat, type, player, x, y);
                m.alive = true;
                u = m;
            } catch (const std::exception&) {
            }
        });
        mo->load_ = campaign::load_mission_script(store, prefix);
        if (!mo->load_.ok()) return nullptr;
        mo->ms_ = std::make_unique<campaign::MissionScript>(mo->load_.compiled.program, mo->world_, mo->map_.objects,
                                                            mo->load_.regions, mo->load_.trigger_strings, 1);
        mo->ms_->attach(mo->load_);
        mo->ms_->set_catalog(&cat);
        if (difficulty > 0) mo->ms_->set_difficulty(difficulty);
        if (!bank_dir.empty()) mo->ms_->set_bank_dir(bank_dir);
        const formats::LoadedMap* map = &mo->map_;
        mo->ms_->set_height_lookup([map](double x, double y) {
            if (map->heightmap_raw.empty()) return 0.0;
            return double(formats::vertex_ground_bilinear(*map, {}, 0.0f, float(x), float(y)));
        });
        if (!mo->ms_->start()) return nullptr;
        return mo;
    } catch (const std::exception&) {
        return nullptr;
    }
}

void MissionOverlay::advance_to(std::int64_t tick) {
    while (tick_ < tick) {
        ++tick_;
        world_.step();
        ms_->step_to(tick_);
    }
}

MsgZone message_zone(int area) {
    if (area == campaign::kAreaError) return MsgZone::Error;
    return area == campaign::kAreaWarning ? MsgZone::Warning : MsgZone::Alert;
}

static void add_spoken_messages(const campaign::MissionScript& ms, int script_player, MissionText& t) {
    constexpr std::int64_t kLife = std::int64_t(kScriptMessageSeconds) * script::Vm::kTicksPerSecond;
    const std::int64_t now = ms.runtime().vm().now();
    for (const campaign::ScriptAlert& a : ms.natives().alerts) {
        const campaign::MessageArea* m = ms.screen_marks().message(a.seq);
        if (!m || !m->spoken() || a.cleared || a.player != script_player || now >= m->tick + kLife) continue;
        t.captions.emplace_back();
        t.captions.back().text = spoken_text(a.message);
        t.captions.back().start_tick = m->tick;
        t.speaker.clear();
        t.caption = t.captions.back().text;
    }
}

MissionText mission_text_of(const campaign::MissionScript& ms, int script_player, bool room) {
    MissionText t;
    for (const std::string& l : ms.overlay_lines()) t.objectives.push_back(strip_text_markup(l));
    for (const campaign::MissionScript::Objective& o : ms.objectives())
        if (!o.destroyed && ms.objective_shown(std::int64_t(&o - ms.objectives().data()) + 1, script_player) && o.state > 0 && !o.name.empty())
            t.objective_rows.push_back({strip_text_markup(o.name), o.primary, o.state});
    campaign::MissionScript::Caption c;
    if (ms.caption(c)) {
        t.speaker = strip_text_markup(c.speaker);
        t.caption = spoken_text(c.text);
    }
    for (const campaign::MissionScript::Caption& k : ms.captions()) {
        const campaign::SpeakerRef face = k.portrait.placed && room ? campaign::SpeakerRef{} : k.window;
        t.captions.push_back({strip_text_markup(k.speaker), spoken_text(k.text), face.unit, face.model, face.animation, k.start_tick, false, ms.screen_marks().scene.game_light});
    }
    add_spoken_messages(ms, script_player, t);
    for (const auto& [id, p] : ms.pings().all()) {
        if (!p.seen_by(script_player)) continue;
        t.marks.push_back({float(p.x.to_double()), float(p.y.to_double()), float(p.scale.to_double()), p.r, p.g, p.b, p.model != campaign::kMinimapPing, {}});
        const auto tip = ms.natives().ping_tooltips.find(id);
        if (tip != ms.natives().ping_tooltips.end()) t.marks.back().tooltip = strip_text_markup(tip->second);
    }
    if (!mission_boards_old()) t.boards = mission_boards_of(ms, script_player);
    return t;
}

MissionText MissionMatch::text() const {
    const int human = game_->human_player();
    return mission_text_of(*ms_, ms_->script_player(human >= 0 ? human : 0), game_->story_view());
}

MissionText MissionOverlay::text() const { return mission_text_of(*ms_); }

bool mission_match_old() {
    const char* e = std::getenv("OMC_MISSION_MATCH_OLD");
    return e && *e && *e != '0';
}

static std::string& bank_root() {
    static std::string root;
    return root;
}

void set_campaign_bank_root(const std::string& profile_dir) { bank_root() = profile_dir; }

std::string campaign_bank_dir() {
    const char* old = std::getenv("OMC_CAMPAIGN_BANK_OLD");
    if (old && *old && *old != '0') return std::string();
    std::filesystem::path dir;
    if (const char* e = std::getenv("OMC_BANK_DIR"); e && *e) dir = e;
    else if (!bank_root().empty()) dir = omc::platform::u8path(bank_root()) / "Banks";
    else return std::string();
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) return std::string();
    std::string out = omc::platform::u8string(dir);
    for (char& c : out)
        if (c == 92) c = 47;
    return out;
}

static std::string campaign_progress_file() {
    const char* old = std::getenv("OMC_CAMPAIGN_PROGRESS_OLD");
    if (old && *old && *old != '0') return std::string();
    const std::string dir = campaign_bank_dir();
    return dir.empty() ? std::string() : dir + "/CampaignProgress.txt";
}

campaign::CompletedSet load_campaign_progress(std::string path) {
    campaign::CompletedSet done;
    if (path.empty()) path = campaign_progress_file();
    if (path.empty()) return done;
    std::ifstream in(omc::platform::u8path(path));
    std::string line;
    while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (!line.empty()) done.insert(line);
    }
    return done;
}

void save_campaign_progress(const campaign::CompletedSet& done) {
    const std::string path = campaign_progress_file();
    if (path.empty()) return;
    std::string body;
    for (const std::string& id : done) body += id + "\n";
    omc::platform::replace_file(omc::platform::u8path(path), body);
}

static std::string& bank_mend_text() {
    static std::string text;
    return text;
}

std::string take_bank_mend() { return std::exchange(bank_mend_text(), std::string()); }

void mend_campaign_banks() {
    const campaign::BankMend did = campaign::mend_banks(campaign_bank_dir());
    if (did == campaign::BankMend::None) return;
    bank_mend_text() = did == campaign::BankMend::Restored ? "A damaged campaign file was found. The campaign goes on from the last good state."
                                                           : "A campaign file is damaged and no older state of it was found.";
    std::fprintf(stderr, "[bank] %s\n", bank_mend_text().c_str());
}

void set_campaign_banks_aside() {
    const std::string dir = campaign_bank_dir();
    if (dir.empty()) return;
    campaign::drop_good_banks(dir);
    namespace fs = std::filesystem;
    std::error_code ec;
    std::vector<fs::path> banks;
    for (fs::directory_iterator it(omc::platform::u8path(dir), ec), end; !ec && it != end; it.increment(ec))
        if (it->is_regular_file(ec) && it->path().extension() == ".bank") banks.push_back(it->path());
    if (banks.empty()) return;
    const fs::path aside = omc::platform::u8path(dir + "/before_new_campaign");
    fs::remove_all(aside, ec);
    fs::create_directories(aside, ec);
    for (const fs::path& b : banks) {
        fs::rename(b, aside / b.filename(), ec);
        if (ec) fs::remove(b, ec);
    }
}

void mark_mission_replay(bool replay) {
    static const bool old = std::getenv("OMC_ARCHIVE_REPLAY_OLD") != nullptr;
    const std::string dir = campaign_bank_dir();
    if (old || dir.empty()) return;
    const std::string file = campaign::bank_file_name(install_ids::kCampaignBank, 1);
    const campaign::BankFiles files = campaign::read_bank_files(dir);
    const campaign::BankFile* f = campaign::find_bank_file(files, file);
    campaign::BankStore bank;
    if (!f || !bank.from_xml(f->text)) return;
    campaign::BankStoreValue* flag = bank.value(install_ids::kCampaignStage, install_ids::kStageIsReplay, true);
    if ((flag->i != 0) == replay) return;
    flag->type = campaign::BankStoreValue::Type::Flag;
    flag->i = replay ? 1 : 0;
    campaign::write_bank_file(dir, file, bank.to_xml());
}

void forget_left_replay() {
    static const bool old = std::getenv("OMC_LEFT_REPLAY_OLD") != nullptr;
    const std::string dir = campaign_bank_dir();
    if (old || dir.empty()) return;
    const std::string file = campaign::bank_file_name(install_ids::kCampaignBank, 1);
    const campaign::BankFiles files = campaign::read_bank_files(dir);
    const campaign::BankFile* f = campaign::find_bank_file(files, file);
    campaign::BankStore bank;
    if (!f || !bank.from_xml(f->text)) return;
    const auto number = [&](const char* key) {
        const campaign::BankStoreValue* v = bank.value(install_ids::kCampaignStage, key, false);
        return v ? v->i : std::int64_t(0);
    };
    const std::int64_t won = number(install_ids::kStageLastWonMission);
    if (!won || !number(install_ids::kStageLastMissionReplay) || number(install_ids::kStageLastMap) == number(install_ids::kStageLastMission)) return;
    const auto put = [&](const char* key, campaign::BankStoreValue::Type type, std::int64_t i) {
        campaign::BankStoreValue* v = bank.value(install_ids::kCampaignStage, key, true);
        v->type = type;
        v->i = i;
    };
    put(install_ids::kStageLastMission, campaign::BankStoreValue::Type::Int, won);
    put(install_ids::kStageLastMissionWon, campaign::BankStoreValue::Type::Flag, 1);
    put(install_ids::kStageLastMissionReplay, campaign::BankStoreValue::Type::Flag, 0);
    campaign::write_bank_file(dir, file, bank.to_xml());
}

int saved_campaign_difficulty() {
    static const bool old = std::getenv("OMC_REPLAY_DIFFICULTY_OLD") != nullptr;
    const std::string dir = campaign_bank_dir();
    if (old || dir.empty()) return 0;
    const campaign::BankFiles files = campaign::read_bank_files(dir);
    const campaign::BankFile* f = campaign::find_bank_file(files, campaign::bank_file_name(install_ids::kCampaignBank, 1));
    campaign::BankStore bank;
    if (!f || !bank.from_xml(f->text)) return 0;
    const campaign::BankStoreValue* v = bank.value(install_ids::kCampaignMisc, install_ids::kMiscDifficulty, false);
    return v && v->i >= 1 && v->i <= 4 ? int(v->i) : 0;
}

static std::string campaign_file(const char* name) {
    const char* old = std::getenv("OMC_CAMPAIGN_PROGRESS_OLD");
    if (old && *old && *old != '0') return std::string();
    const std::string dir = campaign_bank_dir();
    return dir.empty() ? std::string() : dir + "/" + name;
}

std::vector<CampaignRecord> load_campaign_records() {
    std::vector<CampaignRecord> out;
    const std::string path = campaign_file("CampaignRecords.txt");
    if (path.empty()) return out;
    std::ifstream in(omc::platform::u8path(path));
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream fields(line);
        CampaignRecord r;
        if (fields >> r.mission >> r.difficulty >> r.seconds && r.difficulty >= 1 && r.difficulty <= 4) out.push_back(r);
    }
    return out;
}

void add_campaign_record(const std::string& mission, int difficulty, int seconds) {
    const std::string path = campaign_file("CampaignRecords.txt");
    if (path.empty() || mission.empty() || difficulty < 1 || difficulty > 4) return;
    std::vector<CampaignRecord> all = load_campaign_records();
    CampaignRecord now{mission, difficulty, std::max(0, seconds)};
    for (auto it = all.begin(); it != all.end(); ++it)
        if (it->mission == mission && it->difficulty == difficulty) {
            now.seconds = std::min(now.seconds, it->seconds);
            all.erase(it);
            break;
        }
    all.push_back(now);
    std::string body;
    for (const CampaignRecord& r : all) body += r.mission + " " + std::to_string(r.difficulty) + " " + std::to_string(r.seconds) + "\n";
    omc::platform::replace_file(omc::platform::u8path(path), body);
}

std::string load_campaign_room() {
    const std::string path = campaign_file("CampaignRoom.txt");
    if (path.empty()) return {};
    std::ifstream in(omc::platform::u8path(path));
    std::string line;
    std::getline(in, line);
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    return line;
}

void save_campaign_room(const std::string& map_path) {
    const std::string path = campaign_file("CampaignRoom.txt");
    if (!path.empty()) omc::platform::replace_file(omc::platform::u8path(path), map_path + "\n");
}

LeftGame load_left_game() {
    LeftGame left;
    const std::string path = campaign_file("CampaignLeft.txt");
    if (path.empty()) return left;
    std::ifstream in(omc::platform::u8path(path));
    std::error_code ec;
    if (!std::getline(in, left.save) || !std::getline(in, left.map_path) || !std::filesystem::is_regular_file(omc::platform::u8path(left.save), ec)) return {};
    return left;
}

bool keep_left_game(const LeftGame& left) {
    const std::string path = campaign_file("CampaignLeft.txt");
    return !path.empty() && omc::platform::replace_file(omc::platform::u8path(path), left.save + "\n" + left.map_path + "\n");
}

void forget_left_game() {
    std::error_code ec;
    if (const std::string path = campaign_file("CampaignLeft.txt"); !path.empty()) std::filesystem::remove(omc::platform::u8path(path), ec);
}

void forget_left_game_at(const std::string& save) {
    static const bool old = std::getenv("OMC_LOAD_LOSES_GAME_OLD") != nullptr;
    const std::string left = load_left_game().save;
    std::error_code ec;
    if (old || left == save || std::filesystem::equivalent(omc::platform::u8path(left), omc::platform::u8path(save), ec)) forget_left_game();
}

void pay_left_victory() {
    mend_campaign_banks();
    const std::string dir = campaign_bank_dir();
    campaign::RewardNote note;
    if (dir.empty() || campaign::native_switch("OMC_KILLED_VICTORY_OLD") || !campaign::read_reward_note(dir, note)) return;
    const campaign::RewardPaid paid = campaign::pay_reward_note(dir, note);
    if (paid == campaign::RewardPaid::Failed) return;
    if (paid == campaign::RewardPaid::Yes && !note.room.empty()) {
        campaign::forget_room_banks(dir);
        save_campaign_room(note.room);
    }
    campaign::drop_reward_note(dir);
}

std::map<std::string, campaign::CampaignShown> load_campaign_shown(std::string path) {
    std::map<std::string, campaign::CampaignShown> out;
    if (path.empty()) path = campaign_file("CampaignShown.txt");
    if (path.empty()) return out;
    std::ifstream in(omc::platform::u8path(path));
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::vector<std::string> fields(1);
        for (std::size_t i = 0; i < line.size(); ++i) {
            if (line[i] == '\t') fields.emplace_back();
            else if (line[i] == '\\' && i + 1 < line.size()) fields.back() += line[++i] == 'n' ? '\n' : line[i] == 't' ? '\t' : line[i];
            else fields.back() += line[i];
        }
        if (fields.size() == 4 && !fields[0].empty()) out[fields[0]] = {fields[3], fields[2], fields[1] == "1"};
    }
    return out;
}

void save_campaign_shown(const std::map<std::string, campaign::CampaignShown>& shown, std::string path) {
    if (path.empty()) path = campaign_file("CampaignShown.txt");
    if (path.empty()) return;
    const auto field = [](const std::string& s) {
        std::string out;
        for (char c : s) {
            if (c == '\r') continue;
            if (c == '\n') out += "\\n";
            else if (c == '\t') out += "\\t";
            else if (c == '\\') out += "\\\\";
            else out += c;
        }
        return out;
    };
    std::string body;
    for (const auto& [name, s] : shown) body += field(name) + "\t" + (s.finished ? "1" : "0") + "\t" + field(s.image) + "\t" + field(s.text) + "\n";
    omc::platform::replace_file(omc::platform::u8path(path), body);
}

std::shared_ptr<MissionMatch> MissionMatch::open(const casc::Storage& store, const data::Catalog& cat,
                                                 const std::string& map_path, const formats::PlacedObjects& objects,
                                                 MeleeGame& game, int difficulty, const MissionStart& start) {
    if (!is_mission_map_path(map_path)) return nullptr;
    const std::string prefix = lower_path(map_path);
    try {
        std::shared_ptr<MissionMatch> mm(new MissionMatch());
        mm->game_ = &game;
        mm->objects_ = objects;
        mm->load_ = campaign::load_mission_script(store, prefix);
        if (!mm->load_.ok()) return nullptr;
        mm->ms_ = std::make_unique<campaign::MissionScript>(mm->load_.compiled.program, game.world(), mm->objects_,
                                                            mm->load_.regions, mm->load_.trigger_strings, 1);
        mm->ms_->set_player_offset(1);
        const bool record = start.saved || !mission_save_old();
        if (record) mm->start_record(start, difficulty);
        mm->ms_->runtime().set_game_speed(int(game.mission_sample(game.world().tick()).speed));
        mm->store_ = &store;
        mm->faces_ = std::make_unique<render::FaceStage>(face_finder(store, cat.mission_roots()), [from = &store, roots = mm->load_.roots](const std::string& file) {
            for (const std::string& root : roots)
                for (const char* part : {"/enus.sc2assets/", "/base.sc2assets/"}) {
                    try {
                        return from->read_by_name(root + part + file);
                    } catch (const std::exception&) {
                    }
                }
            return std::vector<std::uint8_t>{};
        });
        mm->faces_->warm();
        mm->ms_->attach(mm->load_);
        mm->ms_->prepare_sounds();
        campaign::trace_scene_calls(*mm->ms_);
        mm->ms_->set_catalog(&cat);
        if (const std::string& under = game.mission_hooks().terrain_ambience; !under.empty()) mm->ms_->ambience_track().standard(under, -1);
        if (difficulty > 0) mm->ms_->set_difficulty(difficulty);
        mm->ms_->set_bank_dir(campaign_bank_dir());
        MeleeGame* g = &game;
        mm->ms_->set_height_lookup([g](double x, double y) { return double(g->ground_z_at(float(x), float(y))); });
        std::shared_ptr<std::vector<PendingOrder>> pending = mm->pending_orders_;
        static const bool kEarlyOld = std::getenv("OMC_SCRIPT_EARLY_ORDER_OLD") != nullptr;
        mm->ms_->hold_ability_orders(!kEarlyOld && !g->catalog());
        mm->ms_->set_ability_order([g, pending](std::uint32_t id, const std::string& abil, int cmd, std::uint32_t target, bool has_point,
                                                double x, double y, bool queued) {
            if (!g->catalog() && !kEarlyOld) {
                pending->push_back({id, abil, cmd, target, has_point, x, y, queued});
                return true;
            }
            return g->script_ability_order(id, abil, cmd, target, has_point, sim::Fixed::from_double(x),
                                           sim::Fixed::from_double(y), queued);
        });
        mm->ms_->order_refusals().set_lacks([g](std::uint32_t id, const std::string& abil, int cmd) { return g->script_order_lacks(id, abil, cmd); });
        mm->ms_->order_refusals().set_reason([g](const campaign::OrderRefusals::Asked& a) { return script_refusal(*g, a); });
        mm->ms_->natives().computer_forms.set_body([g](std::uint32_t id, const std::string& abil, const std::string& type) {
            return id < g->world().units().size() && g->script_command_open(id, abil, "Execute")
                       ? std::optional<sim::Unit>(g->research_body(type, g->world().units()[id].player)) : std::nullopt;
        });
        wire_thinking(*mm->ms_, game);
        mm->ms_->natives().computer_forms.set_depot([g](std::uint32_t id, bool down) { return g->human_depot(id, down); });
        mm->ms_->set_card_autocast([g](std::uint32_t id, const std::string& abil, bool on) { return g->script_card_autocast(id, abil, on); });
        mm->ms_->set_player_namer([g](int player) { return g->player_name(player); });
        mm->ms_->set_ability_namer([g](std::uint32_t ability) { return g->ability_name(ability); });
        mm->ms_->set_ability_booker([g](std::uint32_t id, const std::string& abil) {
            if (g->mission_hooks().book_ability) g->mission_hooks().book_ability(id, abil);
        });
        mm->ms_->set_order_released([g](std::uint32_t id) { g->script_order_released(id); });
        mm->ms_->set_actor_message([g](std::uint32_t id, const std::string& actor, const std::string& message) {
            return g->script_actor_message(id, actor, message);
        });
        game.mission_hooks().tell_noise = [live = std::weak_ptr<MissionMatch>(mm)](std::uint32_t unit, const std::string& actor, const std::string& message) {
            if (const std::shared_ptr<MissionMatch> m = live.lock(); m && m->ms_ && m->ms_->heard_sounds()) m->ms_->natives().noise_words.push_back({m->ms_->unit_handle(unit), actor, message});
        };
        mm->ms_->set_point_model([g](const std::string& model) { return g->script_point_create(model); },
                                 [g](std::uint64_t id, const std::string& message) { return g->script_point_send(id, message); });
        mm->ms_->set_doodad_message([g](const std::vector<int>& ids, const std::string& message) {
            return g->script_doodad_message(ids, message);
        });
        mm->ms_->set_attach_point([g](std::uint32_t unit, const std::string& name, double out[3]) { return g->script_attach_point(unit, name, out); });
        if (game.mission_hooks().film_seconds) mm->ms_->set_film_length(game.mission_hooks().film_seconds);
        std::weak_ptr<MissionMatch> weak = mm;
        game.set_conversation_probe([weak] {
            const std::shared_ptr<MissionMatch> live = weak.lock();
            return live && live->ms_ && live->ms_->talking();
        });
        game.set_cinematic_skip([weak] {
            const std::shared_ptr<MissionMatch> live = weak.lock();
            if (!live || !live->ms_ || !live->ms_->skip_cinematic()) return false;
            if (!campaign::native_switch("OMC_SKIP_SELECTION_OLD")) live->take_script_selection();
            return true;
        });
        game.mission_hooks().ramps = [weak](double tick, MissionPresentation& shown) {
            const std::shared_ptr<MissionMatch> live = weak.lock();
            if (!live || !live->ms_) return;
            shown.letterbox = float(live->ms_->presentation().letterbox(tick));
            shown.fade = float(live->ms_->presentation().fade(tick));
            shown.overlay_shown = float(live->ms_->screen_marks().overlay.shown(tick));
        };
        game.mission_hooks().hold.go_on = [weak, g] {
            const std::shared_ptr<MissionMatch> live = weak.lock();
            if (live && live->ms_) live->hear(live->ms_->script_player(std::max(0, g->human_player())));
        };
        if (!SceneAhead::old()) mm->ahead_.list(mm->ms_->runtime().vm().program().strings, mm->load_.roots);
        hear_skips(game.mission_hooks(), mm);
        mm->wire_pointer(mm);
        if (const char* old = std::getenv("OMC_STORY_VIEW_OLD"); (!old || !*old || *old == '0') && is_story_map(store, prefix))
            game.set_story_view(true);
        game.reset_type_anims();
        LogRecorder::Script scripted(record ? game.order_recorder() : nullptr, ReplayPhase::Input);
        if (!mm->ms_->start()) return nullptr;
        mm->camera_seq_ = 0;
        mm->on_tick(game.world().tick());
        PlanHand::join(game, *mm->ms_, mm->objects_, prefix, weak);
        return mm;
    } catch (const std::exception&) {
        return nullptr;
    }
}

void MissionMatch::follow_voice() {
    static const bool old = [] {
        const char* e = std::getenv("OMC_SCRIPT_VOICE_OLD");
        return e && *e && *e != '0';
    }();
    if (old) return;
    campaign::MissionScript::Caption line;
    if (!line_voice_.turn(ms_->captions(), ms_->runtime().vm().now(), line)) return;
    const std::string& sound = line.sound;
    game_->script_sound().stop_voice(voice_);
    drop_held_voice();
    voice_ = sound.empty() ? -1 : game_->play_script_voice(sound, ms_->voice_readers(sound));
    faces_->speak(speakers_of(sound, line.portrait), {formats::face_line_name(ms_->voice_file(sound)), ms_->voice_reader(sound)}, voice_);
}

void MissionMatch::follow_sounds(int script_player) {
    if (const campaign::ScriptSounds* heard = ms_->heard_sounds()) {
        const campaign::MissionScript* ms = ms_.get();
        game_->play_script_sounds(*heard, script_player,
                                  [ms](const std::string& sound, int variation) { return ms->voice_readers(sound, variation); });
    }
}

void MissionMatch::follow_scene(int tick) {
    const campaign::MissionScript::ScriptScene& scene = ms_->scene();
    const bool wanted = !scene.path.empty() && game_->story_view();
    if (scene.seq != scene_seq_) {
        scene_seq_ = scene.seq;
        const auto read = [store = store_, roots = load_.roots, rel = scene.path] { return read_scene_files(*store, roots, rel); };
        if (wanted && store_) game_->want_story_scene({}, read);
        else game_->want_story_scene({});
    }
    if (!wanted) game_->clear_story_scene();
    else game_->set_story_scene_time(double(tick - scene.start_tick) * 1000.0 / double(script::Vm::kTicksPerSecond));
}

void MissionMatch::show_alerts(int script_player) {
    const campaign::NativeState& n = ms_->natives();
    for (const campaign::ScriptAlert& a : n.alerts) {
        if (a.player >= 0 && a.player < 16 && a.player != script_player) continue;
        const std::string text = strip_text_markup(a.message);
        const campaign::MessageArea* area = ms_->screen_marks().message(a.seq);
        if (area && area->spoken()) continue;
        const MsgZone zone = message_zone(area ? area->area : campaign::kAreaAll);
        if (a.seq > alert_seq_ && !a.cleared) {
            game_->script_alert(a.alert, text, a.has_point, float(a.x), float(a.y), zone);
            shown_alerts_.insert(a.seq);
        } else if (a.cleared && shown_alerts_.erase(a.seq)) {
            game_->script_alert_clear(text, zone);
        }
    }
    alert_seq_ = n.alert_seq;
}

void MissionMatch::apply_natives(int script_player) {
    if (ground_seen_ != ms_->ground_seq()) game_->set_script_ground(ms_->ground());
    ground_seen_ = ms_->ground_seq();
    game_->set_script_ground_tick(double(ms_->runtime().vm().now()));
    const campaign::NativeState& n = ms_->natives();
    for (const campaign::RoomChat& c : ms_->room_state().chat)
        if (c.seq > chat_seen_ && script_player >= 0 && (c.players & campaign::player_bit(script_player)))
            game_->hud_chat_send(-1, ChatRecipient::All, strip_text_markup(c.text));
    chat_seen_ = ms_->room_state().chat_seq;
    for (const campaign::GroupJoin& j : ms_->room_state().joins) {
        if (j.seq <= joins_seen_ || j.player != script_player) continue;
        std::vector<std::uint32_t> ids = game_->control_group(j.group);
        ids.push_back(std::uint32_t(j.unit - 1));
        game_->set_control_group(j.group, ids);
    }
    joins_seen_ = ms_->room_state().play_seq;
    game_->mission_hooks().group_follow.reset();
    if (const auto f = ms_->room_state().follows.find(script_player); f != ms_->room_state().follows.end())
        game_->mission_hooks().group_follow = f->second;
    std::optional<CameraRig::Limits> limits;
    if (const auto b = n.camera_bounds.find(script_player); b != n.camera_bounds.end())
        limits = CameraRig::Limits{b->second.x0, b->second.y0, b->second.x1, b->second.y1, b->second.minimap};
    game_->set_script_camera_limits(limits);
    game_->mission_hooks().effects_cleared = n.effects_cleared;
    if (n.color_seq != color_seq_) {
        color_seq_ = n.color_seq;
        std::array<int, 16> slots = map_team_slots();
        for (int p = 0; p < 16; ++p) {
            const int wp = ms_->world_player(p);
            if (n.player_color[std::size_t(p)] >= 0 && wp >= 0 && wp < 16) slots[std::size_t(wp)] = n.player_color[std::size_t(p)];
        }
        set_map_team_slots(slots);
    }
}

bool MissionMatch::take_save_request() {
    const campaign::HubViewState& h = ms_->hub_view();
    if (h.save_requests == save_seen_) return false;
    save_seen_ = h.save_requests;
    return ms_->runtime().vm().now() - h.save_tick <= script::Vm::kTicksPerSecond;
}

void MissionMatch::wire_pointer(const std::shared_ptr<MissionMatch>& self) {
    const char* old = std::getenv("OMC_UNIT_CLICK_EVENT_OLD");
    if (old && *old && *old != '0') return;
    std::weak_ptr<MissionMatch> weak = self;
    game_->mission_hooks().input = ([weak](const MissionInput& in) {
        const std::shared_ptr<MissionMatch> live = weak.lock();
        if (!live) return false;
        const int human = live->game_->human_player();
        const int sp = live->ms_->script_player(human >= 0 ? human : 0);
        if (in.kind == MissionInputKind::HandOrder) return take_hand_order(*live->game_, in);
        if (in.kind == MissionInputKind::TransmissionSkip) return live->ms_->skip_talk(campaign::TalkSkip(in.value));
        if (in.kind == MissionInputKind::PlanetCancel) return live->ms_->cancel_planet_panel();
        if (in.kind == MissionInputKind::PlanetSelect) return live->ms_->select_planet(int(in.id));
        if (in.kind == MissionInputKind::PlanetContact) return live->ms_->press_planet_contact();
        if (in.kind == MissionInputKind::PlanetReady) return live->ms_->planet_panel_ready();
        if (in.kind == MissionInputKind::StoryPanel)
            return live->ms_->story_input(campaign::StoryPanel(in.value & 0xf), campaign::StoryAction((in.value >> 4) & 0xf), std::int32_t(in.id),
                                          in.value >> 8);
        if (in.kind == MissionInputKind::DialogControl) {
            campaign::DialogInput d;
            if (!campaign::decode_dialog_input(std::int32_t(in.id), in.value, in.text, d)) return false;
            live->ms_->dialog_input(d);
            return true;
        }
        if (in.kind == MissionInputKind::PortraitLoaded) {
            campaign::PortraitReport loaded;
            if (!campaign::decode_portrait_report(std::int32_t(in.id), in.value, in.text, loaded)) return false;
            live->ms_->portrait_loaded(loaded);
            return true;
        }
        if (in.kind == MissionInputKind::AbortMission) live->ms_->raise_abort_mission(sp);
        if (in.kind == MissionInputKind::LoadDone) live->ms_->raise_load_done();
        if (in.kind == MissionInputKind::SaveGame) live->ms_->raise_save(in.value != 0);
        if (in.kind == MissionInputKind::Key) live->ms_->raise_key(in.text, in.value, sp);
        if (in.kind == MissionInputKind::MouseButton) live->ms_->raise_mouse(campaign::MouseButton(in.id), in.value != 0, sp);
        if (in.kind == MissionInputKind::CardButton) live->ms_->raise_button(in.text, sp);
        if (in.kind == MissionInputKind::FilmOver) live->ms_->raise_film_over(sp, std::int32_t(in.id), in.value, in.text);
        if (in.kind == MissionInputKind::Look) live->ms_->player_look(double(std::int32_t(in.id)) / 16.0, double(in.value) / 16.0);
        if (in.kind == MissionInputKind::TipSeen) live->ms_->see_tip(std::int64_t(in.id), sp);
        if (in.kind == MissionInputKind::Chat) {
            sim::World& world = live->game_->world();
            if (is_unharmed_code(in.text)) sim::RuleAccess::set_player_unharmed(world, human, !sim::RuleAccess::player_unharmed(world, human));
            live->ms_->chat_message(sp, in.text);
        }
        if (in.kind >= MissionInputKind::AbortMission) return true;
        if (in.kind == MissionInputKind::PlanetLaunch) return live->ms_->launch_planet(int(in.id), in.value);
        if (in.kind == MissionInputKind::UnitClick) live->ms_->raise_unit_click(in.id, sp);
        else if (in.kind == MissionInputKind::UnitHighlight) live->ms_->raise_unit_highlight(in.id, sp, in.value != 0);
        else return false;
        return true;
    });
    game_->mission_hooks().time_held = ([weak] {
        const std::shared_ptr<MissionMatch> live = weak.lock();
        if (!live) return false;
        const int human = live->game_->human_player();
        return live->ms_->question_holds_time(live->ms_->script_player(human >= 0 ? human : 0));
    });
    game_->mission_hooks().wants_key = ([weak](const std::string& key, int modifiers) {
        const std::shared_ptr<MissionMatch> live = weak.lock();
        if (!live) return false;
        const int human = live->game_->human_player();
        return live->ms_->wants_key(key, modifiers, live->ms_->script_player(human >= 0 ? human : 0));
    });
    game_->mission_hooks().wants_mouse = ([weak](std::uint32_t button, bool down) {
        const std::shared_ptr<MissionMatch> live = weak.lock();
        if (!live) return false;
        const int human = live->game_->human_player();
        return live->ms_->wants_mouse(campaign::MouseButton(button), down, live->ms_->script_player(human >= 0 ? human : 0));
    });
    game_->mission_hooks().wants_look = ([weak](double x, double y) {
        const std::shared_ptr<MissionMatch> live = weak.lock();
        return live && live->ms_->wants_look(x, y);
    });
    game_->mission_hooks().wants_button = ([weak](const std::string& face) {
        const std::shared_ptr<MissionMatch> live = weak.lock();
        if (!live) return false;
        const int human = live->game_->human_player();
        return live->ms_->wants_button(face, live->ms_->script_player(human >= 0 ? human : 0));
    });
    game_->mission_hooks().button_lit = ([weak](const std::string& face, const std::string& ability, int index) {
        const std::shared_ptr<MissionMatch> live = weak.lock();
        if (!live) return false;
        const int human = live->game_->human_player();
        return live->ms_->button_lit(live->ms_->script_player(human >= 0 ? human : 0), face, ability, index);
    });
    game_->mission_hooks().unit_cursor = ([weak](std::uint32_t unit) {
        const std::shared_ptr<MissionMatch> live = weak.lock();
        return live ? live->ms_->unit_cursor(unit) : std::string();
    });
    game_->mission_hooks().cursorable = ([weak](std::uint32_t unit) {
        const std::shared_ptr<MissionMatch> live = weak.lock();
        return !live || live->ms_->unit_cursorable(unit);
    });
    game_->mission_hooks().labelled = ([weak](std::uint32_t unit) {
        const std::shared_ptr<MissionMatch> live = weak.lock();
        if (!live) return false;
        const int human = live->game_->human_player();
        return live->ms_->wants_unit_highlight(unit, live->ms_->script_player(human >= 0 ? human : 0));
    });
    game_->mission_hooks().hears_click = ([weak](std::uint32_t unit) {
        const std::shared_ptr<MissionMatch> live = weak.lock();
        if (!live || !live->ms_->unit_cursorable(unit)) return false;
        const int human = live->game_->human_player();
        return live->ms_->wants_unit_click(unit, live->ms_->script_player(human >= 0 ? human : 0));
    });
    game_->mission_hooks().pointer = ([weak](std::uint32_t unit, bool click) {
        const std::shared_ptr<MissionMatch> live = weak.lock();
        if (!live) return;
        MeleeGame& g = *live->game_;
        const int human = g.human_player();
        const int sp = live->ms_->script_player(human >= 0 ? human : 0);
        if (unit != live->hovered_) {
            if (live->hovered_ != sim::kNoTarget && live->ms_->wants_unit_highlight(live->hovered_, sp))
                g.mission_input({MissionInputKind::UnitHighlight, live->hovered_, 0});
            live->hovered_ = unit;
            if (unit != sim::kNoTarget && live->ms_->wants_unit_highlight(unit, sp))
                g.mission_input({MissionInputKind::UnitHighlight, unit, 1});
        }
        if (click && unit != sim::kNoTarget && live->ms_->wants_unit_click(unit, sp))
            g.mission_input({MissionInputKind::UnitClick, unit, 1});
    });
}

void MissionMatch::play_on() {
    ended_ = false;
    game_->set_outcome(MatchResult::Outcome::Ongoing);
}

void MissionMatch::take_script_selection() {
    if (ms_->selection_seq() == selection_seq_) return;
    selection_seq_ = ms_->selection_seq();
    const int human = game_->human_player();
    std::vector<std::uint32_t> sel;
    const sim::World& w = game_->world();
    for (std::int64_t h : ms_->selection(ms_->script_player(human >= 0 ? human : 0)))
        if (h > 0 && std::size_t(h - 1) < w.units().size() && w.units()[std::size_t(h - 1)].alive) sel.push_back(std::uint32_t(h - 1));
    game_->set_selection(std::move(sel));
}

void MissionMatch::trace_scene(int player) {
    const auto drawn = [this](campaign::SceneState& s, const std::map<std::size_t, std::string>& names) {
        const render::CameraControl& c = game_->camera_control();
        char b[160];
        if (!game_->story_view()) {
            std::snprintf(b, sizeof b, "%.1f %.1f distance %.1f pitch %.2f yaw %.2f roll %.2f view %.3f", c.focus.x, c.focus.y, c.distance, c.pitch, c.yaw, c.roll, c.fovy);
            s["camera seen"] = b;
        }
        std::uint64_t last = 0;
        for (const auto& pose : game_->pick_poses()) last = std::max(last, pose.frame);
        for (std::size_t i = 0; i < game_->pick_poses().size(); ++i) {
            const auto& pose = game_->pick_poses()[i];
            const auto name = names.find(i);
            if (!pose.model || pose.frame != last || name == names.end()) continue;
            std::snprintf(b, sizeof b, "clip %d tint %.3f %.3f %.3f opacity %.3f", pose.seq, pose.tint[0], pose.tint[1], pose.tint[2], pose.opacity);
            s["drawn " + name->second] = b;
        }
    };
    scene_trace_.step(*ms_, game_->world(), player, drawn, [this] { return game_->mission_input({MissionInputKind::CinematicSkip}); });
}

void MissionMatch::on_tick(int tick) {
    const MissionSample& seen = game_->mission_sample(tick);
    const int human = game_->human_player();
    const int sp = ms_->script_player(human >= 0 ? human : 0);
    {
        std::vector<std::int64_t> handles;
        for (std::uint32_t id : seen.selection) handles.push_back(ms_->unit_handle(id));
        ms_->observe_selection(sp, handles);
    }
    if (game_->catalog()) ms_->hold_ability_orders(false);
    if (!pending_orders_->empty() && game_->catalog()) {
        std::vector<PendingOrder> due;
        due.swap(*pending_orders_);
        for (const PendingOrder& p : due)
            ms_->give_ability_order(p.id, p.ability, p.cmd, p.target, p.has_point, p.x, p.y, p.queued);
    }
    ms_->runtime().set_game_speed(seen.speed);
    take_vision();
    ms_->step_to(tick);
    if (script::ScriptRuntime& rt = ms_->runtime(); rt.speed_request() >= 0 && game_->script_speed()) {
        game_->take_script_speed(rt.speed_request());
        rt.clear_speed_request();
    }
    take_script_selection();
    show(tick, sp);
}

void MissionMatch::show(int tick, int sp) {
    {
        const campaign::MissionScript::Presentation& p = ms_->presentation();
        MissionPresentation mp;
        mp.input_locked = p.cinematic;
        mp.camera_locked = ms_->natives().camera_locked.count(sp) != 0;
        mp.console_hidden = !campaign::console_shown(*ms_, tick);
        mp.letterbox = float(p.letterbox(double(tick)));
        mp.fade = float(p.fade(double(tick)));
        mp.fade_r = static_cast<unsigned char>(std::lround(std::clamp(p.fade_r, 0.0, 1.0) * 255.0));
        mp.fade_g = static_cast<unsigned char>(std::lround(std::clamp(p.fade_g, 0.0, 1.0) * 255.0));
        mp.fade_b = static_cast<unsigned char>(std::lround(std::clamp(p.fade_b, 0.0, 1.0) * 255.0));
        mp.world_hidden = !p.world_visible;
        mp.overlay = ms_->screen_marks().overlay.image;
        mp.overlay_shown = float(ms_->screen_marks().overlay.shown(double(tick)));
        game_->mission_hooks().cursor_hidden = !p.cursor_visible;
        game_->mission_hooks().cursor_rest.seconds = ms_->screen_marks().scene.cursor_rest;
        game_->mission_hooks().scene_rings(p.cinematic);
        mp.resources_hidden = !ms_->ui_frame_shown(sp, "c_syncFrameTypeResourcePanel", 6);
        mp.supply_hidden = !ms_->ui_frame_shown(sp, "c_syncFrameTypeSupply", 5);
        static const bool frames_old = hud_switch_set("OMC_UI_FRAMES_ALL_OLD");
        if (!frames_old) mp.frames_hidden = hidden_ui_frames([&](const char* name) { return ms_->ui_frame_shown(sp, name, -1); });
        mp.menu_bar_named = ms_->ui_frame_named(sp, "c_syncFrameTypeMenuBar");
        if (game_->story_view()) mp.console_hidden = mp.resources_hidden = mp.supply_hidden = true;
        for (const auto& [handle, bar] : ms_->room_state().bars)
            mp.duration_bars[std::uint32_t(handle - 1)] = float(bar.left(double(ms_->runtime().vm().now())));
        for (const std::int64_t handle : ms_->room_state().forced_bars) mp.forced_bars.insert(std::uint32_t(handle - 1));
        game_->set_mission_presentation(mp);
    }
    trace_scene(sp);
    apply_natives(sp);
    game_->mission_hooks().menu_items = ms_->screen_marks().scene.items;
    game_->mission_hooks().room = ms_->room_state();
    game_->mission_hooks().speaking = ms_->speaking_units(sp);
    game_->mission_hooks().ring_flashes = ms_->hub_view().screens.ring_flashes;
    game_->mission_hooks().take_tips(ms_->hub_view().screens, sp);
    game_->mission_hooks().ask_help(ms_->hub_view().screens, sp, std::int64_t(ms_->runtime().vm().now()));
    game_->mission_hooks().room_tick = double(ms_->runtime().vm().now());
    prepare_faces();
    follow_scene(tick);
    if (ms_->type_anim_seq() != anim_seq_ && game_->script_type_anims(ms_->type_anims())) anim_seq_ = ms_->type_anim_seq();
    const campaign::RoomState& room = ms_->room_state();
    const auto lift = room.smoothing.find(sp);
    game_->mission_hooks().smooth_height = lift == room.smoothing.end() || lift->second;
    const auto upright = room.fov_upright.find(sp);
    game_->mission_hooks().fov_upright = upright == room.fov_upright.end() || upright->second;
    const auto asked = room.cameras.find(sp);
    if (sp != 1 && asked != room.cameras.end() && asked->second.seq != room_camera_seq_) {
        room_camera_seq_ = asked->second.seq;
        if (game_->story_view()) game_->set_story_model_unit(std::uint32_t(asked->second.unit - 1), asked->second.camera);
        game_->mission_hooks().hold.cut = true;
    }
    const campaign::MissionScript::CameraRequest& cr = ms_->camera_request();
    if (!game_->story_view() && !ms_->camera_steps().steps().empty() && !campaign::native_switch("OMC_SCRIPT_GLIDE_OLD")) {
        camera_seq_ = cr.seq;
        game_->mission_hooks().camera_steps = &ms_->camera_steps();
    }
    if (sp != 1 && ms_->room_rules() && cr.model_unit > 0) camera_seq_ = cr.seq;
    if (cr.seq != camera_seq_) {
        camera_seq_ = cr.seq;
        if (game_->story_view()) {
            const bool by_model = cr.model_unit > 0;
            game_->mission_hooks().hold.cut = by_model;
            game_->set_story_model_unit(by_model ? std::uint32_t(cr.model_unit - 1) : sim::kNoTarget, cr.model_camera);
            if (!by_model) game_->set_story_camera(float(cr.x), float(cr.y), cr.values);
        } else game_->focus_camera(float(cr.x), float(cr.y));
    }
    if (!game_->hold_for_models()) hear(sp);
    if (!ended_) {
        const int o = ms_->game_over_outcome();
        if (o != 0) {
            ended_ = true;
            game_->set_outcome(o == 1 ? MatchResult::Outcome::Victory : MatchResult::Outcome::Defeat);
        }
    }
}

static constexpr float kLetterboxAspect = 2.35f;
static constexpr float kLetterboxInner = 28.0f / 30.0f;

bool MeleeGame::presentation_draw(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out,
                                  bool under_console, bool over_portrait) {
    const MissionPresentation& p = presentation_;
    const int w = int(view_w), h = int(view_h);
    if (p.world_hidden && !over_portrait) draw::fill_a(out, view_w, view_h, 0, 0, w, h, 0, 0, 0, 255);
    if (p.fade > 0.0f)
        draw::fill_a(out, view_w, view_h, 0, 0, w, h, p.fade_r, p.fade_g, p.fade_b,
                     std::uint8_t(std::clamp(p.fade, 0.0f, 1.0f) * 255.0f + 0.5f));
    if (p.overlay_shown > 0.0f && !p.overlay.empty() && ui_store_) {
        if (!help_glue_) help_glue_ = std::make_unique<RetailGlue>(*ui_store_);
        if (const ui::PaintImage im = help_glue_->ready() ? help_glue_->image(p.overlay) : ui::PaintImage{}; im.ok())
            draw::blit_fit(out, view_w, view_h, 0, 0, w, h, im.rgba->data(), im.w, im.h, draw::Fit::Cover, 0.0f,
                           std::uint8_t(std::clamp(p.overlay_shown, 0.0f, 1.0f) * 255.0f + 0.5f));
    }
    if (under_console) return true;
    if (p.console_hidden || over_portrait) mission_text_draw(view_w, view_h, out, false);
    if (p.letterbox > 0.0f) {
        static const bool aspect_old = std::getenv("OMC_LETTERBOX_ASPECT_OLD") != nullptr;
        const float world_h = aspect_old ? std::min(float(h), float(w) / kLetterboxAspect) : float(h) * kLetterboxInner;
        const int bar = int((float(h) - world_h) * 0.5f * std::clamp(p.letterbox, 0.0f, 1.0f) + 0.5f);
        if (bar > 0) {
            draw::fill_a(out, view_w, view_h, 0, 0, w, bar, 0, 0, 0, 255);
            draw::fill_a(out, view_w, view_h, 0, h - bar, w, h, 0, 0, 0, 255);
        }
    }
    return true;
}

void MeleeGame::mission_subtitles(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out,
                                  const std::vector<MissionCaption>& captions) {
    if (mission_view_.hooks.subtitle_hidden) return;
    if (const std::optional<HudRect>& box = mission_view_.hooks.subtitle_box) {
        subtitles_draw(out, view_w, view_h, subtitle_layout(captions, box->x0, box->x1, box->y1, view_h), true);
        return;
    }
    if (!mission_hud_old()) {
        subtitles_draw(out, view_w, view_h, subtitle_stack(captions, view_w, view_h), true);
        return;
    }
    const ConsolePanel console = console_view();
    const ConsolePanel* cp = console_tex_.ok() ? &console : nullptr;
    const HudRect panel = hud_unit_panel_rect(view_w, view_h, cp);
    const int gap = mission_hud_px(view_h, mission_hud::kSubtitlePanelGap);
    const int x1 = std::max(panel.x1, hud_command_cell(view_w, view_h, 0, cp).x0 - gap);
    int top = cp ? panel.y0 : std::min(panel.y0, int(view_h) - hud_panel_height(view_h));
    auto clear_of = [&](int tx0, int ty0, int tx1) {
        if (tx1 > tx0 && tx0 < x1 && tx1 > panel.x0) top = std::min(top, ty0);
    };
    clear_of(hud_empty_group_tab_.x0, hud_empty_group_tab_.y0, hud_empty_group_tab_.x1);
    for (const HudGroupButton& b : hud_group_buttons_) clear_of(b.rect.x0, b.rect.y0, b.rect.x1);
    subtitles_draw(out, view_w, view_h, subtitle_layout(captions, panel.x0, x1, top - gap, view_h));
}

void MeleeGame::mission_text_draw(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out,
                                  bool objectives) {
    mission_view_.objectives_bottom = 0;
    if (!mission_view_.text) return;
    MissionText t = mission_view_.text(world_.tick());
    const bool rows_old = hud_switch_set("OMC_MISSION_OBJECTIVES_OLD");
    if (!objectives || !rows_old) t.objectives.clear();
    if (presentation_.hides(UiFrame::Objectives)) {
        t.objectives.clear();
        t.objective_rows.clear();
        t.boards.clear();
    }
    if (objectives && !rows_old && !presentation_.console_hidden && !t.boards.empty()) {
        if (!help_glue_ && ui_store_) help_glue_ = std::make_unique<RetailGlue>(*ui_store_);
        const platform::ScreenCover cover = platform::screen_cover();
        const MissionBoardRoom room{ui_scale(), std::max(hud_.edges.top_right, int(std::ceil(cover.right * float(view_w)))), int(std::ceil(cover.bottom * float(view_h))), mission_view_.hooks.dialog_boxes};
        mission_boards_draw(out, view_w, view_h, mission_board_layout(t.boards, view_w, view_h, room),
                            [this](const std::string& path) { return help_glue_ && help_glue_->ready() ? help_glue_->image(path) : ui::PaintImage{}; });
    }
    if (objectives && !rows_old) {
        objectives_draw(out, view_w, view_h, t.objective_rows, cat_ ? &cat_->strings() : nullptr, hud_.edges.top_left);
        const std::vector<ObjectiveLine> shown = objective_layout(t.objective_rows, view_h);
        if (!shown.empty()) mission_view_.objectives_bottom = shown.back().text_y + mission_hud_px(view_h, mission_hud::kObjectivesLineStep);
    }
    if (t.caption != mission_view_.caption_text) {
        mission_view_.caption_text = t.caption;
        mission_view_.caption_tick = world_.tick();
    }
    mission_view_.caption_shown = t.caption;
    const int sc = view_h >= 900 ? 2 : 1;
    const int lh = ui::kFontH * sc + 4 * sc;
    const int pad = 6 * sc;
    if (!t.objectives.empty()) {
        int tw = draw::text_w("Objectives", sc);
        for (const std::string& l : t.objectives) tw = std::max(tw, draw::text_w(l, sc));
        const int x0 = 8 * sc, y0 = int(view_h) / 8;
        const int x1 = x0 + tw + pad * 2, y1 = y0 + pad * 2 + lh * int(t.objectives.size() + 1);
        draw::fill_a(out, view_w, view_h, x0, y0, x1, y1, 8, 12, 20, 170);
        draw::text(out, view_w, view_h, x0 + pad, y0 + pad, "Objectives", sc, 240, 210, 120);
        for (std::size_t i = 0; i < t.objectives.size(); ++i) {
            const std::string& l = t.objectives[i];
            const bool done = l.rfind("[x]", 0) == 0, failed = l.rfind("[-]", 0) == 0;
            draw::text(out, view_w, view_h, x0 + pad, y0 + pad + lh * int(i + 1), l, sc, done ? 120 : failed ? 220 : 225,
                       done ? 220 : failed ? 110 : 232, done ? 120 : failed ? 100 : 240);
        }
    }
    const bool portrait_old = hud_switch_set("OMC_MISSION_PORTRAIT_OLD");
    const bool side_portrait = !presentation_.scene_on(mission_view_.story_view) || hud_switch_set("OMC_SCENE_PORTRAIT_OLD");
    if (mission_hud_old()) t.captions.clear();
    if (t.captions.empty() && !t.caption.empty()) {
        t.captions.emplace_back();
        t.captions.back().speaker = t.speaker;
        t.captions.back().text = t.caption;
    }
    if (!portrait_old && !presentation_.console_hidden) {
        if (side_portrait) mission_portrait_window(view_w, view_h, out, mission_portrait_rect(view_h, hud_.edges.left), t.captions);
        mission_subtitles(view_w, view_h, out, t.captions);
        return;
    }
    if (presentation_.console_hidden && !objectives && !t.speaker.empty() && ui_store_ && !portrait_old && !film_caption_old()) {
        if (!help_glue_) help_glue_ = std::make_unique<RetailGlue>(*ui_store_);
        if (help_glue_->ready()) {
            const RetailGlue::SkinScope skin(*help_glue_, ui::layout_race_suffix(human_race()));
            const HudRect in = film_portrait_picture(view_h);
            for (auto it = t.captions.rbegin(); it != t.captions.rend() && side_portrait; ++it) {
                const MissionPortraitImage image = mission_portrait_image(*it, in.w(), in.h());
                if (!image.ok() && face_comes(image)) break;
                if (!image.ok()) continue;
                film_portrait_draw(help_glue_->image("@@UI/PortraitBorder"), image, out, view_w, view_h);
                break;
            }
            const bool elsewhere = mission_view_.hooks.subtitle_hidden || (mission_view_.hooks.subtitle_box && !campaign::native_switch("OMC_WINDOW_SUBTITLE_OLD"));
            if (!elsewhere) film_subtitles_draw(*help_glue_, t.captions, out, view_w, view_h);
            return;
        }
    }
    if (t.caption.empty() || !player_options().subtitles) return;
    const int max_w = int(view_w) * 3 / 5;
    std::vector<std::string> lines;
    std::string cur;
    std::size_t i = 0;
    while (i < t.caption.size()) {
        std::size_t j = t.caption.find(' ', i);
        if (j == std::string::npos) j = t.caption.size();
        const std::string word = t.caption.substr(i, j - i);
        const std::string next = cur.empty() ? word : cur + " " + word;
        if (!cur.empty() && draw::text_w(next, sc) > max_w) {
            lines.push_back(cur);
            cur = word;
        } else {
            cur = next;
        }
        i = j + 1;
    }
    if (!cur.empty()) lines.push_back(cur);
    const bool has_speaker = !t.speaker.empty();
    int tw = has_speaker ? draw::text_w(t.speaker, sc) : 0;
    for (const std::string& l : lines) tw = std::max(tw, draw::text_w(l, sc));
    const int rows = int(lines.size()) + (has_speaker ? 1 : 0);
    if (!objectives && presentation_.console_hidden) {
        const float k = float(view_h) / ref_height();
        const int cx = int(20.0f * k + 0.5f);
        int cy = int(view_h) - int(180.0f * k + 0.5f) - lh * rows;
        if (has_speaker) {
            if (!portrait_old && side_portrait) mission_portrait_window(view_w, view_h, out, mission_portrait_rect_above(view_h, cy), t.captions);
            draw::text(out, view_w, view_h, cx, cy, t.speaker, sc, 240, 210, 120);
            cy += lh;
        }
        static const bool writeout_old = [] {
            const char* e = std::getenv("OMC_CAPTION_WRITEOUT_OLD");
            return e && *e && *e != '0';
        }();
        std::size_t total = 0;
        for (const std::string& l : lines) total += l.size();
        std::size_t budget = total;
        if (!writeout_old) {
            const double ms = double(world_.tick() - mission_view_.caption_tick) * 1000.0 / double(sim::World::kTicksPerSecond);
            budget = std::size_t(double(total) * std::clamp(ms / 1500.0, 0.0, 1.0));
        }
        mission_view_.caption_shown.clear();
        for (const std::string& l : lines) {
            std::size_t n = std::min(budget, l.size());
            while (n < l.size() && n > 0 && (static_cast<unsigned char>(l[n]) & 0xC0) == 0x80) ++n;
            budget -= std::min(budget, n);
            const std::string part = l.substr(0, n);
            if (!mission_view_.caption_shown.empty() && !part.empty()) mission_view_.caption_shown += ' ';
            mission_view_.caption_shown += part;
            if (!part.empty()) draw::text(out, view_w, view_h, cx, cy, part, sc, 235, 240, 250);
            cy += lh;
        }
        return;
    }
    const int x0 = (int(view_w) - tw) / 2 - pad, x1 = x0 + tw + pad * 2;
    const int y1 = int(view_h) * 7 / 10, y0 = y1 - pad * 2 - lh * rows;
    draw::fill_a(out, view_w, view_h, x0, y0, x1, y1, 8, 12, 20, 170);
    int y = y0 + pad;
    if (has_speaker) {
        draw::text(out, view_w, view_h, x0 + pad, y, t.speaker, sc, 240, 210, 120);
        y += lh;
    }
    for (const std::string& l : lines) {
        draw::text(out, view_w, view_h, (int(view_w) - draw::text_w(l, sc)) / 2, y, l, sc, 235, 240, 250);
        y += lh;
    }
}

}
