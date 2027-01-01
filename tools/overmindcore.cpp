#include <ctime>
#include <array>
#include <filesystem>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <exception>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <thread>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <vector>

#if OMC_HAVE_API
#include "omc/api/server.hpp"
#endif
#include "omc/app/boot.hpp"
#include "omc/app/casc_maps.hpp"
#include "omc/app/frame_monitor.hpp"
#include "omc/app/frame_report.hpp"
#include "omc/app/front_end.hpp"
#include "omc/app/glue_backdrop.hpp"
#include "omc/app/ui_repaint.hpp"
#include "omc/app/unit_pictures.hpp"
#include "omc/app/install.hpp"
#include "omc/app/replay_orders.hpp"
#include "omc/app/map_list.hpp"
#include "omc/app/melee_models.hpp"
#include "omc/app/mission_overlay.hpp"
#include "omc/app/net_session.hpp"
#include "omc/app/plan_hand.hpp"
#include "omc/app/platform.hpp"
#include "omc/platform/app_host.hpp"
#include "omc/app/start_maps.hpp"
#include "omc/app/player_profile.hpp"
#include "omc/app/perf_overlay.hpp"
#include "omc/app/player_variables.hpp"
#include "omc/core/client_identity.hpp"
#include "omc/core/version.hpp"
#include "omc/platform/file.hpp"
#include "omc/casc/storage.hpp"
#include "omc/data/catalog.hpp"
#include "omc/data/catalog_hash.hpp"
#include "omc/data/melee_mods.hpp"
#include "omc/formats/map_archive.hpp"
#include "omc/formats/mpq.hpp"
#include "omc/formats/replay_events.hpp"
#include "omc/formats/png.hpp"
#include "omc/core/frame_prof.hpp"
#include "omc/render/menu_layers.hpp"
#include "omc/render/game_window.hpp"
#include "omc/render/input_script.hpp"
#include "omc/render/offscreen.hpp"
#include "omc/render/overlay_pass.hpp"
#include "omc/render/pipeline_store.hpp"
#include "omc/render/scene.hpp"
#include "omc/render/scene_kept.hpp"
#include "omc/render/terrain_tex.hpp"
#include "omc/render/texture_decode.hpp"
#include "omc/render/vk_helpers.hpp"

using namespace omc;
namespace plat = omc::app::platform;

namespace {

const char kLicenceNotice[] =
    "OvermindCore third-party notices\n"
    "\n"
#if OMC_HAVE_API
    "  API message schema (s2client-proto)\n"
    "      MIT. Vendored verbatim under third_party/s2client-proto/; the upstream LICENSE text\n"
    "      is kept there byte-for-byte, and third_party/s2client-proto/VERSION names the exact\n"
    "      upstream commit these bindings were generated from. This executable contains code\n"
    "      generated from that schema.\n"
    "\n"
    "  Protocol Buffers runtime (libprotobuf)\n"
    "      BSD-3-Clause. Linked statically.\n"
    "\n"
    "  Abseil (libabsl_*)\n"
    "      Apache-2.0. Linked statically, as a dependency of the Protocol Buffers runtime.\n"
    "\n"
    "  utf8_range\n"
    "      MIT. Linked statically, as a dependency of the Protocol Buffers runtime.\n"
    "\n"
#endif
    "  libogg and libtheora (decoder part)\n"
    "      BSD-3-Clause, Copyright (c) 2002-2009 Xiph.org Foundation. Linked statically. The licence\n"
    "      texts are kept in third_party/xiph/ and follow here.\n"
    "\n"
    "      Copyright (C) 2002-2009 Xiph.org Foundation\n"
    "\n"
    "      Redistribution and use in source and binary forms, with or without\n"
    "      modification, are permitted provided that the following conditions\n"
    "      are met:\n"
    "\n"
    "      - Redistributions of source code must retain the above copyright\n"
    "      notice, this list of conditions and the following disclaimer.\n"
    "\n"
    "      - Redistributions in binary form must reproduce the above copyright\n"
    "      notice, this list of conditions and the following disclaimer in the\n"
    "      documentation and/or other materials provided with the distribution.\n"
    "\n"
    "      - Neither the name of the Xiph.org Foundation nor the names of its\n"
    "      contributors may be used to endorse or promote products derived from\n"
    "      this software without specific prior written permission.\n"
    "\n"
    "      THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS\n"
    "      ``AS IS'' AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT\n"
    "      LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR\n"
    "      A PARTICULAR PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL THE FOUNDATION\n"
    "      OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,\n"
    "      SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT\n"
    "      LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,\n"
    "      DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY\n"
    "      THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT\n"
    "      (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE\n"
    "      OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.\n"
    "\n"
    "Everything else in this binary was written for this project.\n";

class PerfFeed {
public:
    void loading(bool on) { overlay_.storage(now_ms(), on, casc::storage_bytes_read()); }

    void defaults(app::FrontEnd& fe) {
        const bool on = std::getenv("OMC_SHOW_FPS") != nullptr || omc::platform::host_debuggable();
        if (on) fe.settings().set_default(app::kPerfOverlayKey, "1");
    }

    void frame(app::FrontEnd& fe, std::uint32_t view_w, std::uint32_t view_h) {
        const double now = now_ms();
        render::FrameLive& live = render::frame_live();
        if (now >= options_at_) {
            options_at_ = now + 250.0;
            const bool was = overlay_.options().on;
            overlay_.configure(app::perf_overlay_options([&fe](const std::string& k) { return fe.settings().get(k); }));
            const app::PerfOverlayOptions& o = overlay_.options();
            if (o.on && !was) {
                live.restart();
                seen_ = live.seq;
                system_at_ = device_at_ = 0.0;
            }
            live.on = o.on || omc::platform::host_mobile();
            live.gpu = o.shows(app::PerfMetric::Gpu);
        }
        loading(fe.showing_loading());
        if (live.seq != hinted_) {
            hinted_ = live.seq;
            omc::platform::host_frame_work(live.frame_ms - live.done[std::size_t(render::LiveSlot::Wait)].ms);
        }
        if (!overlay_.options().on) return;
        if (live.seq != seen_) {
            seen_ = live.seq;
            const auto cell = [&live](render::LiveSlot s) { return live.done[std::size_t(s)]; };
            app::PerfFrame f;
            f.frame_ms = live.frame_ms;
            f.wait_ms = cell(render::LiveSlot::Wait).ms;
            f.sim_ms = cell(render::LiveSlot::Sim).ms;
            f.sim_ticks = cell(render::LiveSlot::Sim).hits;
            if (cell(render::LiveSlot::Gpu).hits) f.gpu_ms = cell(render::LiveSlot::Gpu).ms;
            if (cell(render::LiveSlot::Input).hits) f.input_ms = cell(render::LiveSlot::Input).ms;
            overlay_.frame(now, f);
        }
        if (now >= device_at_) {
            device_at_ = now + 5000.0;
            read_device();
        }
        if (now < system_at_) return;
        system_at_ = now + 500.0;
        const app::PerfOverlayOptions& o = overlay_.options();
        if (o.shows(app::PerfMetric::Memory)) {
            double process = 0.0, own = 0.0;
            plat::process_memory_mb(process, own);
            system_.process_mb = process > 0.0 ? std::optional<double>(process) : std::nullopt;
            system_.private_mb = own > 0.0 ? std::optional<double>(own) : std::nullopt;
            const double heap = omc::platform::host_native_heap_mb();
            system_.heap_mb = heap > 0.0 ? std::optional<double>(heap) : std::nullopt;
        }
        system_.units.reset();
        if (app::MeleeGame* g = fe.active_match(); g && o.shows(app::PerfMetric::Units)) {
            std::size_t n = 0;
            for (const sim::Unit& u : g->world().units()) n += u.alive ? 1 : 0;
            system_.units = n;
        }
        system_.drawn = fe.active_match() && live.drawn >= 0 ? std::optional<std::size_t>(std::size_t(live.drawn)) : std::nullopt;
        system_.width = live.width ? live.width : view_w;
        system_.height = live.height ? live.height : view_h;
        system_.scene_pct = int(render::render_quality().scale_pct);
        overlay_.system(system_);
    }

