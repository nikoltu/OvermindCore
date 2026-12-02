#include "omc/app/player_variables.hpp"

#include "omc/platform/file.hpp"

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

bool utf8_old() {
    const char* e = std::getenv("OMC_UTF8_PATH_OLD");
    return e && *e && *e != '0';
}

bool folder_name_old() {
    const char* e = std::getenv("OMC_USER_FOLDER_NAME_OLD");
    return e && *e && *e != '0';
}

std::string& install_name() {
    static std::string name;
    return name;
}

#ifdef _WIN32
std::string wide_to_utf8(const std::wstring& w) {
    if (w.empty()) return std::string();
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(std::size_t(n), ' ');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::string documents_dir_wide() {
    wchar_t raw[32768] = {0}, buf[32768] = {0};
    DWORD n = sizeof raw, type = 0;
    std::string docs;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\User Shell Folders", L"Personal",
                     RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, &type, raw, &n) == ERROR_SUCCESS &&
        ExpandEnvironmentStringsW(raw, buf, 32768) > 0)
        docs = wide_to_utf8(buf);
    if (docs.empty()) {
        wchar_t prof[32768] = {0};
        const DWORD got = GetEnvironmentVariableW(L"USERPROFILE", prof, 32768);
        if (got > 0 && got < 32768) docs = wide_to_utf8(prof) + "\\Documents";
    }
    return docs;
}
#endif

std::string documents_dir() {
#ifdef _WIN32
    if (!utf8_old()) {
        wchar_t over[32768] = {0};
        const DWORD got = GetEnvironmentVariableW(L"OMC_DOCUMENTS_DIR", over, 32768);
        if (got > 0 && got < 32768) return wide_to_utf8(std::wstring(over, got));
    }
#endif
    if (const char* o = std::getenv("OMC_DOCUMENTS_DIR"); o && *o) return o;
    std::string docs;
#ifdef _WIN32
    if (!utf8_old()) return documents_dir_wide();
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

std::string generic_utf8(const std::filesystem::path& p) {
    std::string s = omc::platform::u8string(p);
    for (char& c : s)
        if (c == 92) c = '/';
    return s;
}

std::string user_game_folder() {
    const std::string docs = documents_dir();
    if (docs.empty()) return std::string();
    const bool wide = !utf8_old();
    const std::filesystem::path docs_path = wide ? omc::platform::u8path(docs) : std::filesystem::path(docs);
    std::error_code ec;
    std::vector<std::string> found;
    std::vector<std::string> names;
    for (std::filesystem::directory_iterator it(docs_path, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (it->is_directory(e2) && std::filesystem::is_regular_file(it->path() / "Variables.txt", e2)) {
            found.push_back(wide ? generic_utf8(it->path()) : it->path().generic_string());
            names.push_back(wide ? omc::platform::u8string(it->path().filename()) : it->path().filename().string());
        }
    }
    if (found.empty()) return std::string();
    if (!folder_name_old()) {
        const std::string want = lower(install_name());
        if (!want.empty()) {
            for (std::size_t i = 0; i < found.size(); ++i)
                if (lower(names[i]) == want) return found[i];
        }
        if (found.size() != 1) return std::string();
        return found.front();
    }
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
        std::ifstream f(omc::platform::u8path(p));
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

void PlayerVariables::set_install_name(const std::string& name) { install_name() = name; }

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
