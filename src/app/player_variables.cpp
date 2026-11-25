#include "omc/app/player_variables.hpp"

#include <cstdlib>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <vector>
#include <map>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace omc::app {
namespace {

std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

std::string documents_dir() {
    std::string docs;
#ifdef _WIN32
    char raw[MAX_PATH] = {0}, buf[MAX_PATH] = {0};
    DWORD n = sizeof raw, type = 0;
    if (RegGetValueA(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\User Shell Folders", "Personal",
                     RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, &type, raw, &n) == ERROR_SUCCESS &&
        ExpandEnvironmentStringsA(raw, buf, MAX_PATH) > 0)
        docs = buf;
    if (docs.empty())
        if (const char* h = std::getenv("USERPROFILE")) docs = std::string(h) + "\\Documents";
#else
    if (const char* h = std::getenv("HOME")) docs = std::string(h) + "/Documents";
#endif
    return docs;
}

std::string user_game_folder() {
    const std::string docs = documents_dir();
    if (docs.empty()) return std::string();
    std::error_code ec;
    std::vector<std::string> found;
    for (std::filesystem::directory_iterator it(docs, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (it->is_directory(e2) && std::filesystem::is_regular_file(it->path() / "Variables.txt", e2)) found.push_back(it->path().generic_string());
    }
    if (found.empty()) return std::string();
    std::sort(found.begin(), found.end());
    return found.front();
}

std::string variables_path() {
    if (const char* p = std::getenv("OMC_SC2_VARIABLES"); p && *p) return p;
    const std::string folder = user_game_folder();
    return folder.empty() ? std::string() : folder + "/Variables.txt";
}

const std::map<std::string, std::string>& table() {
    static const std::map<std::string, std::string> m = [] {
        std::map<std::string, std::string> out;
        const std::string p = variables_path();
        if (p.empty()) return out;
        std::ifstream f(p);
        std::string line;
        while (std::getline(f, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
            const std::size_t eq = line.find('=');
            if (eq == std::string::npos || eq == 0) continue;
            out[lower(line.substr(0, eq))] = line.substr(eq + 1);
        }
        return out;
    }();
    return m;
}

}  // namespace

std::string PlayerVariables::game_folder() {
    if (const char* p = std::getenv("OMC_SC2_FOLDER"); p && *p) return p;
    return user_game_folder();
}

bool PlayerVariables::switched_off() {
    static const bool off = std::getenv("OMC_OPTIONS_VARIABLES_OLD") != nullptr;
    return off;
}

std::string PlayerVariables::get(const std::string& key) {
    if (switched_off()) return std::string();
    const std::map<std::string, std::string>& m = table();
    auto it = m.find(lower(key));
    return it == m.end() ? std::string() : it->second;
}

bool PlayerVariables::get_bool(const std::string& key, bool dflt) {
    const std::string v = get(key);
    if (v.empty()) return dflt;
    return v == "1" || lower(v) == "true";
}

bool PlayerVariables::iequals(const std::string& a, const std::string& b) { return lower(a) == lower(b); }

std::string PlayerVariables::lower_case(const std::string& s) { return lower(s); }

int PlayerVariables::get_int(const std::string& key, int dflt) {
    const std::string v = get(key);
    if (v.empty()) return dflt;
    char* end = nullptr;
    const long n = std::strtol(v.c_str(), &end, 10);
    return end == v.c_str() ? dflt : int(n);
}

}  // namespace omc::app