    void draw(app::FrontEnd& fe, std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
        std::vector<std::string> lines = overlay_.lines(now_ms());
        if (lines.empty()) return;
        render::menu_layers().news.ground(out);
        float sx = 1.0f, sy = 1.0f;
        int ww = 0, wh = 0;
        omc::platform::host_window_size(ww, wh);
        if (ww > 0 && wh > 0) {
            sx = float(view_w) / float(ww);
            sy = float(view_h) / float(wh);
        }
        const float px_per_dp = omc::platform::host_px_per_dp() * sy;
        const int left = insets_.left, top = insets_.top;
        const app::MeleeGame* g = fe.active_match();
        app::PerfOverlayPlace at = app::perf_overlay_place(view_h, fe.settings().ui_scale(), px_per_dp, int(float(left) * sx), int(float(top) * sy),
                                                                 g ? g->objectives_bottom() : 0);
        const render::OverlayFont* before = app::draw::active_font();
        const render::OverlayFont& face = fe.shell_face(app::theme::Face::Standard);
        app::draw::set_active_font(face.valid() ? &face : nullptr);
        if (out.size() != std::size_t(view_w) * view_h * 4) out.assign(std::size_t(view_w) * view_h * 4, 0);
        if (!g) {
            if (omc::platform::touch_mode_on()) lines = app::perf_overlay_strip(lines);
            if (lines.size() == 1) app::perf_overlay_fit(at, lines[0], int(view_w) * 3 / 5);
            at = app::perf_overlay_at_foot(at, view_h, lines.size());
        }
        app::perf_overlay_draw(out, view_w, view_h, lines, at);
        app::draw::set_active_font(before);
    }

private:
    static double now_ms() {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    void read_device() {
        insets_ = omc::platform::host_safe_insets();
        if (!overlay_.options().shows(app::PerfMetric::Temperature)) return;
        double c = 0.0;
        system_.battery_c = omc::platform::host_battery_celsius(c) ? std::optional<double>(c) : std::nullopt;
        const int heat = omc::platform::host_thermal_status();
        system_.thermal_status = heat >= 0 ? std::optional<int>(heat) : std::nullopt;
    }

    app::PerfOverlay overlay_;
    app::PerfSystem system_;
    std::uint64_t hinted_ = 0;
    std::uint64_t seen_ = 0;
    double options_at_ = 0.0, system_at_ = 0.0, device_at_ = 0.0;
    omc::platform::HostInsets insets_;
};

app::InstallInfo resolve_install() {
    app::set_campaign_bank_root(omc::platform::u8string(omc::platform::u8path(plat::config_path()).parent_path()));
    app::pay_left_victory();
    if (plat::config_started_empty()) plat::set_config(app::ShellSettings::kFirstLevelKey, app::ShellSettings::kFirstLevelWaits);
    std::string root = plat::get_config("install_root");
    const std::string chosen = omc::platform::host_data_folder();
    if (!chosen.empty()) root = chosen;
    app::InstallInfo info = root.empty() ? app::InstallInfo{} : app::probe_install(root);
    if (!info.valid && omc::platform::host_open_importer(info.message.empty() ? "The game files could not be read." : info.message)) return {};
    if (!info.valid) {
        const std::string why = app::install_folder_prompt(root, info.message);
        if (!why.empty()) plat::alert(omc::identity::kName, why);
    }
    while (!info.valid) {
        std::string picked = plat::pick_folder("Select your game installation folder");
        if (picked.empty()) {
            const std::string bye = app::install_folder_cancelled();
            if (!bye.empty()) plat::alert(omc::identity::kName, bye);
            return {};
        }
        info = app::probe_install(picked);
        if (info.valid) {
            std::string note;
            if (!plat::save_folder("install_root", picked, "", note)) plat::alert(omc::identity::kName, note);
        } else {
            plat::alert(omc::identity::kName,
                            "That folder is not a valid game installation:\n" + info.message +
                                "\n\nPick the folder that contains SC2Data.");
        }
    }
    {
        std::filesystem::path root_path = omc::platform::u8path(info.install_root);
        if (root_path.filename().empty() && root_path.has_parent_path()) root_path = root_path.parent_path();
        app::PlayerVariables::set_install_name(omc::platform::u8string(root_path.filename()));
    }
    return info;
}

#if OMC_HAVE_API
class ClientHost final : public omc::api::Host {
public:
    ClientHost(app::FrontEnd& fe, casc::Storage& store, data::Catalog& cat,
               const app::InstallInfo& info)
        : fe_(fe), store_(store), cat_(cat), info_(info) {}

    void set_frame_view(std::uint32_t w, std::uint32_t h) {
        view_w_ = w;
        view_h_ = h;
    }

    bool create_match(std::vector<std::uint8_t> map_bytes, app::Race p0, app::Race p1,
                      std::string& error) override {
        fe_.end_match();
        try {
            map_name_ = app::read_casc_map_name(map_bytes);
            fe_.begin_match(std::move(map_bytes), p0, p1);
        } catch (const std::exception& e) {
            error = std::string("the map did not load: ") + e.what();
            return false;
        }
        if (!fe_.active_match()) {
            error = "the map loaded but no match was created";
            return false;
        }
        apply_realtime();
        return true;
    }

    void leave_match() override { fe_.end_match(); }
    app::MeleeGame* match() override { return fe_.active_match(); }
    const formats::LoadedMap* map() override { return fe_.active_map(); }
    std::string map_name() const override { return map_name_; }
    const data::Catalog* catalog() const override { return &cat_; }

    bool read_map_file(const std::string& path, std::vector<std::uint8_t>& bytes,
                       std::string& error) override {
        std::ifstream in(omc::platform::u8path(path), std::ios::binary);
        if (!in) {
            error = "cannot open " + path;
            return false;
        }
        bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        if (bytes.empty()) {
            error = path + " is empty";
            return false;
        }
        return true;
    }

    int step(int ticks) override {
        app::MeleeGame* game = fe_.active_match();
        if (!game) return 0;
        const bool was_paused = game->paused();
        game->set_paused(false);
        const float tick_ms = (1000.0f / float(sim::World::kTicksPerSecond)) /
                              float(app::GameClock::multiplier(game->speed()));
        render::InputState in;
        in.view_w = view_w_;
        in.view_h = view_h_;
        std::vector<render::SceneInstance> scene;
        render::Camera cam;
        std::vector<std::uint8_t> overlay;
        for (int i = 0; i < ticks; ++i) {
            const int before = game->world().tick();
            for (int guard = 0; guard < kStepGuard && game->world().tick() == before; ++guard) {
                if (!fe_.step(in, tick_ms, scene, cam)) break;
                fe_.build_overlay(view_w_, view_h_, overlay);
                if (!fe_.active_match()) break;
                if (fe_.active_match()->mission_hooks().hold.waits(fe_.active_match()->pause_menu_open())) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                    --guard;
                }
            }
            game = fe_.active_match();
            if (!game) return before;
        }
        game->set_paused(was_paused);
        return game->world().tick();
    }

    void set_realtime(bool on) override {
        realtime_ = on;
        apply_realtime();
    }

    std::string game_version() const override { return omc::kVersion; }
    std::uint32_t data_build() const override {
        return std::uint32_t(std::atoi(info_.build.c_str()));
    }
    std::vector<std::string> mod_names() const override {
        std::vector<std::string> out;
        for (const char* mod : data::kMeleeMods) out.push_back(std::string("mods/") + mod + ".sc2mod");
        return out;
    }
    std::string truth_data_dir() const override {
        const char* env = std::getenv("TRUTH_DATA_DIR");
        return env ? std::string(env) : std::string();
    }

private:
    static constexpr int kStepGuard = 4;

    void apply_realtime() {
        if (app::MeleeGame* game = fe_.active_match()) game->set_paused(!realtime_);
    }

    app::FrontEnd& fe_;
    casc::Storage& store_;
    data::Catalog& cat_;
    const app::InstallInfo& info_;
    std::string map_name_;
    bool realtime_ = false;
    std::uint32_t view_w_ = 0, view_h_ = 0;
};
#endif

void print_replay_event_table() {
    std::printf("replay event table, build %u\n", formats::kReplayProtocolBuild);
    for (const app::EventRow& row : app::replay_event_table()) {
        std::printf("%-12s %-50s %s\n", app::replay_event_bucket_name(row.bucket), row.name, row.why);
    }
    std::printf("\nAn event name with no row here is UNLISTED, and an unlisted event refuses the "
                "replay that carries it.\n");
}

int print_replay_events(const std::string& path) {
    std::ifstream f(omc::platform::u8path(path), std::ios::binary);
    if (!f) {
        std::printf("overmindcore: cannot open %s\n", path.c_str());
        return 1;
    }
    const std::vector<uint8_t> image((std::istreambuf_iterator<char>(f)),
                                     std::istreambuf_iterator<char>());
    try {
        const formats::ReplayVersion version = formats::decode_replay_version(image);
        std::printf("%s\nrecorded on build %u, %u game loops\n", path.c_str(), version.base_build,
                    version.elapsed_game_loops);
        formats::require_protocol_build(version);
        formats::Mpq archive = formats::Mpq::open(std::vector<uint8_t>(image));
        const std::vector<formats::ReplayEvent> events =
            formats::decode_game_events(archive.read_file("replay.game.events"));

        std::map<std::string, size_t> census;
        for (const formats::ReplayEvent& e : events) census[e.name] += 1;
        std::printf("%zu events decoded, %zu distinct names\n", events.size(), census.size());
        for (const auto& kv : census) {
            std::printf("%-12s %-50s %zu\n",
                        app::replay_event_bucket_name(app::replay_event_bucket(kv.first)),
                        kv.first.c_str(), kv.second);
        }

        size_t inert = 0;
        const std::vector<app::ReplayCommand> commands = app::translate_commands(events, &inert);
        std::printf("translated %zu commands, %zu inert events\n", commands.size(), inert);
        app::OrderLog log;
        const app::OrdersOutcome outcome = app::events_to_orders(commands, log);
        if (!outcome.ok) {
            std::printf("no order log: this translation is blocked on\n");
            for (const std::string& b : outcome.blockers) std::printf("  %s\n", b.c_str());
        }
        return 0;
    } catch (const std::exception& e) {
        std::printf("refused: %s\n", e.what());
        return 2;
    }
}

struct ScriptedClick { int frame = 0; float x0 = 0, y0 = 0, x1 = 0, y1 = 0; bool right = false; bool hover = false; };
struct ScriptedKey { int frame = 0; std::string spec; };
struct ScriptedMods { int frame = 0; int frames = 2; std::string mods; };

struct HeadlessMove {
    std::uint32_t frame = 0;
    float x = 0.0f, y = 0.0f;
    std::string key;
    std::string screen;
    std::string boot;
    float dt = -1.0f;
};

struct StartArgs {
    bool want_listen = false, want_skirmish = false;
    std::vector<std::pair<int, std::string>> png_at;
    render::LastPainted last_painted;
    std::uint32_t canvas_w = 1280, canvas_h = 720;
    uint32_t exit_after = 0;
    std::vector<std::pair<int, std::pair<float, float>>> cam_at;
    bool headless = false;
    std::vector<ScriptedClick> click_at;
    std::vector<ScriptedKey> key_at;
    std::vector<std::pair<int, std::string>> screen_at;
    std::vector<ScriptedMods> mods_at;
    std::vector<ScriptedKey> text_at;
    std::vector<std::pair<int, float>> damage_at;
    std::vector<std::pair<int, std::string>> create_at;
    bool no_fog = false;
    bool no_hud = false;
    float cam_hoff = 0.0f;
    bool cam_hoff_set = false;
    float cam_dist = 0.0f;
    std::string want_map;
#if OMC_HAVE_API
    int api_port = omc::api::kDefaultPort;
#endif
    std::vector<std::string> script_args;

