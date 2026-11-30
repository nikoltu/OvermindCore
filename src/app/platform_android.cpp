#include "omc/app/platform.hpp"
#include "omc/core/client_identity.hpp"
#include "omc/platform/app_host.hpp"

#include <android/log.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>

namespace fs = std::filesystem;

namespace omc::app::platform {

namespace {

fs::path config_dir() {
    const std::string base = omc::platform::host_internal_dir();
    return fs::path(base.empty() ? std::string(".") : base) / identity::kConfigFolder;
}

std::map<std::string, std::string> read_config() {
    std::map<std::string, std::string> kv;
    std::ifstream in(config_path());
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq);
        std::string v = line.substr(eq + 1);
        while (!v.empty() && (v.back() == '\r' || v.back() == '\n')) v.pop_back();
        kv[k] = v;
    }
    return kv;
}

}

std::string config_path() {
    std::error_code ec;
    fs::create_directories(config_dir(), ec);
    return (config_dir() / "config.txt").string();
}

std::string get_config(const std::string& key) {
    auto kv = read_config();
    auto it = kv.find(key);
    return it == kv.end() ? std::string() : it->second;
}

bool set_config(const std::string& key, const std::string& value) {
    auto kv = read_config();
    kv[key] = value;
    std::ofstream out(config_path(), std::ios::trunc);
    if (!out) return false;
    out << "# " << identity::kName << " config\n";
    for (const auto& [k, v] : kv) out << k << "=" << v << "\n";
    return bool(out);
}

std::string pick_folder(const std::string& title) {
    const std::string dir = omc::platform::host_external_dir();
    const std::string msg = "Copy the game data folder to:\n" + dir;
    omc::platform::host_dialog(title, msg, "OK", "");
    return dir;
}

void alert(const std::string& title, const std::string& message) {
    __android_log_print(ANDROID_LOG_WARN, identity::kSlug, "%s: %s", title.c_str(), message.c_str());
    omc::platform::host_dialog(title, message, "OK", "");
}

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

bool attach_parent_console() { return false; }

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
    error = "not available on this platform";
    return nullptr;
}

struct LoadingScreen::Impl {
    std::string title;
    float frac = 0.0f;
};

LoadingScreen::LoadingScreen(const std::string& title) : impl_(std::make_unique<Impl>()) { impl_->title = title; }

LoadingScreen::~LoadingScreen() { close(); }

void LoadingScreen::progress(float frac, const std::string& label) {
    if (!impl_) return;
    impl_->frac = frac;
    __android_log_print(ANDROID_LOG_INFO, identity::kSlug, "%s %3d%% %s", impl_->title.c_str(), int(frac * 100.0f), label.c_str());
}

void LoadingScreen::close() {}

}
