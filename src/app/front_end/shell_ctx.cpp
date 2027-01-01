#include "omc/campaign/hub_flow.hpp"
#include "omc/app/front_end.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>

#include "omc/app/campaign_shelf.hpp"
#include "omc/app/match_leave.hpp"
#include "omc/app/menu_ahead.hpp"
#include "omc/app/player_files.hpp"
#include "omc/core/version.hpp"
#include "omc/platform/file.hpp"
#include "omc/render/menu_layers.hpp"

namespace omc::app {

namespace shell {

const std::vector<platform::MapEntry>& ShellCtx::maps() const { return fe.setup_.maps; }

int ShellCtx::selected_map() const { return fe.setup_.sel_map; }

void ShellCtx::select_map(int index) {
    if (index < 0 || index >= int(fe.setup_.maps.size())) return;
    const bool changed = fe.setup_.sel_map != index;
    fe.setup_.sel_map = index;
    fe.load_.match_error.clear();
    settings.set_lobby_map(fe.setup_.maps[std::size_t(index)].path);
    if (changed && router.top() != ScreenId::Custom && fe.lobby_.lobby_format != FrontEnd::LobbyFormat::OneVsOne && !fe.set_lobby_format(fe.lobby_.lobby_format)) {
        fe.lobby_.lobby_format = FrontEnd::LobbyFormat::OneVsOne;
        fe.lobby_.lobby_slots.clear();
        fx.toast(std::string("This map has ") + std::to_string(fe.map_start_count(index)) + " start locations - back to 1v1", false);
    }
}

const IconAtlas::Icon* ShellCtx::map_preview(int index) { return fe.map_preview(index); }

const IconAtlas::Icon* ShellCtx::map_thumb(int index) { return fe.setup_.thumb(index); }

void ShellCtx::warm_map_thumbs(int budget) {
    if (fe.backdrop_.ahead && fe.backdrop_.ahead->on) {
        if (!fe.setup_.next_thumb()) return;
        const platform::MapEntry e = fe.setup_.maps[fe.setup_.thumb_cursor];
        fe.backdrop_.ahead->ask("thumb|" + e.path, [setup = &fe.setup_, e, &store = fe.store_](RetailGlue&) -> MenuAhead::Adopt {
            auto full = std::make_shared<IconAtlas::Icon>(MapSetup::read_minimap(store, e));
            return [setup, e, full] { setup->thumb_cache[e.path] = MapSetup::thumb_of(*full); };
        }, false);
        return;
    }
    fe.setup_.warm_thumbs(fe.store_, budget);
}

void ShellCtx::pick_maps_folder() {
    if (fe.maps_folder_cb_) fe.maps_folder_cb_();
}

bool ShellCtx::has_game_folder_picker() const { return bool(fe.game_folder_cb_); }

bool ShellCtx::has_replays_folder_picker() const { return bool(fe.replays_folder_cb_); }

std::string ShellCtx::pick_game_folder() { return fe.game_folder_cb_ ? fe.game_folder_cb_() : std::string(); }

std::string ShellCtx::pick_replays_folder() { return fe.replays_folder_cb_ ? fe.replays_folder_cb_() : std::string(); }

bool ShellCtx::team_color(int slot, theme::Rgb& out) {
    if (!fe.team_colors_read_) {
        fe.team_colors_read_ = true;
        fe.team_colors_ = data::team_colors(fe.cat_);
    }
    static const bool raw = std::getenv("OMC_SHELL_TEAM_SLOT_RAW") != nullptr;
    const int want = raw ? slot : slot + 1;
    auto ch = [](float f) {
        const int n = int(f * 255.0f + 0.5f);
        return std::uint8_t(n < 0 ? 0 : (n > 255 ? 255 : n));
    };
    for (const data::TeamColor& tc : fe.team_colors_) {
        if (tc.slot != want) continue;
        out = theme::Rgb{ch(tc.diffuse[0]), ch(tc.diffuse[1]), ch(tc.diffuse[2])};
        return true;
    }
    return false;
}

int ShellCtx::first_real_map() const { return fe.setup_.first_real(fe.store_); }

int ShellCtx::setup_map() const {
    const std::string stored = settings.lobby_map();
    if (!stored.empty())
        for (std::size_t i = 0; i < fe.setup_.maps.size(); ++i)
            if (fe.setup_.maps[i].path == stored) return int(i);
    return first_real_map();
}

std::string ShellCtx::map_title(int index) const {
    return index >= 0 && index < int(fe.setup_.maps.size()) ? fe.setup_.maps[std::size_t(index)].name : std::string();
}

std::string ShellCtx::map_display_name(int index) { return fe.setup_.display_name(index); }

std::string ShellCtx::map_doc_info(int index, const std::string& key) { return fe.setup_.doc_info(index, key); }

std::string ShellCtx::stored_map_label() const {
    std::string p = settings.lobby_map();
    const std::size_t slash = p.find_last_of("/\\");
    if (slash != std::string::npos) p = p.substr(slash + 1);
    const std::size_t dot = p.find_last_of('.');
    if (dot != std::string::npos && dot > 0) p = p.substr(0, dot);
    return p.empty() ? std::string("The stored map") : p;
}

int ShellCtx::map_by_title(const std::string& title) const { return fe.setup_.by_title(title); }

bool ShellCtx::start_match(const char* via) {
    const std::string stored = settings.lobby_map();
    int index = -1;
    if (!stored.empty()) {
        for (std::size_t i = 0; i < fe.setup_.maps.size(); ++i)
            if (fe.setup_.maps[i].path == stored) index = int(i);
        if (index < 0) return false;
    } else {
        index = first_real_map();
    }
    if (index < 0) return false;
    fe.setup_.sel_map = index;
    return start_selected_match(via);
}

bool ShellCtx::start_selected_match(const char* via) {
    if (std::string(via) == "PlayAgainButton" && !fe.campaign_.last_mission.map.empty() && !FrontEnd::flow_old()) return fe.restart_last_mission(via);
    if (fe.setup_.sel_map < 0 || fe.setup_.sel_map >= int(fe.setup_.maps.size()) || !router.edge_for(via)) return false;
    if (fe.campaign_.camp_active) {
        fe.campaign_.leave();
    }
    fe.recordings_.replay_pending = false;
    fe.lobby_.p0_pick = settings.profile_race();
    fe.lobby_.p1_pick = settings.opponent_race();
    fe.load_.match_seed = FrontEnd::new_match_seed();
    const std::uint64_t match_seed = fe.load_.match_seed ? fe.load_.match_seed : MeleeGameConfig{}.seed;
    fe.load_.match_error.clear();
    if (router.top() == ScreenId::Custom) fe.lobby_.setup_screen = ScreenId::Custom;
    else if (router.top() == ScreenId::Lobby || router.top() == ScreenId::GlueRoot) fe.lobby_.setup_screen = ScreenId::Lobby;
    const bool custom = fe.lobby_.setup_screen == ScreenId::Custom;
    if (std::string problem = fe.lobby_.seat_rows(custom, match_seed); !problem.empty()) {
        fe.load_.match_error = std::move(problem);
        return false;
    }
    fe.lobby_.lobby_coloured = false;
    if (const std::vector<int> picked = fe.lobby_.picked_colours(custom); !picked.empty()) {
        const std::vector<int> colours = seat_colours(picked, colour_count());
        for (std::size_t i = 0; i < colours.size(); ++i) fe.lobby_.slots[i].colour = colours[i];
        fe.lobby_.lobby_coloured = true;
    }
    fe.load_.restart();
    return router.follow(via);
}

const std::string& ShellCtx::match_error() const { return fe.load_.match_error; }

bool ShellCtx::watch_replay(const std::string& path, const char* via) {
    if (!router.edge_for(via)) return false;
    OrderLog log;
    fe.recordings_.writer.wait();
    if (!read_order_log_file(path, log)) return false;
    std::string why;
    if (!fe.prepare_watch(std::move(log), omc::platform::u8string(omc::platform::u8path(path).stem()), why)) {
        fx.toast(why, true);
        return true;
    }
    fe.recordings_.replay_path = path;
    return router.follow(via);
}

int ShellCtx::ticks_per_second() const { return sim::World::kTicksPerSecond; }

ShellCtx::LoadView ShellCtx::loading() const {
    LoadView v;
    v.map_index = fe.setup_.sel_map;
    if (fe.setup_.sel_map >= 0 && fe.setup_.sel_map < int(fe.setup_.maps.size()))
        v.map = fe.setup_.maps[std::size_t(fe.setup_.sel_map)].path.empty() ? std::string("TEST ARENA") : fe.setup_.maps[std::size_t(fe.setup_.sel_map)].name;
    v.players = fe.seen_lobby().slots;
    const auto race_at = [&v](int seat) { return seat >= 0 && std::size_t(seat) < v.players.size() ? v.players[std::size_t(seat)].race : Race::Terran; };
    v.race[0] = race_at(own_seat());
    v.race[1] = race_at(rival_seat());
    v.replay = fe.recordings_.replay_pending;
    v.done = fe.load_.load_plan.done;
    v.total = fe.load_.load_plan.steps.size();
    v.stage = fe.load_.load_plan.label;
    v.elapsed_ms = fe.load_.loading_ms;
    v.bar = LoadWorker::old() ? fe.load_.load_plan.frac() : fe.load_.bar;
    if (fe.campaign_.camp_active) v.mission = picked_mission();
    if (const auto& page = fe.campaign_.room_page; fe.campaign_.camp_active && page && page->map_path == fe.campaign_.mission_map_path) v.mission = &*page;
    if (v.mission && fe.campaign_.restarting && !campaign::native_switch("OMC_LOADING_LAYOUT_OLD")) v.help = fe.campaign_.last_loading.restart_help;
    if (fe.campaign_.rerun.running()) {
        v.done = std::size_t(std::max(0, fe.campaign_.rerun.tick()));
        v.total = std::size_t(std::max(1, fe.campaign_.rerun.total()));
        v.stage = "Restoring the mission";
        v.bar = float(v.done) / float(v.total);
    }
    return v;
}

ShellCtx::ResultView ShellCtx::result() const {
    ResultView v;
    v.decided = fe.host_.last_outcome != MatchResult::Outcome::Ongoing;
    v.victory = fe.host_.last_outcome == MatchResult::Outcome::Victory;
    v.draw = fe.host_.last_outcome == MatchResult::Outcome::Draw && !draw_result_old();
    v.undecided = !v.decided && fe.recordings_.watched_match && !undecided_result_old();
    const ShellSettings::LastMatch last = fe.recordings_.watched_match ? *fe.recordings_.watched_match : settings.last_match();
    v.map = last.map;
    v.replay = last.replay;
    v.ticks = last.ticks;
    v.race[0] = Race(last.race[0]);
    v.race[1] = Race(last.race[1]);
    v.tier = last.tier;
    v.score = &fe.host_.last_score;
    v.players = &fe.host_.last_players;
    if (fe.campaign_.camp_active) {
        v.mission = picked_mission();
        v.objectives = &fe.campaign_.last_mission_objectives;
        v.panel = &fe.campaign_.last_mission_panel;
    }
    return v;
}

int ShellCtx::lobby_format() const { return int(fe.lobby_.lobby_format); }

bool ShellCtx::set_lobby_format(int format) { return fe.set_lobby_format(FrontEnd::LobbyFormat(std::max(0, std::min(4, format)))); }

int ShellCtx::lobby_rows() const { return int(fe.edit_slots().size()); }

int ShellCtx::colour_count() {
    theme::Rgb c{};
    int n = 0;
    while (n < 16 && team_color(n, c)) ++n;
    return n;
}

int ShellCtx::seat_colour(int row) const { return row >= 0 && row < int(fe.lobby_.seat_colour.size()) ? fe.lobby_.seat_colour[std::size_t(row)] : -1; }

void ShellCtx::set_seat_colour(int row, int colour) {
    if (row >= 0 && row < int(fe.lobby_.seat_colour.size())) fe.lobby_.seat_colour[std::size_t(row)] = colour;
}

bool ShellCtx::start_countdown() const { return fe.lobby_.start_countdown; }

int ShellCtx::map_start_count(int index) {
    if (fe.ask_map_starts(index)) throw MenuPending{};
    return fe.map_start_count(index);
}

void ShellCtx::lobby_row(int i, int& controller, int& race, int& difficulty, int& team) const {
    controller = 2, race = 0, difficulty = 0, team = -1;
    const std::vector<FrontEnd::LobbySlot>& slots = fe.edit_slots();
    if (i < 0 || i >= int(slots.size())) return;
    const FrontEnd::LobbySlot& s = slots[std::size_t(i)];
    controller = s.open && s.controller == MeleeSlot::Controller::Closed ? 3 : int(s.controller);
    race = int(s.pick);
    difficulty = s.difficulty;
    team = s.team;
}

void ShellCtx::set_lobby_row(int i, int controller, int race, int difficulty, int team) {
    std::vector<FrontEnd::LobbySlot>& slots = fe.edit_slots();
    if (i < 0 || i >= int(slots.size())) return;
    FrontEnd::LobbySlot& s = slots[std::size_t(i)];
    const MeleeSlot::Controller c = MeleeSlot::Controller(std::max(0, std::min(2, controller)));
    s.open = controller == 3;
    if (c == MeleeSlot::Controller::Human && s.controller != MeleeSlot::Controller::Human)
        for (FrontEnd::LobbySlot& o : slots)
            if (o.controller == MeleeSlot::Controller::Human) {
                o.controller = MeleeSlot::Controller::AI;
                if (o.difficulty <= 0) o.difficulty = settings.ai_difficulty();
            }
    s.controller = c;
    s.pick = LobbyRace(std::max(0, std::min(3, race)));
    s.difficulty = std::max(0, std::min(7, difficulty));
    if (c == MeleeSlot::Controller::AI && s.difficulty == 0) s.difficulty = settings.ai_difficulty();
    s.team = std::max(-1, std::min(3, team));
    fe.load_.match_error.clear();
}

void ShellCtx::prepare_custom_lobby() {
    if (fe.setup_.sel_map < 0 || fe.setup_.sel_map >= int(fe.setup_.maps.size())) {
        const int first = first_real_map();
        fe.setup_.sel_map = first >= 0 ? first : (fe.setup_.maps.empty() ? -1 : 0);
    }
    if (fe.setup_.sel_map < 0) {
        fe.lobby_.custom_slots.clear();
        fe.lobby_.custom_map = -1;
        return;
    }
    if (fe.lobby_.custom_map == fe.setup_.sel_map && !fe.lobby_.custom_slots.empty()) return;
    if (fe.ask_map_starts(fe.setup_.sel_map)) throw MenuPending{};
    fe.lobby_.custom_slots = FrontEnd::custom_preset(fe.map_start_count(fe.setup_.sel_map), settings.profile_race(), settings.opponent_race(), settings.ai_difficulty());
    fe.lobby_.custom_map = fe.setup_.sel_map;
}

bool ShellCtx::custom_match() const { return fe.lobby_.setup_screen == ScreenId::Custom; }

bool ShellCtx::custom_lobby_open() const { return fe.lobby_.custom_lobby_open; }

void ShellCtx::set_custom_lobby_open(bool open) { fe.lobby_.custom_lobby_open = open; }

std::vector<ShellCtx::RecordingRow> ShellCtx::recordings(bool saves) {
    static const char* const kMissionLevels[] = {"Casual", "Normal", "Hard", "Brutal"};
    std::vector<RecordingRow> out;
    const std::string campaign_now = campaign_shelf_old() ? std::string() : campaign_id_now();
    const std::vector<FrontEnd::ReplayEntry>& files = saves ? fe.recordings_.saves : fe.recordings_.replays;
    for (const FrontEnd::ReplayEntry& e : files) {
        RecordingRow r;
        r.path = e.path;
        r.name = e.name;
        r.date = e.date;
        r.autosave = e.autosave;
        const FrontEnd::RecordingMeta& m = fe.recording_meta(e.path);
        r.readable = m.ok;
        r.reason = m.reason;
        if (m.ok) {
            r.ticks = m.ticks;
            r.version = m.version;
            if (m.mission) r.kind = "Campaign";
            if (m.mission && !campaign_shelf_old()) {
                r.campaign = campaign_words(m.campaign);
                r.other_campaign = m.campaign != campaign_now;
            }
            if (m.difficulty > 0) r.difficulty = m.mission ? kMissionLevels[std::min(4, m.difficulty) - 1] : ShellSettings::difficulty_name(m.difficulty);
            if (m.map_id.empty()) {
                r.map = "TEST ARENA";
                r.map_missing = fe.arena_ == nullptr;
            } else {
                r.map_missing = !m.mission || m.map_missing;
                bool named = false;
                for (const platform::MapEntry& me : fe.setup_.maps)
                    if (me.path == m.map_id) {
                        named = true;
                        r.map = me.name;
                        r.map_missing = false;
                    }
                if (!named) {
                    std::string stem = m.map_id;
                    const std::size_t slash = stem.find_last_of("/\\");
                    if (slash != std::string::npos) stem = stem.substr(slash + 1);
                    const std::size_t dot = stem.find_last_of('.');
                    if (dot != std::string::npos && dot > 0) stem = stem.substr(0, dot);
                    r.map = stem;
                }
                if (m.mission)
                    for (const campaign::CampaignFlow& flow : campaign_flows())
                        if (const campaign::MissionInfo* mission = campaign::mission_of_map(flow, m.map_id); mission) {
                            if (!mission->title.empty()) r.map = mission->title;
                            if (!campaign::native_switch("OMC_SAVE_PICTURE_OLD")) r.image = mission->loading_image;
                        }
            }
            if (r.autosave) {
                const std::size_t mark = r.name.rfind('-');
                const std::string moment = mark == std::string::npos ? std::string() : r.name.substr(mark + 1);
                r.name = r.map + (moment == "start" ? " - start" : moment == "victory" ? " - victory" : "");
            }
            for (std::size_t p = 0; p < m.races.size(); ++p) {
                const int race = m.races[p];
                const char* word = race == int(Race::Protoss) ? "Protoss" : (race == int(Race::Zerg) ? "Zerg" : "Terran");
                const bool ai = p < m.controllers.size() && m.controllers[p] != 0;
                r.matchup += (p ? " vs " : "") + std::string(word) + (ai ? " A.I." : "");
                RecordingRow::Player line;
                line.race = word;
                line.colour = p < m.colours.size() && m.colours[p] >= 0 ? m.colours[p] : int(p);
                if (p < m.names.size()) line.name = m.names[p];
                if (ai) {
                    line.name = "A.I. " + std::to_string(p);
                    if (m.difficulty > 0 && !m.mission) line.name += " (" + std::string(ShellSettings::difficulty_name(m.difficulty)) + ")";
                } else if (line.name.empty()) {
                    line.name = "Player " + std::to_string(p + 1);
                }
                r.players.push_back(std::move(line));
            }
        }
        out.push_back(std::move(r));
    }
    const std::vector<PlayerFile>& foreign = player_files(saves);
    fe.host_.ui.num["recordings/shown"] = int(player_files_changes());
    for (const PlayerFile& pf : foreign) {
        RecordingRow r;
        r.path = pf.path;
        r.name = pf.name;
        r.date = pf.date;
        r.map = pf.map;
        r.kind = pf.kind;
        r.matchup = pf.players;
        r.ticks = pf.seconds * ticks_per_second();
        r.difficulty = pf.difficulty;
        r.image = pf.image;
        r.version = pf.version;
        r.old_build = pf.old_build;
        r.readable = true;
        r.foreign = true;
        r.map_missing = false;
        out.push_back(std::move(r));
    }
    return out;
}

int ShellCtx::selected_recording() const { return fe.recordings_.sel_replay; }

void ShellCtx::select_recording(int index) { fe.recordings_.sel_replay = index; }

const std::string& ShellCtx::replays_dir() const { return fe.recordings_.replays_dir; }

const std::string& ShellCtx::saves_dir() const { return fe.recordings_.saves_dir; }

bool ShellCtx::delete_recording(const std::string& path) {
    fe.recordings_.writer.wait();
    std::error_code ec;
    const bool gone = std::filesystem::remove(omc::platform::u8path(path), ec) && !ec;
    if (gone) fe.drop_recording(path);
    return gone;
}

bool ShellCtx::recordings_fresh() const { return fe.recordings_.replay_files.fresh() && fe.recordings_.save_files.fresh(); }

void ShellCtx::rescan_recordings() {
    fe.recordings_.replay_files.refresh(true);
    fe.recordings_.save_files.refresh(true);
    fe.poll_recordings();
    rescan_player_files();
}

bool ShellCtx::resume_save(const std::string& path, const char* via, std::string* why) {
    if (!router.edge_for(trigger_for_control(router.top(), via))) return false;
    return fe.load_save(path, why);
}

std::string ShellCtx::save_as(const std::string& name, std::string* why) {
    return fe.save_game_as(name, why, [f = &fe](bool good) { f->fx_.toast(good ? "Game saved." : f->save_trouble(FrontEnd::kFileNotWritten), !good); });
}

bool ShellCtx::saves_over_match() const { return fe.settings_over_match(); }

std::string ShellCtx::match_title() const {
    if (fe.campaign_.camp_active)
        if (const campaign::MissionInfo* m = picked_mission(); m && !m->title.empty()) return m->title;
    for (const platform::MapEntry& e : fe.setup_.maps)
        if (e.path == fe.load_.match_map_path && !e.path.empty()) return e.name;
    return fe.load_.match_map_path.empty() ? std::string("Arena") : omc::platform::u8string(omc::platform::u8path(fe.load_.match_map_path).stem());
}

bool ShellCtx::copy_save_to_replays(const std::string& path) {
    if (fe.recordings_.replays_dir.empty()) return false;
    const std::filesystem::path from = omc::platform::u8path(path), dir = omc::platform::u8path(fe.recordings_.replays_dir);
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    std::filesystem::path to = dir / from.filename();
    for (int n = 1; std::filesystem::exists(to, ec) && n < 100; ++n)
        to = dir / omc::platform::u8path(omc::platform::u8string(from.stem()) + "-" + std::to_string(n) + ".omcorders");
    fe.recordings_.replays_scanned = false;
    return std::filesystem::copy_file(from, to, ec) && !ec;
}

const std::string& ShellCtx::about_notice() const { return fe.about_notice_; }

const std::string& ShellCtx::config_file() const { return fe.about_config_; }

bool ShellCtx::open_folder(const std::string& path) { return fe.open_folder_cb_ && fe.open_folder_cb_(path); }

bool ShellCtx::has_folder_opener() const { return bool(fe.open_folder_cb_); }

const data::Catalog& ShellCtx::catalog() const { return fe.cat_; }

bool ShellCtx::install_has(const std::string& path) const {
    try {
        return fe.store_.resolve_name_ci(path + "/base.sc2data/UI/Layout/DescIndex.SC2Layout") != nullptr;
    } catch (const std::exception&) {
        return false;
    }
}

// Starts a map of the installed game as a campaign-style mission (the tutorial entry has no mission row of its own).
bool ShellCtx::start_install_map(const std::string& map_path, const char* via) {
    if (map_path.empty() || !router.edge_for(via)) return false;
    fe.campaign_.enter(map_path);
    fe.campaign_.camp_pick.clear();
    fe.load_.api_map_bytes.clear();
    fe.recordings_.replay_pending = false;
    fe.load_.match_seed = FrontEnd::new_match_seed();
    fe.load_.match_error.clear();
    fe.host_.last_outcome = MatchResult::Outcome::Ongoing;
    fe.lobby_.setup_screen = ScreenId::Tutorial;
    fe.load_.restart();
    return router.follow(via);
}

CollectionCatalog& ShellCtx::collection() {
    if (!fe.coll_loaded_) {
        fe.coll_loaded_ = true;
        try {
            fe.coll_catalog_.load(fe.store_);
        } catch (const std::exception&) {
        }
    }
    return fe.coll_catalog_;
}

AchievementCatalog& ShellCtx::achievements() {
    if (fe.ask_achievements(true)) throw MenuPending{};
    if (!fe.ach_loaded_) {
        fe.ach_loaded_ = true;
        try {
            fe.ach_catalog_.load(fe.store_);
        } catch (const std::exception&) {
        }
    }
    return fe.ach_catalog_;
}

const campaign::CampaignShown* ShellCtx::campaign_shown(const std::string& campaign) {
    const auto it = fe.campaign_.camp_shown.find(campaign);
    return it == fe.campaign_.camp_shown.end() ? nullptr : &it->second;
}

const std::vector<campaign::CampaignFlow>& ShellCtx::campaign_flows() {
    if (fe.ask_campaign_flows(true)) throw MenuPending{};
    fe.read_campaign_flows();
    return fe.campaign_.camp_flows;
}

int ShellCtx::selected_campaign() const { return fe.campaign_.camp_sel; }

int ShellCtx::campaign_view() const { return fe.campaign_.camp_view; }

void ShellCtx::set_campaign_view(int view) { fe.campaign_.camp_view = std::max(0, std::min(2, view)); }

void ShellCtx::set_campaign_hover(int hero) { fe.campaign_.camp_hover = hero; }

bool ShellCtx::campaign_hero_front(std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h) {
    static const bool old = std::getenv("OMC_PAGE_HERO_FRONT_OLD") != nullptr;
    if (render::menu_layers().on) return !old && fe.campaign_.camp_view == 1 && fe.backdrop_.front_marker();
    if (old || !fe.backdrop_.glue || fe.campaign_.camp_view != 1 || out.size() < std::size_t(w) * h * 4) return false;
    const GlueBackdrop::Frame* f = fe.backdrop_.glue->foreground_layer(campaign_backdrop_path(fe.campaign_.camp_view, fe.campaign_.camp_hover, fe.campaign_.camp_sel), w, h);
    if (!f) return false;
    for (std::size_t i = 0; i + 3 < f->rgba.size(); i += 4) {
        const float a = f->rgba[i + 3] / 255.0f;
        if (a <= 0.0f && !f->rgba[i] && !f->rgba[i + 1] && !f->rgba[i + 2]) continue;
        for (int k = 0; k < 3; ++k)
            out[i + std::size_t(k)] = std::uint8_t(std::min(255.0f, out[i + std::size_t(k)] * (1.0f - a) + f->rgba[i + std::size_t(k)]));
    }
    return true;
}

void ShellCtx::select_campaign(int index) { fe.campaign_.select(index); }

const campaign::MissionInfo* ShellCtx::picked_mission() const { return fe.campaign_.picked(); }

void ShellCtx::pick_mission(const std::string& id) { fe.campaign_.camp_pick = id; }

bool ShellCtx::mission_done(const std::string& id) const { return fe.campaign_.done(id); }

bool ShellCtx::mission_open(const std::string& id) const { return fe.campaign_.open(id); }

int ShellCtx::campaign_difficulty() const { return fe.campaign_.camp_difficulty; }

void ShellCtx::set_campaign_difficulty(int d) { fe.campaign_.camp_difficulty = std::max(1, std::min(4, d)); }

bool ShellCtx::start_mission(const char* via) {
    const campaign::MissionInfo* m = picked_mission();
    if (!m || !mission_open(m->id) || !router.edge_for(via)) return false;
    mark_mission_replay(mission_done(m->id));
    fe.campaign_.enter(m->map_path);
    fe.load_.api_map_bytes.clear();
    fe.recordings_.replay_pending = false;
    fe.load_.match_seed = FrontEnd::new_match_seed();
    fe.load_.match_error.clear();
    fe.host_.last_outcome = MatchResult::Outcome::Ongoing;
    fe.lobby_.setup_screen = ScreenId::Campaign;
    fe.load_.restart();
    return router.follow(via);
}

bool ShellCtx::can_play_again() const {
    return fe.campaign_.mission_match && fe.host_.last_outcome == MatchResult::Outcome::Victory && fe.campaign_.mission_match->script().victory_panel_heard(true);
}

bool ShellCtx::play_mission_again() {
    if (!can_play_again()) return false;
    const std::string mission = fe.campaign_.mission_map_path;
    fe.leave_victory(true);
    const std::string next = fe.story_next_path();
    return fe.story_go(next.empty() ? mission : next, "Continue to story");
}

bool ShellCtx::leave_mission(const char* via) {
    fe.leave_victory(false);
    if (fe.ending_begin()) return true;
    if (fe.story_continue()) return true;
    if (!lost_mission_rows(fe.host_.last_outcome, picked_mission() != nullptr).empty() && !campaign::native_switch("OMC_ABORT_SHIP_OLD") && continue_to_room())
        return true;
    if (!router.edge_for(via)) return false;
    fe.campaign_.leave();
    if (fe.campaign_.camp_done.count(fe.campaign_.camp_pick)) fe.campaign_.camp_pick.clear();
    return router.follow(via);
}

bool ShellCtx::restart_mission() {
    if (!router.edge_for("PlayAgainButton") || fe.campaign_.last_mission.map.empty()) return false;
    fe.forget_lost_try();
    if (fe.skirmish_) fe.release_match();
    return fe.restart_last_mission("PlayAgainButton");
}

bool ShellCtx::quit_campaign() {
    if (!router.edge_for("Return to campaign")) return false;
    if (fe.host_.last_outcome == MatchResult::Outcome::Defeat && !campaign::native_switch("OMC_QUIT_DEFEAT_ROOM_OLD")) {
        fe.leave_victory(false);
        if (const std::string next = fe.story_next_path(); !next.empty() && is_story_map(fe.store_, next)) save_campaign_room(next);
    }
    fe.campaign_.leave();
    return router.follow("Return to campaign");
}

bool ShellCtx::open_saves_after_defeat() {
    if (!router.follow("SavesButton")) return false;
    fe.recordings_.saves_opened_to_save = false;
    fe.scan_saves();
    return true;
}

const IconAtlas::Icon* ShellCtx::glue_image(const std::string& ref) {
    RetailGlue* rg = retail();
    return rg ? data_image(rg->asset_path(ref)) : nullptr;
}

const IconAtlas::Icon* ShellCtx::achievement_image(const std::string& icon) {
    static const bool old = std::getenv("OMC_ACHIEVEMENT_ICON_OLD") != nullptr;
    if (icon.empty()) return nullptr;
    std::string ref = icon;
    std::replace(ref.begin(), ref.end(), '\\', '/');
    const bool whole = !old && (ref[0] == '@' || ref.find('/') != std::string::npos);
    if (!whole) {
        const IconAtlas::Icon* named = glue_image("@UI/" + icon);
        return named && named->ok() ? named : data_image("Assets/Textures/" + icon + ".dds");
    }
    const IconAtlas::Icon* named = glue_image(ref[0] == '@' ? ref : "@" + ref);
    if (ref[0] == '@' || (named && named->ok())) return named;
    return data_image(ref.find('.', ref.rfind('/')) == std::string::npos ? ref + ".dds" : ref);
}

const IconAtlas::Icon* ShellCtx::data_image(const std::string& path) { return path.empty() ? nullptr : fe.portraits_.texture(fe.store_, path); }

const std::vector<ShellCtx::ChallengeEntry>& ShellCtx::challenges() {
    if (ask_challenges(fe.backdrop_.ahead.get(), fe.campaign_, fe.store_, true)) throw MenuPending{};
    return fe.campaign_.read_challenges(fe.store_);
}

const std::vector<std::string>& ShellCtx::campaign_titles() {
    if (!fe.campaign_.campaigns_read) {
        if (fe.ask_campaign_flows(true)) throw MenuPending{};
        fe.campaign_.campaigns_read = true;
        try {
            const std::vector<campaign::CampaignFlow>& flows = campaign_flows();
            for (std::size_t i = 0; i < flows.size(); ++i) fe.campaign_.campaign_titles.push_back(campaign::campaign_title(flows, i, fe.cat_.strings()));
        } catch (const std::exception&) {
            fe.campaign_.campaign_titles.clear();
        }
    }
    return fe.campaign_.campaign_titles;
}

std::string ShellCtx::player_name() const { return settings.profile_name(); }

Race ShellCtx::player_default_race() const {
    const LobbyRace r = settings.profile_race();
    return r == LobbyRace::Random ? Race::Terran : Race(int(r));
}

const IconAtlas::Icon* ShellCtx::player_portrait_framed() { return fe.portraits_.framed(fe.cat_, fe.store_, PortraitRef::parse(settings.profile_portrait()), player_default_race()); }

const IconAtlas::Icon* ShellCtx::player_portrait() { return portrait(PortraitRef::parse(settings.profile_portrait())); }

const IconAtlas::Icon* ShellCtx::portrait(const PortraitRef& ref) { return fe.portraits_.image(fe.cat_, fe.store_, ref, player_default_race()); }

const IconAtlas::Icon* ShellCtx::portrait_texture(const std::string& name) { return fe.portraits_.texture(fe.store_, name); }

const IconAtlas::Icon* ShellCtx::ai_avatar() { return fe.portraits_.ai_avatar(fe.store_); }

const IconAtlas::Icon* ShellCtx::race_mark(LobbyRace race) { return fe.portraits_.race_mark(fe.store_, race); }

PortraitCatalog& ShellCtx::portraits() { return fe.portraits_; }

bool ShellCtx::scan_portraits(int budget) { return fe.portraits_.scan(fe.cat_, fe.store_, budget); }

void ShellCtx::quit() { router.follow("Esc / close client"); }

void ShellCtx::apply_settings() {
    fe.apply_settings_to_match();
    fe.apply_performance_settings();
}

MatchResult::Outcome ShellCtx::outcome() const { return fe.host_.last_outcome; }

bool ShellCtx::result_over_match() const { return fe.result_over_match(); }

void ShellCtx::close_result_dialog() {
    if (!fe.host_.result_kept) return;
    fe.host_.result_kept = false;
    if (fe.skirmish_) fe.release_match();
}

Race ShellCtx::match_race() const {
    static const bool old = std::getenv("OMC_OPTIONS_RACE_OLD") != nullptr;
    return old || !fe.skirmish_ ? result().race[0] : Race(fe.skirmish_->human_race());
}

float ShellCtx::result_dialog_ms() const { return fe.host_.result_ms; }

void ShellCtx::return_to_game() {
    if (!fe.result_over_match()) return;
    fe.host_.result_kept = false;
    fe.host_.result_returned = true;
    router.follow("Return to Game");
}

bool ShellCtx::in_match() const { return !fe.load_.worker.busy() && fe.skirmish_ != nullptr && (router.contains(ScreenId::InGame) || router.contains(ScreenId::PauseMenu) || (fe.host_.result_kept && (router.top() == ScreenId::Options || router.top() == ScreenId::LoadGame))); }

const char* ShellCtx::version() const { return omc::kVersion; }

RetailGlue* ShellCtx::retail() {
    if (RetailGlue::switched_off()) return nullptr;
    if (!fe.retail_) fe.retail_ = std::make_unique<RetailGlue>(fe.store_);
    return fe.retail_->ready() ? fe.retail_.get() : nullptr;
}

bool ShellCtx::has_maps_folder_picker() const { return bool(fe.maps_folder_cb_); }

bool ShellCtx::has_arena() const { return fe.arena_ != nullptr; }

ShellCtx::GameData ShellCtx::game_data() {
    if (!fe.game_data_probed_) {
        fe.game_data_probed_ = true;
        const std::string root = settings.get("install_root");
        if (!root.empty()) fe.game_data_ = probe_install(root);
    }
    GameData g;
    g.version = fe.game_data_.version;
    g.valid = fe.game_data_.valid;
    g.verified = fe.game_data_.valid && fe.game_data_.compatible;
    return g;
}

}

}