    void read_script() {
        if (const char* sp = std::getenv("OMC_INPUT_SCRIPT"); sp && sp[0]) {
            std::ifstream sf(omc::platform::u8path(sp));
            std::string line;
            while (std::getline(sf, line)) {
                if (const std::size_t h = line.find('#'); h != std::string::npos) line.resize(h);
                std::size_t q = 0;
                while (q < line.size()) {
                    while (q < line.size() && std::isspace(static_cast<unsigned char>(line[q]))) ++q;
                    std::size_t e = q;
                    while (e < line.size() && !std::isspace(static_cast<unsigned char>(line[e]))) ++e;
                    if (e > q) script_args.push_back(line.substr(q, e - q));
                    q = e;
                }
            }
            std::printf("overmindcore: OMC_INPUT_SCRIPT %s: %zu tokens\n", sp, script_args.size());
        }
    }

    int read_scripted(const std::string& arg, const std::string& spec) {
        const std::size_t colon = spec.find(':');
        render::InputState probe;
        bool ok = colon != std::string::npos && colon > 0 && colon + 1 < spec.size();
        if (ok) {
            const int n = std::atoi(spec.substr(0, colon).c_str());
            std::string rest = spec.substr(colon + 1);
            if (arg == "--key-at") {
                ok = render::apply_key_spec(probe, rest);
                if (ok) key_at.push_back({n, rest});
            } else if (arg == "--mods-at") {
                ScriptedMods sm;
                sm.frame = n;
                const std::size_t c2 = rest.find(':');
                if (c2 != std::string::npos) {
                    sm.frames = std::atoi(rest.substr(c2 + 1).c_str());
                    rest.resize(c2);
                }
                sm.mods = rest;
                ok = sm.frames > 0 && render::apply_modifiers(probe, rest);
                if (ok) mods_at.push_back(sm);
            } else {
                text_at.push_back({n, rest});
            }
        }
        if (!ok) {
            std::fprintf(stderr, "overmindcore: %s %s: not understood\n", arg.c_str(), spec.c_str());
            return 2;
        }
        return 0;
    }

    int read(int argc, char** argv) {
        for (int i = 1; i < argc; ++i) {
            const std::string arg = argv[i];
            if (arg == "--listen") want_listen = true;
            else if (arg == "--skirmish") want_skirmish = true;
            else if (arg == "--png-at" && i + 1 < argc) {
                const std::string spec = argv[++i];
                const std::size_t colon = spec.find(':');
                if (colon != std::string::npos) png_at.emplace_back(std::atoi(spec.substr(0, colon).c_str()), spec.substr(colon + 1));
            }
            else if (arg == "--exit-after" && i + 1 < argc) exit_after = uint32_t(std::atoi(argv[++i]));
            else if (arg == "--canvas" && i + 1 < argc) {
                const std::string spec = argv[++i];
                const std::size_t x = spec.find_first_of("xX");
                if (x != std::string::npos) {
                    const int w = std::atoi(spec.substr(0, x).c_str());
                    const int h = std::atoi(spec.substr(x + 1).c_str());
                    if (w >= 320 && h >= 240 && w <= 8192 && h <= 8192) {
                        canvas_w = uint32_t(w);
                        canvas_h = uint32_t(h);
                    }
                }
            }
            else if (arg == "--map" && i + 1 < argc) want_map = argv[++i];
            else if (arg == "--no-fog") no_fog = true;
            else if (arg == "--no-hud") no_hud = true;
            else if (arg == "--cam-dist" && i + 1 < argc) cam_dist = float(std::atof(argv[++i]));
            else if (arg == "--cam-hoff" && i + 1 < argc) { cam_hoff = float(std::atof(argv[++i])); cam_hoff_set = true; }
            else if (arg == "--cam-at" && i + 1 < argc) {
                const std::string spec = argv[++i];
                float cx = 0, cy = 0;
                int n = 0;
                if (std::sscanf(spec.c_str(), "%d:%f,%f", &n, &cx, &cy) == 3) cam_at.push_back({n, {cx, cy}});
            }
            else if (arg == "--create-at" && i + 1 < argc) {
                const std::string spec = argv[++i];
                const std::size_t c0 = spec.find(':');
                if (c0 != std::string::npos) create_at.push_back({std::atoi(spec.c_str()), spec.substr(c0 + 1)});
            }
            else if (arg == "--damage-at" && i + 1 < argc) {
                int n = 0;
                float fr = 0;
                if (std::sscanf(argv[++i], "%d:%f", &n, &fr) == 2) damage_at.push_back({n, fr});
            }
            else if (arg == "--headless") headless = true;
            else if (arg == "--screen" && i + 1 < argc) app::FrontEnd::request_boot_screen(argv[++i]);
            else if (arg == "--click-at" && i + 1 < argc) {
                const std::string spec = argv[++i];
                ScriptedClick ck;
                if (std::sscanf(spec.c_str(), "%d:%f,%f", &ck.frame, &ck.x0, &ck.y0) == 3) {
                    ck.x1 = ck.x0;
                    ck.y1 = ck.y0;
                    click_at.push_back(ck);
                }
            }
            else if (arg == "--rclick-at" && i + 1 < argc) {
                const std::string spec = argv[++i];
                ScriptedClick ck;
                if (std::sscanf(spec.c_str(), "%d:%f,%f", &ck.frame, &ck.x0, &ck.y0) == 3) {
                    ck.x1 = ck.x0;
                    ck.y1 = ck.y0;
                    ck.right = true;
                    click_at.push_back(ck);
                }
            }
            else if (arg == "--drag-at" && i + 1 < argc) {
                const std::string spec = argv[++i];
                ScriptedClick ck;
                if (std::sscanf(spec.c_str(), "%d:%f,%f,%f,%f", &ck.frame, &ck.x0, &ck.y0, &ck.x1, &ck.y1) == 5) click_at.push_back(ck);
            }
            else if (arg == "--hover-at" && i + 1 < argc) {
                const std::string spec = argv[++i];
                ScriptedClick ck;
                if (std::sscanf(spec.c_str(), "%d:%f,%f", &ck.frame, &ck.x0, &ck.y0) == 3) {
                    ck.x1 = ck.x0;
                    ck.y1 = ck.y0;
                    ck.hover = true;
                    click_at.push_back(ck);
                }
            }
            else if (arg == "--screen-at" && i + 1 < argc) {
                const std::string spec = argv[++i];
                const std::size_t colon = spec.find(':');
                if (colon != std::string::npos) screen_at.emplace_back(std::atoi(spec.c_str()), spec.substr(colon + 1));
            }
            else if ((arg == "--key-at" || arg == "--mods-at" || arg == "--text-at") && i + 1 < argc) {
                if (const int bad = read_scripted(arg, argv[++i])) return bad;
            }
#if OMC_HAVE_API
            else if (arg == "--api-port" && i + 1 < argc) api_port = std::atoi(argv[++i]);
#endif
        }
        std::stable_sort(click_at.begin(), click_at.end(), [](const ScriptedClick& a, const ScriptedClick& b) { return a.frame < b.frame; });
        return 0;
    }
};

bool first_args(int argc, char** argv, int& code) {
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--version" || arg == "-v") {
            plat::attach_parent_console();
            std::printf("overmindcore %s\n", omc::kVersion);
            code = 0;
            return true;
        }
        if (arg == "--help" || arg == "-h") {
            plat::attach_parent_console();
            std::printf("overmindcore %s\n\n"
                        "  (no arguments)  launch the client\n"
#if OMC_HAVE_API
                        "  --listen        also serve the client API on 127.0.0.1 (loopback only)\n"
                        "  --api-port N    listen on port N instead of the default %d\n"
#endif
                        "  --skirmish      boot straight into a skirmish\n"
                        "  --licences      print the third-party licence notices and exit\n"
                        "  --replay-event-table  print the closed replay event table and exit\n"
                        "  --replay-events F     decode replay F, print its event census with each\n"
                        "                        event's bucket, and exit\n"
                        "  --version, -v   print the version and exit\n"
                        "  --help, -h      print this and exit\n",
                        omc::kVersion
#if OMC_HAVE_API
                        , omc::api::kDefaultPort
#endif
            );
            code = 0;
            return true;
        }
        if (arg == "--licences" || arg == "--licenses") {
            plat::attach_parent_console();
            std::printf("%s", kLicenceNotice);
            code = 0;
            return true;
        }
        if (arg == "--replay-event-table") {
            plat::attach_parent_console();
            print_replay_event_table();
            code = 0;
            return true;
        }
        if (arg == "--replay-events" && i + 1 < argc) {
            plat::attach_parent_console();
            code = print_replay_events(argv[i + 1]);
            return true;
        }
    }
    return false;
}

std::vector<std::uint8_t> render_ss(casc::Storage& st, const formats::Model& pm, float fov_rad, int cam_bone, float znear, float zfar, std::uint32_t w, std::uint32_t h,
                                    const data::EnvLight* env) {
    const std::uint32_t ss = app::portrait_supersample(w, h, omc::platform::host_mobile());
    app::portrait_dof().px_scale = float(ss);
    if (ss <= 1) return app::render_portrait(st, pm, fov_rad, cam_bone, znear, zfar, w, h, env);
    std::vector<std::uint8_t> big;
    {
        OMC_PROF_SCOPE("bd.portrait");
        big = app::render_portrait(st, pm, fov_rad, cam_bone, znear, zfar, w * ss, h * ss, env);
    }
    if (big.size() != std::size_t(w) * ss * h * ss * 4) return big.empty() ? big : app::render_portrait(st, pm, fov_rad, cam_bone, znear, zfar, w, h, env);
    OMC_PROF_SCOPE("bd.downsample");
    render::frame_prof_count("bd.w", double(w));
    render::frame_prof_count("bd.h", double(h));
    return app::box_downsample(big, w, h, ss);
}

struct Boot {
    app::InstallInfo& info;
    double mem_prev = 0.0;
    const std::chrono::steady_clock::time_point start_t0 = first_marks();
    PerfFeed perf;
    casc::Storage store;
    data::Catalog cat;
    app::MeleeModels models;
    std::optional<plat::LoadingScreen> splash;
    float splash_part = 1.0f;

    explicit Boot(app::InstallInfo& found) : info(found) {}

