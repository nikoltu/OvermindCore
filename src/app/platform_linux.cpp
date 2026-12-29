#include "omc/app/platform.hpp"
#include "omc/core/client_identity.hpp"
#include "omc/platform/app_host.hpp"
#include "omc/platform/file.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace omc::app::platform {

namespace {

fs::path config_dir() {
    const char* own = std::getenv("XDG_CONFIG_HOME");
    if (own && *own == '/') return fs::path(own) / identity::kConfigFolder;
    const char* home = std::getenv("HOME");
    return (home && *home ? fs::path(home) / ".config" : fs::temp_directory_path()) / identity::kConfigFolder;
}

}

std::string config_path() {
    const fs::path dir = config_dir();
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) fs::create_directories(dir, ec);
    return omc::platform::u8string(dir / "config.txt");
}

std::string pick_folder(const std::string& title) {
    std::fprintf(stderr, "%s: there is no folder dialog here; set the folder in %s\n", title.c_str(), config_path().c_str());
    return {};
}

void alert(const std::string& title, const std::string& message) { std::fprintf(stderr, "%s: %s\n", title.c_str(), message.c_str()); }

void process_memory_mb(double& working_set, double& private_bytes) {
    working_set = private_bytes = 0.0;
    std::ifstream in("/proc/self/status");
    std::string line;
    while (std::getline(in, line)) {
        double kb = 0;
        if (line.rfind("VmRSS:", 0) == 0 && std::sscanf(line.c_str() + 6, "%lf", &kb) == 1) working_set = kb / 1024.0;
        if (line.rfind("RssAnon:", 0) == 0 && std::sscanf(line.c_str() + 8, "%lf", &kb) == 1) private_bytes = kb / 1024.0;
    }
}

bool attach_parent_console() { return true; }

double double_click_ms() { return 500.0; }

std::string clipboard_text() { return omc::platform::host_clipboard(); }

bool open_folder(const std::string&) { return false; }

std::vector<MapEntry> list_maps(const std::string& root, int max_depth) {
    std::vector<MapEntry> out;
    std::error_code ec;
    if (root.empty() || !fs::exists(root, ec)) return out;
    fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
    for (; it != end; it.increment(ec)) {
        if (ec) { ec.clear(); continue; }
        if (it.depth() > max_depth) { it.disable_recursion_pending(); continue; }
        const fs::path& p = it->path();
        std::string ext = p.extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        if (ext == ".sc2map") {
            out.push_back({p.string(), p.stem().string()});
            it.disable_recursion_pending();
        }
    }
    std::sort(out.begin(), out.end(), [](const MapEntry& a, const MapEntry& b) { return a.name < b.name; });
    return out;
}

std::unique_ptr<Listener> listen_tcp(int, std::string& error) {
    error = "the client API is not served on this system yet";
    return nullptr;
}

struct LoadingScreen::Impl {};

LoadingScreen::LoadingScreen(const std::string&) {}
LoadingScreen::~LoadingScreen() = default;
bool LoadingScreen::holds() const { return false; }
void LoadingScreen::hold(float, const std::string&) {}
void LoadingScreen::progress(float, const std::string&) {}
void LoadingScreen::close() {}

}
