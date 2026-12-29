#include "omc/app/mission_overlay.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "omc/app/hud_mission_ui.hpp"
#include "omc/rules/map_world.hpp"
#include "omc/app/melee_game.hpp"
#include "omc/app/overlay_draw.hpp"
#include "omc/rules/spawn.hpp"
#include "omc/campaign/mission_load.hpp"
#include "omc/casc/storage.hpp"
#include "omc/data/catalog.hpp"
#include "omc/platform/file.hpp"
#include "omc/ui/font.hpp"

namespace omc::app {

namespace {

std::string lower_path(const std::string& s) {
    std::string out = s;
    for (char& c : out) c = c == '\\' ? '/' : char(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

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

bool is_story_map(const casc::Storage& store, const std::string& map_path) {
    if (!is_mission_map_path(map_path)) return false;
    const std::string prefix = lower_path(map_path);
    try {
        store.read_by_name(prefix + "/MapInfo");
    } catch (const std::exception&) {
        return false;
    }
    try {
        store.read_by_name(prefix + "/t3HeightMap");
    } catch (const std::exception&) {
        return true;
    }
    return false;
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

MissionText mission_text_of(const campaign::MissionScript& ms, int script_player) {
    MissionText t;
    for (const std::string& l : ms.overlay_lines()) t.objectives.push_back(strip_text_markup(l));
    for (const campaign::MissionScript::Objective& o : ms.objectives())
        if (!o.destroyed && o.shown && o.state > 0 && !o.name.empty())
            t.objective_rows.push_back({strip_text_markup(o.name), o.primary, o.state});
    campaign::MissionScript::Caption c;
    if (ms.caption(c)) {
        t.speaker = strip_text_markup(c.speaker);
        t.caption = strip_text_markup(c.text);
    }
    for (const campaign::MissionScript::Caption& k : ms.captions())
        t.captions.push_back({strip_text_markup(k.speaker), strip_text_markup(k.text), k.portrait.unit, k.portrait.model, k.portrait.animation,
                              k.start_tick});
    for (const campaign::MissionPing& p : ms.pings().shown(script_player))
        t.marks.push_back({float(p.x.to_double()), float(p.y.to_double()), float(p.scale.to_double()), p.r, p.g, p.b});
    return t;
}

MissionText MissionMatch::text() const {
    const int human = game_->human_player();
    return mission_text_of(*ms_, ms_->script_player(human >= 0 ? human : 0));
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

campaign::CompletedSet load_campaign_progress() {
    campaign::CompletedSet done;
    const std::string path = campaign_progress_file();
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
    const std::string tmp = path + ".tmp";
    {
        std::ofstream out(omc::platform::u8path(tmp), std::ios::trunc);
        if (!out) return;
        for (const std::string& id : done) out << id << "\n";
        if (!out) return;
    }
    std::error_code ec;
    std::filesystem::rename(omc::platform::u8path(tmp), omc::platform::u8path(path), ec);
}

void set_campaign_banks_aside() {
    const std::string dir = campaign_bank_dir();
    if (dir.empty()) return;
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

static std::string campaign_file(const char* name) {
    const char* old = std::getenv("OMC_CAMPAIGN_PROGRESS_OLD");
    if (old && *old && *old != '0') return std::string();
    const std::string dir = campaign_bank_dir();
    return dir.empty() ? std::string() : dir + "/" + name;
}

static void replace_file(const std::string& path, const std::string& body) {
    const std::string tmp = path + ".tmp";
    {
        std::ofstream out(omc::platform::u8path(tmp), std::ios::trunc);
        if (!out) return;
        out << body;
        if (!out) return;
    }
    std::error_code ec;
    std::filesystem::rename(omc::platform::u8path(tmp), omc::platform::u8path(path), ec);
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
    replace_file(path, body);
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
    if (!path.empty()) replace_file(path, map_path + "\n");
}

std::map<std::string, campaign::CampaignShown> load_campaign_shown() {
    std::map<std::string, campaign::CampaignShown> out;
    const std::string path = campaign_file("CampaignShown.txt");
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

void save_campaign_shown(const std::map<std::string, campaign::CampaignShown>& shown) {
    const std::string path = campaign_file("CampaignShown.txt");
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
    replace_file(path, body);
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
        mm->ms_->attach(mm->load_);
        mm->ms_->set_catalog(&cat);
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
        mm->ms_->set_player_namer([g](int player) { return g->player_name(player); });
        mm->ms_->set_ability_namer([g](std::uint32_t ability) { return g->ability_name(ability); });
        mm->ms_->set_order_released([g](std::uint32_t id) { g->script_order_released(id); });
        mm->ms_->set_actor_message([g](std::uint32_t id, const std::string& actor, const std::string& message) {
            return g->script_actor_message(id, actor, message);
        });
        mm->ms_->set_point_model([g](const std::string& model) { return g->script_point_create(model); },
                                 [g](std::uint64_t id, const std::string& message) { return g->script_point_send(id, message); });
        mm->ms_->set_doodad_message([g](const std::vector<int>& ids, const std::string& message) {
            return g->script_doodad_message(ids, message);
        });
        mm->ms_->set_attach_point([g](std::uint32_t unit, const std::string& name, double out[3]) { return g->script_attach_point(unit, name, out); });
        std::weak_ptr<MissionMatch> weak = mm;
        game.set_conversation_probe([weak] {
            const std::shared_ptr<MissionMatch> live = weak.lock();
            return live && live->ms_ && live->ms_->talking();
        });
        game.set_cinematic_skip([weak] {
            const std::shared_ptr<MissionMatch> live = weak.lock();
            return live && live->ms_ && live->ms_->skip_cinematic();
        });
        mm->wire_pointer(mm);
        if (const char* old = std::getenv("OMC_STORY_VIEW_OLD"); (!old || !*old || *old == '0') && is_story_map(store, prefix))
            game.set_story_view(true);
        game.reset_type_anims();
        LogRecorder::Script scripted(record ? game.order_recorder() : nullptr, ReplayPhase::Input);
        if (!mm->ms_->start()) return nullptr;
        mm->camera_seq_ = 0;
        mm->on_tick(game.world().tick());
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
    std::string sound, key;
    for (const campaign::MissionScript::Caption& c : ms_->captions())
        if (!c.sound.empty()) {
            sound = c.sound;
            key = c.sound + "@" + std::to_string(c.start_tick);
        }
    if (key == voice_key_) return;
    game_->stop_script_voice(voice_);
    voice_key_ = key;
    voice_ = sound.empty() ? -1 : game_->play_script_voice("script:" + sound, ms_->voice_bytes(sound));
}

void MissionMatch::follow_sounds(int script_player, int tick) {
    if (const campaign::ScriptSounds* heard = ms_->heard_sounds()) {
        const campaign::MissionScript* ms = ms_.get();
        game_->play_script_sounds(*heard, script_player,
                                  [ms](const std::string& sound, int variation) { return ms->voice_bytes(sound, variation); });
    }
    const campaign::MissionScript::ScriptScene& scene = ms_->scene();
    const bool wanted = !scene.path.empty() && game_->story_view();
    if (scene.seq != scene_seq_) {
        scene_seq_ = scene.seq;
        game_->clear_story_scene();
        if (wanted && store_) {
            std::string rel = scene.path;
            std::replace(rel.begin(), rel.end(), '\\', '/');
            for (const std::string& root : load_.roots) {
                try {
                    if (game_->set_story_scene(store_->read_by_name(root + "/" + rel))) break;
                } catch (const std::exception&) {
                }
            }
        }
    }
    if (!wanted) game_->clear_story_scene();
    else game_->set_story_scene_time(double(tick - scene.start_tick) * 1000.0 / double(script::Vm::kTicksPerSecond));
}

void MissionMatch::apply_natives(int script_player) {
    const campaign::NativeState& n = ms_->natives();
    for (const campaign::ScriptAlert& a : n.alerts) {
        if (a.player >= 0 && a.player < 16 && a.player != script_player) continue;
        const std::string text = strip_text_markup(a.message);
        if (a.seq > alert_seq_ && !a.cleared) {
            game_->script_alert(a.alert, text, a.has_point, float(a.x), float(a.y));
            shown_alerts_.insert(a.seq);
        } else if (a.cleared && shown_alerts_.erase(a.seq)) {
            game_->script_alert_clear(text);
        }
    }
    alert_seq_ = n.alert_seq;
    for (const campaign::RoomChat& c : ms_->room_state().chat)
        if (c.seq > chat_seen_ && script_player >= 0 && (c.players & campaign::player_bit(script_player)))
            game_->hud_chat_send(-1, ChatRecipient::All, strip_text_markup(c.text));
    chat_seen_ = ms_->room_state().chat_seq;
    std::optional<CameraRig::Limits> limits;
    if (const auto b = n.camera_bounds.find(script_player); b != n.camera_bounds.end())
        limits = CameraRig::Limits{b->second.x0, b->second.y0, b->second.x1, b->second.y1, b->second.minimap};
    game_->set_script_camera_limits(limits);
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
        if (in.kind == MissionInputKind::TransmissionSkip) return live->ms_->skip_talk();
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
        if (in.kind == MissionInputKind::AbortMission) live->ms_->raise_abort_mission(sp);
        if (in.kind == MissionInputKind::LoadDone) live->ms_->raise_load_done();
        if (in.kind == MissionInputKind::Key) live->ms_->raise_key(in.text, in.value, sp);
        if (in.kind == MissionInputKind::TipSeen) live->ms_->see_tip(std::int64_t(in.id), sp);
        if (in.kind == MissionInputKind::Chat) live->ms_->chat_message(sp, in.text);
        if (in.kind >= MissionInputKind::AbortMission) return true;
        if (in.kind == MissionInputKind::PlanetLaunch) return live->ms_->launch_planet(int(in.id), in.value);
        if (in.kind == MissionInputKind::UnitClick) live->ms_->raise_unit_click(in.id, sp);
        else if (in.kind == MissionInputKind::UnitHighlight) live->ms_->raise_unit_highlight(in.id, sp, in.value != 0);
        else return false;
        return true;
    });
    game_->mission_hooks().wants_key = ([weak](const std::string& key, int modifiers) {
        const std::shared_ptr<MissionMatch> live = weak.lock();
        if (!live) return false;
        const int human = live->game_->human_player();
        return live->ms_->wants_key(key, modifiers, live->ms_->script_player(human >= 0 ? human : 0));
    });
    game_->mission_hooks().unit_cursor = ([weak](std::uint32_t unit) {
        const std::shared_ptr<MissionMatch> live = weak.lock();
        return live ? live->ms_->unit_cursor(unit) : std::string();
    });
    game_->mission_hooks().cursorable = ([weak](std::uint32_t unit) {
        const std::shared_ptr<MissionMatch> live = weak.lock();
        return !live || live->ms_->unit_cursorable(unit);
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
    if (const bool vd = ms_->vision_disabled(); vd != vision_applied_) {
        if (vd) {
            vision_prev_ = game_->reveal_map();
            game_->set_reveal_map(true);
        } else {
            game_->set_reveal_map(vision_prev_);
        }
        vision_applied_ = vd;
    }
    ms_->step_to(tick);
    if (script::ScriptRuntime& rt = ms_->runtime(); rt.speed_request() >= 0 && game_->script_speed()) {
        game_->take_script_speed(rt.speed_request());
        rt.clear_speed_request();
    }
    if (ms_->selection_seq() != selection_seq_) {
        selection_seq_ = ms_->selection_seq();
        std::vector<std::uint32_t> sel;
        const sim::World& w = game_->world();
        for (std::int64_t h : ms_->selection(sp))
            if (h > 0 && std::size_t(h - 1) < w.units().size() && w.units()[std::size_t(h - 1)].alive)
                sel.push_back(std::uint32_t(h - 1));
        game_->set_selection(std::move(sel));
    }
    {
        const campaign::MissionScript::Presentation& p = ms_->presentation();
        MissionPresentation mp;
        mp.input_locked = p.cinematic;
        mp.camera_locked = ms_->natives().camera_locked.count(sp) != 0;
        mp.console_hidden = !p.console_shown(tick);
        mp.letterbox = float(p.letterbox(tick));
        mp.fade = float(p.fade(tick));
        mp.fade_r = static_cast<unsigned char>(std::lround(std::clamp(p.fade_r, 0.0, 1.0) * 255.0));
        mp.fade_g = static_cast<unsigned char>(std::lround(std::clamp(p.fade_g, 0.0, 1.0) * 255.0));
        mp.fade_b = static_cast<unsigned char>(std::lround(std::clamp(p.fade_b, 0.0, 1.0) * 255.0));
        mp.world_hidden = !p.world_visible;
        mp.resources_hidden = !ms_->ui_frame_shown(sp, "c_syncFrameTypeResourcePanel", 6);
        mp.supply_hidden = !ms_->ui_frame_shown(sp, "c_syncFrameTypeSupply", 5);
        static const bool frames_old = hud_switch_set("OMC_UI_FRAMES_ALL_OLD");
        if (!frames_old) mp.frames_hidden = hidden_ui_frames([&](const char* name) { return ms_->ui_frame_shown(sp, name, -1); });
        if (game_->story_view()) mp.console_hidden = mp.resources_hidden = mp.supply_hidden = true;
        game_->set_mission_presentation(mp);
    }
    apply_natives(sp);
    game_->mission_hooks().room = ms_->room_state();
    game_->mission_hooks().ring_flashes = ms_->hub_view().screens.ring_flashes;
    game_->mission_hooks().take_tips(ms_->hub_view().screens, sp);
    game_->mission_hooks().room_tick = double(ms_->runtime().vm().now());
    follow_voice();
    follow_sounds(sp, tick);
    static const bool music_old = [] {
        const char* e = std::getenv("OMC_MISSION_MUSIC_OLD");
        return e && *e && *e != '0';
    }();
    if (!music_old && ms_->music().seq != music_seq_ && game_->set_script_music(ms_->music().soundtrack, ms_->music().paused))
        music_seq_ = ms_->music().seq;
    if (ms_->type_anim_seq() != anim_seq_ && game_->script_type_anims(ms_->type_anims())) anim_seq_ = ms_->type_anim_seq();
    const campaign::RoomState& room = ms_->room_state();
    const auto lift = room.smoothing.find(sp);
    game_->mission_hooks().smooth_height = lift == room.smoothing.end() || lift->second;
    const auto asked = room.cameras.find(sp);
    if (sp != 1 && asked != room.cameras.end() && asked->second.seq != room_camera_seq_) {
        room_camera_seq_ = asked->second.seq;
        if (game_->story_view()) game_->set_story_model_unit(std::uint32_t(asked->second.unit - 1), asked->second.camera);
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
            game_->set_story_model_unit(by_model ? std::uint32_t(cr.model_unit - 1) : sim::kNoTarget, cr.model_camera);
            if (!by_model) game_->set_story_camera(float(cr.x), float(cr.y), cr.values);
        } else game_->focus_camera(float(cr.x), float(cr.y));
    }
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
                                  bool under_console) {
    const MissionPresentation& p = presentation_;
    const int w = int(view_w), h = int(view_h);
    if (p.world_hidden) draw::fill_a(out, view_w, view_h, 0, 0, w, h, 0, 0, 0, 255);
    if (p.fade > 0.0f)
        draw::fill_a(out, view_w, view_h, 0, 0, w, h, p.fade_r, p.fade_g, p.fade_b,
                     std::uint8_t(std::clamp(p.fade, 0.0f, 1.0f) * 255.0f + 0.5f));
    if (under_console) return true;
    if (p.console_hidden) mission_text_draw(view_w, view_h, out, false);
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
    }
    if (objectives && !rows_old) {
        objectives_draw(out, view_w, view_h, t.objective_rows, cat_ ? &cat_->strings() : nullptr);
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
    if (mission_hud_old()) t.captions.clear();
    if (t.captions.empty() && !t.caption.empty()) {
        t.captions.emplace_back();
        t.captions.back().speaker = t.speaker;
        t.captions.back().text = t.caption;
    }
    if (!portrait_old && !presentation_.console_hidden) {
        mission_portrait_window(view_w, view_h, out, mission_portrait_rect(view_h), t.captions);
        mission_subtitles(view_w, view_h, out, t.captions);
        return;
    }
    if (t.caption.empty()) return;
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
            if (!portrait_old) mission_portrait_window(view_w, view_h, out, mission_portrait_rect_above(view_h, cy), t.captions);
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