    void mem_mark(const std::string& stage) {
        if (!std::getenv("OMC_MEM_TRACE")) return;
        double ws = 0.0, pv = 0.0;
        plat::process_memory_mb(ws, pv);
        std::printf("overmindcore: mem stage %-28s private %7.1f MB (+%6.1f)  working set %7.1f MB\n", stage.c_str(), pv, pv - mem_prev, ws);
        std::fflush(stdout);
        mem_prev = pv;
    }

    std::chrono::steady_clock::time_point first_marks() {
        mem_mark("process start");
        if (std::getenv("OMC_MEM_TRACE")) render::mem_mark_fn() = [this](const char* s) { mem_mark(s); };
        const auto start_t0 = std::chrono::steady_clock::now();
        casc::set_default_cache_dir(omc::platform::u8string(omc::platform::u8path(plat::config_path()).parent_path() / "cache"));
        render::set_pipeline_path(omc::platform::u8string(omc::platform::u8path(plat::config_path()).parent_path() / "cache" / "pipelines.bin"));
        return start_t0;
    }

    void start_mark(const char* what) const {
        if (!std::getenv("OMC_START_TRACE")) return;
        std::printf("overmindcore: start %8.0f ms %s\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start_t0).count(), what);
        std::fflush(stdout);
    }

    void memory_parts() const {
        std::size_t ix = 0, en = 0, nm = 0, ci = 0, nmod = 0;
        store.memory_bytes(&ix, &en, &nm, &ci);
        const std::size_t mb = models.memory_bytes(&nmod);
        std::printf("overmindcore: mem parts after boot: store idx %.1f MB, encoding %.1f MB, names %.1f MB, lower-case index %.1f MB; "
                    "%zu models %.1f MB\n", ix / 1048576.0, en / 1048576.0, nm / 1048576.0, ci / 1048576.0, nmod, mb / 1048576.0);
        std::size_t ce = 0, cr = 0;
        cat.memory_bytes(&ce, &cr);
        std::printf("overmindcore: mem parts after boot: catalog entries %.1f MB, catalog resolved cache %.1f MB\n", ce / 1048576.0, cr / 1048576.0);
    }

    bool load() {
        perf.loading(true);
        try {
            const std::vector<app::StartupStep> plan = app::plan_startup(
                {"AbilData.xml", "RequirementData.xml", "RequirementNodeData.xml", "LightData.xml",
                 "TerrainData.xml", "TerrainTexData.xml"});
            splash.emplace(omc::identity::kName);
            if (splash->holds()) splash_part = 0.8f;
            for (std::size_t i = 0; i < plan.size(); ++i) {
                splash->progress(splash_part * float(i) / float(plan.size()), plan[i].label);
                app::run_startup_step(plan[i], info.data_dir, store, cat, models);
                if (i + 1 == plan.size() || plan[i + 1].kind != plan[i].kind) {
                    const char* k = plan[i].kind == app::StartupStep::Kind::OpenStore ? "store indexes"
                                    : plan[i].kind == app::StartupStep::Kind::MeleeCatalog ? "melee catalog"
                                    : plan[i].kind == app::StartupStep::Kind::CatalogFile ? "extra catalog documents"
                                                                                          : "boot models";
                    mem_mark(k);
                    start_mark(k);
                }
            }
            if (std::getenv("OMC_MEM_TRACE")) memory_parts();
            splash->progress(splash_part, app::stage_text(app::kStageMenu));
            if (!splash->holds()) splash.reset();
        } catch (const std::exception& e) {
            splash.reset();
            plat::alert(omc::identity::kName, std::string("Failed to load game data:\n") + e.what());
            return false;
        }
        return true;
    }
};

struct Client : StartArgs {
    Boot& boot;
    app::InstallInfo& info;
    PerfFeed& perf;
    casc::Storage& store;
    data::Catalog& cat;
    app::MeleeModels& models;
    std::optional<plat::LoadingScreen>& splash;
    float& splash_part;
    app::FrontEnd fe;
    app::NetSessionConfig net_cfg = net_setup();
    app::NetSession net_session = app::NetSession(net_cfg);
    std::vector<plat::MapEntry> casc_entries;
    std::string maps_dir = first_settings();
    std::vector<plat::MapEntry> folder_entries;
    const bool maps_in_window = !std::getenv("OMC_START_SERIAL_OLD") && !headless && !exit_after && !want_listen && !want_skirmish && want_map.empty();
    const bool client_ready = set_up();
#if OMC_HAVE_API
    ClientHost host = ClientHost(fe, store, cat, info);
    omc::api::Server server;
#endif
    std::optional<app::StartJob> start_job, menu_job;
    const bool menu_in_window = maps_in_window && !std::getenv("OMC_START_MENU_OLD");
    bool maps_wait = maps_in_window, first_frame = true, first_shown = false;
    float start_part = 0.0f;

    Client(StartArgs& args, Boot& b)
        : StartArgs(std::move(args)), boot(b), info(b.info), perf(b.perf), store(b.store), cat(b.cat), models(b.models), splash(b.splash), splash_part(b.splash_part), fe(cat, models, store) {}

    ~Client() { app::stop_frame_report(); }

    void mem_mark(const std::string& stage) { boot.mem_mark(stage); }
    void start_mark(const char* what) const { boot.start_mark(what); }

    app::NetSessionConfig net_setup() {
        mem_mark("front end");
        fe.set_config_io(plat::get_config, plat::set_config);
        perf.defaults(fe);
        fe.set_top_layer([&](std::uint32_t w, std::uint32_t h, std::vector<std::uint8_t>& out) { perf.draw(fe, w, h, out); });
        fe.set_menu_data_dir(info.data_dir);
        app::NetSessionConfig net_cfg;
        net_cfg.identity = app::local_session_identity();
        net_cfg.identity.install_build = info.build;
        net_cfg.identity.data_hash = data::sim_data_hash(cat);
        std::random_device dice;
        for (std::uint8_t& b : net_cfg.uid) b = std::uint8_t(dice());
        net_cfg.host_seed = (std::uint64_t(dice()) << 32) | dice();
        net_cfg.report_dir = omc::platform::u8string(omc::platform::u8path(plat::config_path()).parent_path() / "reports");
        net_cfg.return_path = omc::platform::u8string(omc::platform::u8path(plat::config_path()).parent_path() / "lan_return.bin");
        net_cfg.unit_known = [&cat = cat](const std::string& id) { return cat.find("CUnit", id) != nullptr; };
        return net_cfg;
    }

    std::vector<plat::MapEntry> with_casc(std::vector<plat::MapEntry> folder) const {
        if (!app::map_kinds_old()) app::add_imported_maps(folder, app::imported_maps_dir(plat::config_path()));
        folder.insert(folder.end(), casc_entries.begin(), casc_entries.end());
        return folder;
    }

    std::string first_settings() {
        fe.set_net(&net_session);
        std::string maps_dir = plat::get_config("maps_dir");
        fe.set_double_click_ms(plat::double_click_ms());
        fe.set_start_countdown((!headless && !exit_after && !want_listen) || std::getenv("OMC_START_COUNTDOWN") != nullptr);
        fe.set_clipboard_callback(plat::clipboard_text);
        fe.set_wall_clock([] { return std::time(nullptr); });
        fe.set_open_folder_callback(plat::open_folder);
        fe.set_about(kLicenceNotice, plat::config_path());
        return maps_dir;
    }

    void find_maps(app::StartProgress& progress) {
        casc_entries = app::cached_store_maps(store, app::start_scan_threads(), progress);
        if (!progress.cancel.load()) folder_entries = plat::list_maps(maps_dir.empty() ? info.install_root : maps_dir);
    }

    bool set_up() {
        if (!maps_in_window) {
            splash.reset();
            app::StartProgress progress;
            find_maps(progress);
            fe.set_maps(with_casc(std::move(folder_entries)));
            start_mark("map list");
        }
        set_folder_callbacks();
        set_renderers();
        set_folders();
        fe.set_texture_callback([&](formats::Model& ground, const formats::LoadedMap& lm) { render::texture_map_ground(ground, store, lm); });
        app::unit_pictures() = [](const formats::Model& m, const casc::Storage& from) {
            if (!render::world_async_loads()) return true;
            return render::upload_slices_old() ? render::request_model_textures(m, &from, std::string(), 0) : render::model_uploaded(m);
        };
        return true;
    }

    void set_folder_callbacks() {
        fe.set_maps_folder_callback([&] {
            std::string d = plat::pick_folder("Select a folder that contains .SC2Map files");
            if (d.empty()) return;
            std::string note;
            if (!plat::save_folder("maps_dir", d, "", note)) {
                plat::alert(omc::identity::kName, note);
                return;
            }
            fe.set_maps(with_casc(plat::list_maps(d)));
        });
        if (!omc::platform::host_mobile()) app::set_map_import_picker([] { return plat::pick_folder("Select a folder with maps to import"); });
        fe.set_game_folder_callback([]() -> std::string {
            if (omc::platform::host_open_importer("")) return std::string();
            const std::string d = plat::pick_folder("Select your game installation folder");
            if (d.empty()) return std::string();
            const app::InstallInfo probe = app::probe_install(d);
            if (!probe.valid) return "That folder is not a valid game installation: " + probe.message;
            std::string note;
            plat::save_folder("install_root", d, "Game folder saved. It is used the next time the client starts.", note);
            return note;
        });
        fe.set_replays_folder_callback([this]() -> std::string {
            const std::string d = plat::pick_folder("Select the folder for match recordings");
            if (d.empty()) return std::string();
            std::string note;
            if (plat::save_folder("replays_dir", d, "Replays folder set.", note)) fe.set_replays_dir(d);
            return note;
        });
    }

