#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <random>
#include <string>
#include <system_error>
#include <thread>

#include "omc/app/setting_trouble.hpp"
#include "omc/app/platform.hpp"
#include "omc/core/client_identity.hpp"
#include "omc/platform/file.hpp"

namespace fs = std::filesystem;

namespace omc::app::platform {

namespace {

bool cache_old() {
    static const bool old = [] {
        const char* e = std::getenv("OMC_SETTINGS_CACHE_OLD");
        return e && *e && *e != '0';
    }();
    return old;
}

struct Store {
    std::mutex mutex;
    std::string path;
    std::map<std::string, std::string> kv;
    bool loaded = false;
    bool present = false;
    fs::file_time_type stamp{};
    std::uintmax_t bytes = 0;
    std::chrono::steady_clock::time_point checked{};
    bool started = false, started_empty = false;
    std::size_t reads = 0;
    std::size_t stats = 0;
};

Store& store() {
    static Store s;
    return s;
}

void parse(const fs::path& file, std::map<std::string, std::string>& kv) {
    kv.clear();
    std::ifstream in(file);
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string v = line.substr(eq + 1);
        while (!v.empty() && (v.back() == '\r' || v.back() == '\n')) v.pop_back();
        kv[line.substr(0, eq)] = v;
    }
}

void stamp_file(Store& st, const fs::path& file) {
    std::error_code ec;
    st.present = fs::exists(file, ec);
    st.stamp = st.present ? fs::last_write_time(file, ec) : fs::file_time_type{};
    st.bytes = st.present ? fs::file_size(file, ec) : 0;
    st.checked = std::chrono::steady_clock::now();
}

void read_again(Store& st) {
    if (cache_old()) {
        const std::string path = config_path();
        const fs::path file = omc::platform::u8path(path);
        ++st.reads;
        parse(file, st.kv);
        st.path = path;
        st.loaded = true;
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    if (st.loaded && now - st.checked < std::chrono::milliseconds(250)) return;
    const std::string path = config_path();
    const fs::path file = omc::platform::u8path(path);
    std::error_code ec;
    ++st.stats;
    const fs::file_time_type stamp = fs::last_write_time(file, ec);
    const bool present = !ec;
    const std::uintmax_t bytes = present ? fs::file_size(file, ec) : 0;
    st.checked = now;
    if (st.loaded && st.path == path && present == st.present && (!present || (stamp == st.stamp && bytes == st.bytes))) return;
    ++st.reads;
    parse(file, st.kv);
    st.path = path;
    st.loaded = true;
    st.present = present;
    st.stamp = stamp;
    st.bytes = bytes;
}

void refresh(Store& st) {
    read_again(st);
    if (!st.started) st.started_empty = st.kv.empty();
    st.started = true;
}

bool write_out(Store& st) {
    const fs::path file = omc::platform::u8path(st.path);
    if (cache_old()) {
        std::ofstream out(file, std::ios::trunc);
        if (!out) return false;
        out << "# " << identity::kName << " config\n";
        for (const auto& [k, v] : st.kv) out << k << "=" << v << "\n";
        return bool(out);
    }
    static std::atomic<std::uint32_t> serial{0};
    fs::path tmp = file;
    tmp += "." + std::to_string(std::random_device{}()) + "." + std::to_string(serial.fetch_add(1)) + ".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc);
        if (!out) return false;
        out << "# " << identity::kName << " config\n";
        for (const auto& [k, v] : st.kv) out << k << "=" << v << "\n";
        out.flush();
        if (!out) {
            out.close();
            std::error_code ec;
            fs::remove(tmp, ec);
            return false;
        }
    }
    std::error_code ec;
    for (int attempt = 0; attempt < 5; ++attempt) {
        fs::rename(tmp, file, ec);
        if (!ec) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    if (ec) {
        std::error_code ignored;
        fs::remove(tmp, ignored);
        std::ofstream out(file, std::ios::trunc);
        if (!out) return false;
        out << "# " << identity::kName << " config\n";
        for (const auto& [k, v] : st.kv) out << k << "=" << v << "\n";
        out.flush();
        if (!out) return false;
    }
    stamp_file(st, file);
    return true;
}

}

std::string get_config(const std::string& key) {
    Store& st = store();
    std::lock_guard<std::mutex> lock(st.mutex);
    refresh(st);
    auto it = st.kv.find(key);
    return it == st.kv.end() ? std::string() : it->second;
}

bool set_config(const std::string& key, const std::string& value) {
    Store& st = store();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.checked = std::chrono::steady_clock::time_point{};
    refresh(st);
    if (!cache_old()) {
        auto it = st.kv.find(key);
        if (value.empty()) {
            if (it == st.kv.end()) return true;
            st.kv.erase(it);
        } else {
            if (it != st.kv.end() && it->second == value) return true;
            st.kv[key] = value;
        }
    } else {
        st.kv[key] = value;
    }
    if (write_out(st)) return true;
    std::uintmax_t bytes = 0;
    for (const auto& [k, v] : st.kv) bytes += k.size() + v.size() + 2;
    app::note_setting_unwritten(omc::platform::u8string(omc::platform::u8path(st.path).parent_path()), bytes);
    st.loaded = false;
    return false;
}

bool save_folder(const std::string& key, const std::string& folder, const char* done, std::string& note) {
    const bool ok = set_config(key, folder);
    note = ok ? std::string(done) : app::setting_trouble("The folder could not be saved. The settings file cannot be written: " + config_path());
    return ok;
}

bool config_started_empty() {
    Store& st = store();
    std::lock_guard<std::mutex> lock(st.mutex);
    refresh(st);
    return st.started_empty;
}

std::size_t config_stat_count() {
    Store& st = store();
    std::lock_guard<std::mutex> lock(st.mutex);
    return st.stats;
}

std::size_t config_read_count() {
    Store& st = store();
    std::lock_guard<std::mutex> lock(st.mutex);
    return st.reads;
}

}
