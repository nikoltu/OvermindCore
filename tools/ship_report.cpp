#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "omc/app/boot.hpp"
#include "omc/app/front_end.hpp"
#include "omc/app/mission_overlay.hpp"
#include "omc/app/ship_report.hpp"
#include "omc/casc/storage.hpp"

using namespace omc;
namespace fs = std::filesystem;

int main(int argc, char** argv) {
    std::string install, list, stops, wires, out = "ship_report.json", keep = "ship_report_saves";
    app::ShipReportOptions opt;
    for (int k = 1; k < argc; ++k) {
        const std::string a = argv[k];
        const bool more = k + 1 < argc;
        if (a == "--install" && more) install = argv[++k];
        else if (a == "--won" && more) list = argv[++k];
        else if (a == "--out" && more) out = argv[++k];
        else if (a == "--wires" && more) wires = argv[++k];
        else if (a == "--saves" && more) keep = argv[++k];
        else if (a == "--ending" && more) opt.ending = argv[++k];
        else if (a == "--difficulty" && more) opt.difficulty = std::atoi(argv[++k]);
        else if (a == "--last-only") opt.last_only = true;
        else if (a == "--stops" && more) stops = argv[++k];
        else if (a == "--from" && more) opt.from = argv[++k];
        else install.clear(), k = argc;
    }
    if (install.empty() || (!opt.from.empty() && stops.empty())) {
        std::printf("ship_report --install FOLDER [--won a,b,c] [--out FILE] [--saves NEW_FOLDER] [--ending FUNCTION] [--difficulty 1-4] [--last-only] [--wires LIST] [--stops a,b] [--from FOLDER]\n"
                    "  every run keeps the state after each mission in SAVES/stops; --from takes that folder and looks only at --stops, many such runs go side by side\n"
                    "LIST has one line for each wire: after mission; room; who or what; expected\n"
                    "  after     empty = before the first mission, * = any\n"
                    "  who       a unit type, #NUMBER of a placed unit, or button:TEXT; * stands for any letters\n"
                    "  expected  click, something, nothing, no click, absent, talk:NAME, room:NAME, window:NAME, camera:NAME, shows:TEXT, event:NAME; + joins, | chooses\n");
        return 2;
    }
    std::error_code ec;
    const fs::path saves = fs::absolute(keep, ec);
    if (fs::exists(saves, ec) && !fs::is_empty(saves, ec)) {
        std::printf("the folder %s is not empty; name a new one\n", saves.string().c_str());
        return 2;
    }
    if (!wires.empty()) {
        std::ifstream file(wires, std::ios::binary);
        if (!file) {
            std::printf("the list %s cannot be read\n", wires.c_str());
            return 2;
        }
        std::stringstream text;
        text << file.rdbuf();
        std::vector<std::string> bad;
        opt.wires = app::read_ship_wires(text.str(), bad);
        for (const std::string& b : bad) std::printf("%s\n", b.c_str());
        if (!bad.empty()) return 2;
    }
    fs::create_directories(saves, ec);
#ifdef _WIN32
    _putenv_s("OMC_BANK_DIR", saves.string().c_str());
#else
    setenv("OMC_BANK_DIR", saves.string().c_str(), 1);
#endif
    std::stringstream names(list);
    for (std::string one; std::getline(names, one, ',');)
        if (!one.empty()) opt.won.push_back(one);
    std::stringstream looked(stops);
    for (std::string one; std::getline(looked, one, ',');)
        if (!one.empty()) opt.stops.push_back(one);
    if (opt.from.empty()) opt.keep = (saves / "stops").string();
    opt.say = [](const std::string& line) {
        std::printf("%s\n", line.c_str());
        std::fflush(stdout);
    };
    try {
        const app::InstallInfo info = app::probe_install(install);
        if (!info.valid) {
            std::printf("%s\n", info.message.c_str());
            return 1;
        }
        casc::Storage store;
        data::Catalog cat;
        app::MeleeModels models;
        for (const app::StartupStep& step : app::plan_startup({"AbilData.xml", "RequirementData.xml", "RequirementNodeData.xml", "LightData.xml", "TerrainData.xml", "TerrainTexData.xml"}))
            app::run_startup_step(step, info.data_dir, store, cat, models);
        app::FrontEnd fe(cat, models, store);
        fe.set_saves_dir((saves / "saves").string());
        fe.set_menu_data_dir(info.data_dir);
        app::ShipReport report(fe, opt);
        std::ofstream(out, std::ios::binary) << report.run();
        std::printf("written %s\n", out.c_str());
        return report.good() ? 0 : 1;
    } catch (const std::exception& e) {
        std::printf("%s\n", e.what());
        return 1;
    }
}