    void set_renderers() {
        fe.set_console_renderer([this](casc::Storage& st, const data::Catalog& c, const std::string& skin, std::uint32_t w, std::uint32_t h) {
            app::ConsoleView cv;
            cv.frame_w = float(w);
            cv.frame_h = float(h);
            cv.map_env = &fe.map_environment();
            return app::render_console_models(st, c, skin, w, cv);
        });
        fe.set_backdrop_renderer(render_ss);
        fe.set_backdrop_scene_renderer([](casc::Storage& st, const std::vector<app::CutsceneActorPose>& a, const render::Camera& c, std::uint32_t w, std::uint32_t h, const data::EnvLight* env) {
            return app::render_cutscene(st, a, c, w, h, env);
        });
        fe.set_portrait_renderer([this](casc::Storage& st, const formats::Model& pm, float fov_rad, int cam_bone, float znear, float zfar, std::uint32_t w,
                                              std::uint32_t h, const data::EnvLight* env) {
            const char* mp = std::getenv("OMC_PORTRAIT_MAP_POST");
            if (!mp && !std::getenv("OMC_PORTRAIT_OWN_POST")) mp = "ce";
            const data::EnvLight& me = fe.map_environment();
            if (!mp || !env || !me.found) return render_ss(st, pm, fov_rad, cam_bone, znear, zfar, w, h, env);
            data::EnvLight pl = *env;
            for (const auto& kv : me.params) {
                const bool col = kv.first == "Colorize" || kv.first.compare(0, 12, "Colorization") == 0;
                if ((col && std::strchr(mp, 'c')) || (kv.first == "OperatorHDR" && std::strchr(mp, 'o'))) pl.params[kv.first] = kv.second;
            }
            if (std::strchr(mp, 'e') && me.has_hdr && me.hdr_exposure > 0.0) {
                pl.hdr_exposure = me.hdr_exposure;
                pl.has_hdr = true;
                pl.params["HDRExposure"] = me.hdr_exposure;
            }
            return render_ss(st, pm, fov_rad, cam_bone, znear, zfar, w, h, &pl);
        });
    }

    void set_folders() {
        std::string rd = plat::get_config("replays_dir");
        if (rd.empty()) {
            const std::string cfgp = plat::config_path();
            const std::size_t cut = cfgp.find_last_of("/\\");
            rd = (cut == std::string::npos ? std::string(".") : cfgp.substr(0, cut)) + "/replays";
        }
        fe.set_replays_dir(rd);
        std::string sd = plat::get_config("saves_dir");
        if (sd.empty()) {
            const std::string cfgp = plat::config_path();
            const std::size_t cut = cfgp.find_last_of("/\\");
            sd = (cut == std::string::npos ? std::string(".") : cfgp.substr(0, cut)) + "/saves";
        }
        fe.set_saves_dir(sd);
        app::set_match_history_path(omc::platform::u8string(omc::platform::u8path(plat::config_path()).parent_path() / "match_history.txt"));
    }

    bool listen() {
#if OMC_HAVE_API
        if (want_listen) {
            std::string err;
            if (!server.start(api_port, err)) {
                plat::attach_parent_console();
                std::fprintf(stderr, "overmindcore: --listen failed on port %d: %s\n", api_port,
                             err.c_str());
                plat::alert(omc::identity::kName,
                                "Could not open the API port " + std::to_string(api_port) + ":\n" +
                                    err);
                return false;
            }
            plat::attach_parent_console();
            std::printf("overmindcore: API listening on ws://127.0.0.1:%d/sc2api\n", api_port);
            std::fflush(stdout);
            fe.enter_lobby();
        }
#else
        if (want_listen) {
            plat::attach_parent_console();
            std::fprintf(stderr, "overmindcore: --listen: this build has no API server (configure with -DOMC_API=ON)\n");
            return false;
        }
#endif
        return true;
    }

    void warm_types(const char* wt) {
        const auto t0 = std::chrono::steady_clock::now();
        std::vector<const formats::Model*> ms;
        std::string all = wt;
        for (std::size_t p = 0; p < all.size();) {
            std::size_t e = all.find(',', p);
            if (e == std::string::npos) e = all.size();
            if (const formats::Model* m = models.ensure(store, all.substr(p, e - p))) ms.push_back(m);
            p = e + 1;
        }
        const auto t1 = std::chrono::steady_clock::now();
        for (bool ready = false; !ready;) {
            ready = true;
            for (const formats::Model* m : ms) ready = render::request_model_textures(*m, &store, "", 0) && ready;
            if (!ready) std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        const auto t2 = std::chrono::steady_clock::now();
        const render::TextureDecodePool* pool = render::TextureDecodePool::existing();
        std::printf("overmindcore: OMC_WARM_TYPES %zu models: read %.0f ms, textures decoded %.0f ms, %.1f MB held decoded\n", ms.size(),
                    std::chrono::duration<double, std::milli>(t1 - t0).count(), std::chrono::duration<double, std::milli>(t2 - t1).count(),
                    pool ? double(pool->bytes()) / 1048576.0 : 0.0);
    }

    void create_units(const char* dc) {
        const std::string all = dc;
        std::size_t p = 0;
        int made = 0, asked = 0;
        while (p < all.size()) {
            std::size_t e = all.find(';', p);
            if (e == std::string::npos) e = all.size();
            const std::string spec = all.substr(p, e - p);
            p = e + 1;
            const std::size_t c1 = spec.find(':'), c2 = c1 == std::string::npos ? c1 : spec.find(':', c1 + 1);
            if (c2 == std::string::npos) continue;
            ++asked;
            const std::size_t c3 = spec.find(':', c2 + 1);
            if (fe.active_match()->debug_create(spec.substr(0, c1), std::strtof(spec.c_str() + c1 + 1, nullptr),
                                                std::strtof(spec.c_str() + c2 + 1, nullptr),
                                                c3 == std::string::npos ? -1000.0f : std::strtof(spec.c_str() + c3 + 1, nullptr)))
                ++made;
        }
        std::printf("overmindcore: OMC_DEBUG_CREATE stood %d of %d\n", made, asked);
    }

    void open_map() {
        std::vector<std::uint8_t> bytes;
        const bool from_casc = want_map.rfind("casc:", 0) == 0;
        if (from_casc) {
            fe.set_mission_map_path(want_map.substr(5));
            try {
                bytes = store.read_by_name(want_map.substr(5));
            } catch (const std::exception&) {
            }
        } else {
            std::ifstream mf(omc::platform::u8path(want_map), std::ios::binary);
            bytes.assign(std::istreambuf_iterator<char>(mf), std::istreambuf_iterator<char>());
        }
        app::Race human_race = app::Race::Terran;
        if (const char* rc = std::getenv("OMC_MAP_RACE")) {
            const std::string r = rc;
            if (r == "Zerg") human_race = app::Race::Zerg;
            else if (r == "Protoss") human_race = app::Race::Protoss;
        }
        app::Race other_race = app::Race::Terran;
        if (const char* rc = std::getenv("OMC_MAP_RACE2")) {
            const std::string r = rc;
            if (r == "Zerg") other_race = app::Race::Zerg;
            else if (r == "Protoss") other_race = app::Race::Protoss;
        }
        fe.set_observe_next(std::getenv("OMC_MAP_AI_VS_AI") != nullptr);
        fe.set_portrait_full_rate(!png_at.empty());
        const bool ok = (from_casc || !bytes.empty()) && fe.begin_match(std::move(bytes), human_race, other_race);
        mem_mark("match begun (map, setup)");
        if (const char* wt = std::getenv("OMC_WARM_TYPES"); wt && fe.active_match()) warm_types(wt);
        if (const char* dc = std::getenv("OMC_DEBUG_CREATE"); dc && fe.active_match()) create_units(dc);
        if (const char* dm = std::getenv("OMC_DEBUG_MORPH"); dm && fe.active_match() && !std::getenv("OMC_DEBUG_MORPH_AT")) {
            const std::string spec = dm;
            const std::size_t c1 = spec.find(':');
            const bool went = c1 != std::string::npos && fe.active_match()->debug_morph(spec.substr(0, c1), spec.substr(c1 + 1));
            std::printf("overmindcore: OMC_DEBUG_MORPH %s: %d\n", spec.c_str(), int(went));
        }
        std::printf("overmindcore: --map %s: begin_match %d, match %s, error '%s'\n", want_map.c_str(), int(ok),
                    fe.active_match() ? "up" : "none", fe.last_match_error().c_str());
        std::fflush(stdout);
    }

    void first_match() {
        if (want_skirmish) fe.enter_skirmish();
        if (!want_map.empty()) open_map();
    }

    void aim_camera(int cam_frame) {
        if (app::MeleeGame* g = fe.active_match(); g && !cam_at.empty()) {
            const std::pair<float, float>* want = nullptr;
            for (const auto& ca : cam_at)
                if (ca.first <= cam_frame) want = &ca.second;
            if (want) g->camera_control().focus = {want->first, want->second, g->ground_z_at(want->first, want->second)};
            if (want && cam_dist > 0.0f) g->camera_control().distance = cam_dist;
            if (want && cam_hoff_set) g->camera_control().height_offset = cam_hoff;
        }
    }

    void count_memory(int cam_frame) {
        double ws = 0.0, pv = 0.0;
        plat::process_memory_mb(ws, pv);
        const double gl = double(render::gpu_alloc_bytes()[0].load()) / 1048576.0, gh = double(render::gpu_alloc_bytes()[1].load()) / 1048576.0;
        const render::TextureDecodePool* dp = render::TextureDecodePool::existing();
        const double pool_mb = dp ? double(dp->bytes()) / 1048576.0 : 0.0;
        render::frame_prof_count("mem.ram_mb", ws);
        render::frame_prof_count("mem.private_mb", pv);
        render::frame_prof_count("mem.gpu_local_mb", gl);
        render::frame_prof_count("mem.gpu_host_mb", gh);
        render::frame_prof_count("mem.decode_pool_mb", pool_mb);
        if (std::getenv("OMC_MEM_TRACE") && (cam_frame == 2 || cam_frame % 3600 == 0)) {
            app::MeleeGame* mg = fe.active_match();
            std::printf("overmindcore: mem frame %d tick %u units %zu: ram %.0f MB (private %.0f), gpu local %.0f MB host %.0f MB, decode pool %.0f MB\n",
                        cam_frame, mg ? unsigned(mg->world().tick()) : 0u, mg ? mg->world().units().size() : std::size_t(0), ws, pv, gl, gh, pool_mb);
            std::size_t ix = 0, en = 0, nm = 0, ci = 0, nmod = 0;
            store.memory_bytes(&ix, &en, &nm, &ci);
            const std::size_t mb = models.memory_bytes(&nmod);
            std::printf("overmindcore: mem parts frame %d: store idx %.1f MB, encoding %.1f MB, names %.1f MB, lower-case index %.1f MB; "
                        "%zu models %.1f MB\n", cam_frame, ix / 1048576.0, en / 1048576.0, nm / 1048576.0, ci / 1048576.0, nmod, mb / 1048576.0);
            std::size_t ce = 0, cr = 0;
            cat.memory_bytes(&ce, &cr);
            std::printf("overmindcore: mem parts frame %d: catalog entries %.1f MB, catalog resolved cache %.1f MB\n", cam_frame, ce / 1048576.0, cr / 1048576.0);
            std::fflush(stdout);
        }
    }

    void change_units(int cam_frame) {
        if (app::MeleeGame* g = fe.active_match(); g && !create_at.empty())
            for (const auto& ca : create_at)
                if (ca.first == cam_frame) {
                    const std::string& s = ca.second;
                    const std::size_t c1 = s.find(':'), c2 = c1 == std::string::npos ? c1 : s.find(':', c1 + 1);
                    if (c2 != std::string::npos)
                        g->debug_create(s.substr(0, c1), std::strtof(s.c_str() + c1 + 1, nullptr), std::strtof(s.c_str() + c2 + 1, nullptr));
                }
        if (app::MeleeGame* g = fe.active_match(); g && !damage_at.empty())
            for (const auto& da : damage_at)
                if (da.first == cam_frame)
                    for (const sim::Unit& cu : g->world().units())
                        if (cu.alive && cu.player >= 0 && cu.hp_max.raw() > 0) {
                            sim::Unit& mu = g->world().unit(cu.id);
                            mu.hp = sim::Fixed::from_double(mu.hp_max.to_double() * double(da.second));
                        }
    }

    render::InputState scripted_input(const render::InputState& in, int cam_frame) {
        render::InputState scripted = in;
        for (const auto& ck : click_at) {
            if (cam_frame < ck.frame) continue;
            const bool drag = ck.x1 != ck.x0 || ck.y1 != ck.y0;
            const int k = cam_frame - ck.frame;
            scripted.mouse_x = (drag && k >= 1) ? ck.x1 : ck.x0;
            scripted.mouse_y = (drag && k >= 1) ? ck.y1 : ck.y0;
            scripted.mouse_dx = scripted.mouse_dy = 0.0f;
            if (k == 0) {
                char mk[96];
                std::snprintf(mk, sizeof(mk), "%s@%.0f;%.0f", ck.hover ? "hover" : ck.right ? "rclick" : drag ? "drag" : "click", double(ck.x0), double(ck.y0));
                render::frame_prof_mark(mk);
            }
            if (ck.hover) continue;
            const int up = drag ? 3 : 1;
            scripted.left_pressed = !ck.right && k == 0;
            scripted.left_down = !ck.right && k >= 0 && k < up;
            scripted.left_released = !ck.right && k == up;
            scripted.right_pressed = ck.right && k == 0;
            scripted.right_down = ck.right && k >= 0 && k < up;
            scripted.right_released = ck.right && k == up;
        }
        for (const auto& ma : mods_at)
            if (cam_frame >= ma.frame && cam_frame < ma.frame + ma.frames) render::apply_modifiers(scripted, ma.mods);
        for (const auto& sa : screen_at)
            if (cam_frame == sa.first) {
                app::FrontEnd::request_boot_screen(sa.second);
                render::frame_prof_mark("screen:" + sa.second);
            }
        for (const auto& ka : key_at)
            if (cam_frame == ka.frame) {
                render::apply_key_spec(scripted, ka.spec);
                render::frame_prof_mark("key:" + ka.spec);
                std::printf("overmindcore: frame %d: key %s\n", cam_frame, ka.spec.c_str());
                std::fflush(stdout);
            }
        for (const auto& ta : text_at)
            if (cam_frame == ta.frame) scripted.text += ta.spec;
        return scripted;
    }

    void morph_units() {
        if (const char* at = std::getenv("OMC_DEBUG_MORPH_AT"); at && fe.active_match()) {
            static bool morphed = false;
            if (!morphed && fe.active_match()->world().tick() >= std::atoi(at))
                if (const char* dm = std::getenv("OMC_DEBUG_MORPH")) {
                    morphed = true;
                    const std::string all = dm;
                    for (std::size_t p = 0; p < all.size();) {
                        std::size_t e = all.find(';', p);
                        if (e == std::string::npos) e = all.size();
                        const std::string spec = all.substr(p, e - p);
                        p = e + 1;
                        const std::size_t c1 = spec.find(':');
                        const bool went = c1 != std::string::npos && fe.active_match()->debug_morph(spec.substr(0, c1), spec.substr(c1 + 1));
                        std::printf("overmindcore: OMC_DEBUG_MORPH %s at tick %d: %d\n", spec.c_str(), fe.active_match()->world().tick(), int(went));
                    }
                }
        }
        if (const char* at2 = std::getenv("OMC_DEBUG_MORPH2_AT"); at2 && fe.active_match()) {
            static bool morphed2 = false;
            if (!morphed2 && fe.active_match()->world().tick() >= std::atoi(at2))
                if (const char* dm = std::getenv("OMC_DEBUG_MORPH2")) {
                    morphed2 = true;
                    const std::string all = dm;
                    for (std::size_t p = 0; p < all.size();) {
                        std::size_t e = all.find(';', p);
                        if (e == std::string::npos) e = all.size();
                        const std::string spec = all.substr(p, e - p);
                        p = e + 1;
                        const std::size_t c1 = spec.find(':');
                        const bool went = c1 != std::string::npos && fe.active_match()->debug_morph(spec.substr(0, c1), spec.substr(c1 + 1));
                        std::printf("overmindcore: OMC_DEBUG_MORPH2 %s at tick %d: %d\n", spec.c_str(), fe.active_match()->world().tick(), int(went));
                    }
                }
        }
    }

    void print_units() {
        if (fe.active_match() && std::getenv("OMC_DEBUG_CREATE"))
            for (const auto& bu : fe.active_match()->world().units())
                if (bu.alive && bu.constructing)
                    std::printf("overmindcore: constructing %s progress %.3f of %.1f s\n", bu.catalog_id.c_str(), bu.build_progress.to_double(), bu.build_time.to_double());
        if (fe.active_match() && std::getenv("OMC_UNIT_STATUS"))
            for (const auto& su : fe.active_match()->world().units())
                if (su.alive && su.player >= 0 && (su.hp < su.hp_max || (su.energy_max.raw() > 0 && su.energy < su.energy_max) || (su.shields_max.raw() > 0 && su.shields < su.shields_max)))
                    std::printf("overmindcore: short vital %s at (%.1f, %.1f) life %.1f / %.1f energy %.1f / %.1f shields %.1f / %.1f\n", su.catalog_id.c_str(), su.x.to_double(), su.y.to_double(),
                                su.hp.to_double(), su.hp_max.to_double(), su.energy.to_double(), su.energy_max.to_double(), su.shields.to_double(), su.shields_max.to_double());
    }

    void print_gathering() {
        int mining = 0, carrying = 0, other = 0;
        std::map<std::uint32_t, int> per_node;
        for (const auto& gu : fe.active_match()->world().units()) {
            if (!gu.alive || gu.orders.empty() || gu.orders.front().type != sim::OrderType::Gather) continue;
            if (gu.mine_cd.raw() > 0) ++per_node[gu.gather_target];
            if (gu.mine_cd.raw() > 0 && gu.gather_target < fe.active_match()->world().units().size()) {
                const auto& nn = fe.active_match()->world().units()[gu.gather_target];
                std::printf("overmindcore:   miner %s at (%.2f, %.2f) node (%.2f, %.2f) d %.2f\n", gu.catalog_id.c_str(), gu.x.to_double(), gu.y.to_double(),
                            nn.x.to_double(), nn.y.to_double(), std::hypot((nn.x - gu.x).to_double(), (nn.y - gu.y).to_double()));
            }
            if (gu.mine_cd.raw() <= 0 && gu.carrying > 0)
                std::printf("overmindcore:   carrier %s at (%.2f, %.2f)\n", gu.catalog_id.c_str(), gu.x.to_double(), gu.y.to_double());
            if (gu.mine_cd.raw() > 0) ++mining;
            else if (gu.carrying > 0) ++carrying;
            else ++other;
        }
        std::printf("overmindcore: gather legs mining %d carrying %d to-node %d\n", mining, carrying, other);
        for (const auto& kv : per_node) {
            const auto& nu = fe.active_match()->world().units();
            std::printf("overmindcore:   node %u %s miners_max %d mining %d\n", unsigned(kv.first),
                        kv.first < nu.size() ? nu[kv.first].catalog_id.c_str() : "?", kv.first < nu.size() ? int(nu[kv.first].miners_max) : -1, kv.second);
        }
    }

    void print_poses(const std::vector<render::SceneInstance>& scene, const char* pt) {
        for (const render::SceneInstance& si : scene) {
            if (!si.model || si.seq < 0 || std::size_t(si.seq) >= si.model->sequences.size()) continue;
            const formats::M3Sequence& sq = si.model->sequences[std::size_t(si.seq)];
            if (sq.name.find(pt) == std::string::npos) continue;
            float mn[3] = {0, 0, 0}, mx[3] = {0, 0, 0};
            render::posed_bounds(*si.model, si.seq, si.time_ms, mn, mx);
            const float* w = si.world.m.data();
            std::printf("overmindcore:   pose '%s' seq %d t %.0f of %u ms, scale x %.3f z %.3f, at (%.1f, %.1f, %.2f), posed [%.2f,%.2f,%.2f]..[%.2f,%.2f,%.2f], %zu bones, blend %d w %.2f, turret %d yaw %.3f, beam %d, fx %u, team %.2f %.2f %.2f a %.2f, emissive role a %.2f\n",
                        sq.name.c_str(), si.seq, double(si.time_ms), sq.length_ms(), double(std::sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2])),
                        double(std::sqrt(w[8] * w[8] + w[9] * w[9] + w[10] * w[10])), double(w[12]), double(w[13]),
                        double(w[14]), double(mn[0]), double(mn[1]), double(mn[2]), double(mx[0]), double(mx[1]), double(mx[2]), si.model->bones.size(), si.blend_seq,
                        double(si.blend_weight), si.turret_bone, double(si.turret_yaw), si.beam_bone, unsigned(si.fx.kind), double(si.team[0]), double(si.team[1]),
                        double(si.team[2]), double(si.team[3]), double(si.team_emissive[3]));
            const std::vector<render::Mat4> tw = render::pose_world(*si.model, std::uint32_t(si.seq), si.time_ms);
            for (const formats::M3Ribbon& rb : si.model->ribbons)
                if (rb.end_bone >= 0 && rb.bone < tw.size() && std::size_t(rb.end_bone) < tw.size()) {
                    const float* e = tw[std::size_t(rb.end_bone)].m.data();
                    const float* r0 = tw[rb.bone].m.data();
                    std::printf("overmindcore:     ribbon world (%.2f, %.2f, %.2f) -> (%.2f, %.2f, %.2f)\n",
                                double(w[0] * r0[12] + w[4] * r0[13] + w[8] * r0[14] + w[12]), double(w[1] * r0[12] + w[5] * r0[13] + w[9] * r0[14] + w[13]),
                                double(w[2] * r0[12] + w[6] * r0[13] + w[10] * r0[14] + w[14]), double(w[0] * e[12] + w[4] * e[13] + w[8] * e[14] + w[12]),
                                double(w[1] * e[12] + w[5] * e[13] + w[9] * e[14] + w[13]), double(w[2] * e[12] + w[6] * e[13] + w[10] * e[14] + w[14]));
                    std::printf("overmindcore:     ribbon bone %u (%.2f, %.2f, %.2f) -> %d (%.2f, %.2f, %.2f), yaw of the instance %.3f rad\n", rb.bone, double(tw[rb.bone].m[12]),
                                double(tw[rb.bone].m[13]), double(tw[rb.bone].m[14]), rb.end_bone, double(tw[std::size_t(rb.end_bone)].m[12]),
                                double(tw[std::size_t(rb.end_bone)].m[13]), double(tw[std::size_t(rb.end_bone)].m[14]), double(std::atan2(w[1], w[0])));
                }
        }
    }

    void print_clips(const std::vector<render::SceneInstance>& scene) {
        std::map<std::string, int> clips;
        for (const render::SceneInstance& si : scene) {
            if (!si.model || si.model->sequences.empty()) continue;
            const std::string nm = si.seq < 0 ? std::string("(none)")
                                   : std::size_t(si.seq) < si.model->sequences.size() ? si.model->sequences[std::size_t(si.seq)].name
                                                                                        : std::string("?");
            ++clips[nm];
        }
        for (const auto& kv : clips) std::printf("overmindcore:   clip %-24s x%d\n", kv.first.c_str(), kv.second);
        if (const char* pt = std::getenv("OMC_POSE_TRACE")) print_poses(scene, pt);
        std::fflush(stdout);
    }

    void write_picture(const std::pair<int, std::string>& pa, const render::InputState& in, std::vector<render::SceneInstance>& scene, render::Camera& cam,
                       std::vector<std::uint8_t>& overlay) {
        std::size_t drawable = 0;
        for (const render::SceneInstance& si : scene) drawable += si.model != nullptr;
        std::printf("overmindcore: frame %d: %zu instances, %zu with a model, map %s, sim tick %d\n", pa.first, scene.size(), drawable,
                    fe.active_map() ? "loaded" : "none", fe.active_match() ? fe.active_match()->world().tick() : -1);
        print_units();
        if (fe.active_match() && std::getenv("OMC_GATHER_TRACE")) print_gathering();
        print_clips(scene);
        if (drawable == 0) {
            const bool layered = render::menu_layers().on;
            if (!layered && overlay.size() != std::size_t(in.view_w) * in.view_h * 4) return;
            std::vector<std::uint8_t> black(std::size_t(in.view_w) * in.view_h * 4, 0);
            for (std::size_t q = 3; q < black.size(); q += 4) black[q] = 255;
            const std::vector<std::uint8_t> shell = layered ? render::compose_menu_layers(render::menu_layers()) : render::composite_overlay(black, overlay, in.view_w, in.view_h);
            const std::vector<std::uint8_t> spng = formats::write_png(shell.data(), in.view_w, in.view_h);
            if (FILE* f = std::fopen(pa.second.c_str(), "wb")) {
                std::fwrite(spng.data(), 1, spng.size(), f);
                std::fclose(f);
                std::printf("overmindcore: frame %d -> %s (%u x %u, overlay only)\n", pa.first, pa.second.c_str(), in.view_w, in.view_h);
                std::fflush(stdout);
            }
            return;
        }
        const data::EnvLight dump_env = fe.current_environment();
        const float dump_clip = app::melee_shadow_clip(cat);
        const bool any_solid = std::any_of(scene.begin(), scene.end(), [](const render::SceneInstance& si) {
            return si.model && si.model->vertex_count && !si.model->indices.empty();
        });
        render::RenderResult rr;
        if (any_solid) {
            rr = render::render_scene(scene, in.view_w, in.view_h, &cam, &store, "",  true,
                                      &dump_env, fe.ground_fog(), 0, std::getenv("OMC_DUMP_SCENE_FIT") ? nullptr : &dump_clip);
        } else {
            rr.width = in.view_w;
            rr.height = in.view_h;
            rr.rgba.assign(std::size_t(rr.width) * rr.height * 4, 0);
            for (std::size_t q = 3; q < rr.rgba.size(); q += 4) rr.rgba[q] = 255;
        }
        if (!no_hud && overlay.size() == rr.rgba.size()) rr.rgba = render::composite_overlay(rr.rgba, overlay, rr.width, rr.height);
        if (no_hud && std::getenv("OMC_UNIT_STATUS") && fe.active_match() && fe.active_match()->status_layer().size() == rr.rgba.size())
            rr.rgba = render::composite_overlay(rr.rgba, fe.active_match()->status_layer(), rr.width, rr.height);
        const std::vector<std::uint8_t> png = formats::write_png(rr.rgba.data(), rr.width, rr.height);
        if (FILE* f = std::fopen(pa.second.c_str(), "wb")) {
            std::fwrite(png.data(), 1, png.size(), f);
            std::fclose(f);
            std::printf("overmindcore: frame %d -> %s (%u x %u, %zu instances)\n", pa.first, pa.second.c_str(), rr.width, rr.height, scene.size());
            std::fflush(stdout);
        }
    }

    bool frame(const render::InputState& in, float dt_ms, std::vector<render::SceneInstance>& scene, render::Camera& cam, std::vector<std::uint8_t>& overlay) {
#if OMC_HAVE_API
        host.set_frame_view(in.view_w, in.view_h);
        if (want_listen) server.pump(host);
#endif
        static int frame_failures = 0;
        bool cont = true;
        perf.frame(fe, in.view_w, in.view_h);
        try {
            static int cam_frame = 0;
            const bool waits = frames_wait();
            render::InputState scripted = in;
            if (!waits) {
                ++cam_frame;
                aim_camera(cam_frame);
                if (cam_frame == 2 || cam_frame % 60 == 0) count_memory(cam_frame);
                change_units(cam_frame);
                scripted = scripted_input(in, cam_frame);
            }
            if (const char* us = std::getenv("OMC_UNIT_STATUS"); us && fe.active_match()) {
                using M = render::UnitOverlay::StatusBarOptions::Mode;
                const std::string s = us;
                fe.active_match()->set_status_bar_mode(s == "Always" ? M::Always : s == "Damaged" ? M::Damaged : s == "Selected" ? M::Selected : s == "Targeting" ? M::Targeting : M::Normal);
                fe.active_match()->set_keep_status_layer(true);
            }
            { OMC_PROF_SCOPE("fe.step"); cont = fe.step(scripted, dt_ms, scene, cam); }
            if (app::FrameMonitor* fm = app::frame_monitor()) {
                if (const app::MeleeGame* g = fe.active_match()) fm->selection(g->selection());
                else fm->no_selection();
            }
            { OMC_PROF_SCOPE("fe.overlay"); fe.build_overlay(in.view_w, in.view_h, overlay); }
            app::frame_report_window(fe);
            render::set_os_cursor_hidden(fe.cursor_drawn());
            frame_failures = 0;
            static int frame_index = 0;
            if (!waits) ++frame_index;
            morph_units();
            if (!waits && !png_at.empty()) {
                std::vector<std::uint8_t>& painted = last_painted.after(overlay);
                for (const auto& pa : png_at)
                    if (pa.first == frame_index) write_picture(pa, in, scene, cam, painted);
            }
        } catch (const std::exception& e) {
            std::fprintf(stderr, "overmindcore: frame error: %s\n", e.what());
            cont = ++frame_failures < 120;
        }
        static const bool plan_leaves = std::getenv("OMC_PLAN_LEAVES") != nullptr;
        return cont && !(plan_leaves && app::plan_over());
    }

    bool frames_wait() {
        static const bool old = std::getenv("OMC_SCRIPT_FRAMES_OLD") != nullptr;
        app::MeleeGame* g = fe.active_match();
        return !old && g && g->mission_hooks().hold.waits(g->pause_menu_open());
    }

    void prepare_run() {
        app::start_frame_monitor(plat::get_config("frame_monitor"), plat::config_path());
        app::start_frame_report(plat::config_path(), exit_after ? 1 : render::frames_in_flight());
        fe.set_reveal_map(no_fog);
        fe.set_ground_fog(!no_fog);
        fe.set_software_cursor(png_at.empty());
        if (png_at.empty() && !headless) fe.menu_sound().request(app::MenuSound::Output::Device);
        fe.set_portrait_full_rate(!png_at.empty());
        fe.set_backdrop_release([] { render::release_kept_scenes(); });
        if (const char* wc = std::getenv("OMC_WALL_CLOCK_AT")) {
            const std::time_t at = std::time_t(std::atoll(wc));
            fe.set_wall_clock([at] { return at; });
        }
        fe.set_layer_settle(!png_at.empty() || headless);
        const char* screen_mm = headless ? std::getenv("OMC_HEADLESS_SCREEN_MM") : nullptr;
        if (screen_mm) {
            omc::platform::set_screen_height_mm(float(std::atof(screen_mm)));
            omc::platform::TouchBatch finger;
            finger.view_w = float(canvas_w);
            finger.view_h = float(canvas_h);
            finger.px_per_dp = finger.view_h / (omc::platform::screen_height_mm() / omc::platform::kDpMm);
            omc::platform::publish_touch(finger);
        }
    }

    static std::vector<HeadlessMove> read_moves() {
        std::vector<HeadlessMove> moves;
        if (const char* mv = std::getenv("OMC_HEADLESS_MOVES")) {
            std::string all = mv;
            std::size_t at = 0;
            while (at < all.size()) {
                std::size_t end = all.find(';', at);
                if (end == std::string::npos) end = all.size();
                const std::string item = all.substr(at, end - at);
                at = end + 1;
                const std::size_t c1 = item.find(':'), c2 = c1 == std::string::npos ? c1 : item.find(':', c1 + 1);
                if (c2 == std::string::npos) continue;
                HeadlessMove m;
                m.frame = std::uint32_t(std::atoi(item.substr(0, c1).c_str()));
                const std::string a = item.substr(c1 + 1, c2 - c1 - 1), b = item.substr(c2 + 1);
                if (a == "key") m.key = b;
                else if (a == "follow") m.screen = b;
                else if (a == "screen") m.boot = b;
                else if (a == "dt") m.dt = float(std::atof(b.c_str()));
                else {
                    m.x = float(std::atof(a.c_str()));
                    m.y = float(std::atof(b.c_str()));
                }
                moves.push_back(m);
            }
        }
        return moves;
    }

    void headless_input(const std::vector<HeadlessMove>& moves, std::uint32_t f, render::InputState& hin, float& hdt) {
        for (const HeadlessMove& m : moves)
            if (m.frame == f) {
                if (m.dt > 0.0f) hdt = m.dt;
                else if (!m.boot.empty()) app::FrontEnd::request_boot_screen(m.boot);
                else if (!m.screen.empty()) {
                    const bool ok = fe.follow_route(m.screen);
                    std::fprintf(stderr, "HEADLESS follow %s at frame %u: %s\n", m.screen.c_str(), unsigned(f), ok ? "ok" : "refused");
                }
                else if (m.key == "Escape") hin.quit = true;
                else if (!m.key.empty()) hin.key_tokens.push_back(m.key);
                else {
                    hin.mouse_x = m.x;
                    hin.mouse_y = m.y;
                }
            }
    }

    static void print_menu_counts() {
        const app::UiRepaint& rp = app::ui_repaint();
        const render::MenuLayers& ml = render::menu_layers();
        std::fprintf(stderr, "MENU-LAYERS on=%d walks=%llu skips=%llu rasters=%llu raster_px=%llu back=%d over=%d front=%d holds=%llu shares=%llu\n", int(ml.on), (unsigned long long)ml.walks,
                     (unsigned long long)ml.skips, (unsigned long long)ml.rasters, (unsigned long long)ml.raster_px, int(ml.back != nullptr), int(ml.over != nullptr),
                     int(ml.over_front), (unsigned long long)ml.holds, (unsigned long long)ml.shares);
        std::fprintf(stderr, "UI-REPAINT full=%llu part=%llu verify_frames=%llu verify_px=%llu\n", (unsigned long long)rp.full_count,
                     (unsigned long long)rp.part_count, (unsigned long long)rp.verify_frames, (unsigned long long)rp.verify_px);
        const render::SceneAheadStats& as = render::scene_ahead_stats();
        std::fprintf(stderr, "SCENE-AHEAD submitted=%llu hits=%llu misses=%llu failed=%llu pending_bytes=%lld\n", (unsigned long long)as.submitted,
                     (unsigned long long)as.hits, (unsigned long long)as.misses, (unsigned long long)as.failed, (long long)as.pending_bytes);
    }

    int run_headless() {
        render::menu_layers().supported = std::getenv("OMC_MENU_GPU_LAYERS_HEADLESS") != nullptr && !render::menu_gpu_layers_old() && !render::scene_kept_old();
        render::menu_layers().window = render::menu_layers().supported && std::string(std::getenv("OMC_MENU_GPU_LAYERS_HEADLESS")) == "2";
        render::InputState hin{};
        hin.view_w = canvas_w;
        hin.view_h = canvas_h;
        hin.mouse_x = float(canvas_w) * 0.5f;
        hin.mouse_y = float(canvas_h) * 0.25f;
        std::vector<render::SceneInstance> hscene;
        render::Camera hcam;
        std::vector<std::uint8_t> hoverlay;
        static const bool kUnpaced = std::getenv("OMC_HEADLESS_UNPACED") != nullptr;
        const std::vector<HeadlessMove> moves = read_moves();
        for (std::uint32_t f = 0; f < exit_after; ++f) {
            hin.key_tokens.clear();
            hin.quit = false;
            float hdt = 1000.0f / 60.0f;
            const bool waits = frames_wait();
            if (!waits) headless_input(moves, f, hin, hdt);
            else std::this_thread::sleep_for(std::chrono::milliseconds(1));
            hscene.clear();
            bool go = false;
            { OMC_PROF_SCOPE("frame_cb"); go = frame(hin, hdt, hscene, hcam, hoverlay); }
            if (waits) --f;
            render::frame_prof_count("units", fe.active_match() ? double(fe.active_match()->world().units().size()) : 0.0);
            render::frame_prof_count("instances", double(hscene.size()));
            render::frame_prof_count("ahead.pending_mb", double(render::scene_ahead_stats().pending_bytes) / 1048576.0);
            render::frame_prof_count("route.top", double(int(fe.router().top())));
            render::frame_prof_tick();
            if (!go) break;
            if (want_listen && !kUnpaced) std::this_thread::sleep_for(std::chrono::milliseconds(4));
        }
        render::frame_prof_flush();
        if (std::getenv("OMC_UI_REPAINT_STATS") || app::ui_repaint_verify()) print_menu_counts();
        return 0;
    }

    bool window_frame(const render::InputState& in, float dt_ms, std::vector<render::SceneInstance>& scene, render::Camera& cam, std::vector<std::uint8_t>& overlay) {
        if (maps_wait) {
            if (menu_in_window && !menu_job && in.view_w && in.view_h)
                menu_job.emplace([&fe = fe, w = in.view_w, h = in.view_h](app::StartProgress& p) { fe.prepare_menu(w, h, p); }, app::kStartMenuSteps);
            const bool ready = start_job->ready() && (!menu_in_window || (menu_job && menu_job->ready()));
            if (ready) {
                start_job->finish();
                if (menu_job) menu_job->finish();
                fe.set_maps(with_casc(std::move(folder_entries)));
                maps_wait = false;
                start_mark("map list and menu");
            } else {
                std::this_thread::sleep_for(std::chrono::milliseconds(15));
            }
            start_part = std::max(start_part, app::start_fraction(start_job->progress(), menu_job ? &menu_job->progress() : nullptr));
            if (splash) splash->hold(splash_part + (1.0f - splash_part) * start_part, app::stage_text(app::kStageMenu));
            app::paint_start_progress(overlay, in.view_w, in.view_h, start_part);
            return !in.quit;
        }
        if (!first_frame) splash.reset();
        if (!first_frame && !first_shown) {
            first_shown = true;
            render::pipelines_proven();
        }
        const bool more = frame(in, dt_ms, scene, cam, overlay);
        if (first_frame) {
            start_mark("first menu frame built");
            start_mark(render::pipelines_line().c_str());
            render::save_pipelines();
        }
        first_frame = false;
        return more;
    }

    int run_window() {
        if (maps_in_window) start_job.emplace([this](app::StartProgress& progress) { find_maps(progress); });
        try {
            omc::platform::host_on_background([this] { fe.keep_background(); });
            render::WindowResult r = render::run_game_window(
                [this](const render::InputState& in, float dt_ms, std::vector<render::SceneInstance>& scene, render::Camera& cam, std::vector<std::uint8_t>& overlay) {
                    return window_frame(in, dt_ms, scene, cam, overlay);
                },
                &store, canvas_w, canvas_h, "", exit_after, [&] { return fe.current_environment(); },
                app::melee_shadow_clip(cat),
                [&]() -> const render::FogField* { return fe.ground_fog(); });
            omc::platform::host_on_background(nullptr);
            splash.reset();
            if (!r.created) {
                plat::alert(omc::identity::kName, "Could not open a display window (Vulkan/WSI unavailable).");
                return 1;
            }
        } catch (const std::exception& e) {
            splash.reset();
            plat::alert(omc::identity::kName, std::string("Renderer error:\n") + e.what());
            return 1;
        }
        return 0;
    }
};

}

int main(int argc, char** argv) {
    std::vector<std::string> utf8_args;
    std::vector<char*> utf8_ptrs;
    if (omc::platform::utf8_command_line(utf8_args) && int(utf8_args.size()) == argc) {
        for (std::string& a8 : utf8_args) utf8_ptrs.push_back(a8.data());
        utf8_ptrs.push_back(nullptr);
        argv = utf8_ptrs.data();
    }
    int code = 0;
    if (first_args(argc, argv, code)) return code;
    StartArgs args;
    args.read_script();
    std::vector<char*> all_args(argv, argv + argc);
    for (std::string& sa : args.script_args) all_args.push_back(sa.data());
    if (const int bad = args.read(int(all_args.size()), all_args.data())) return bad;
    app::InstallInfo info = resolve_install();
    if (!info.valid) return 0;

    Boot boot(info);
    if (!boot.load()) return 1;
    Client client(args, boot);
    if (!client.listen()) return 1;
    client.first_match();
    client.prepare_run();
    if (args.headless && args.exit_after > 0) return client.run_headless();
    return client.run_window();
}
