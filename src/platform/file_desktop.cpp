#include "omc/platform/file.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <cstdlib>
#include <stdexcept>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#endif

namespace fs = std::filesystem;

namespace omc::platform {

#ifdef _WIN32
static bool utf8_paths_old() {
    static const bool old = [] {
        const char* e = std::getenv("OMC_UTF8_PATH_OLD");
        return e && *e && *e != '0';
    }();
    return old;
}
#endif

fs::path u8path(const std::string& utf8) {
#ifdef _WIN32
    if (utf8.empty() || utf8_paths_old()) return fs::path(utf8);
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), nullptr, 0);
    if (n <= 0) return fs::path(utf8);
    std::wstring w(std::size_t(n), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), w.data(), n);
    return fs::path(w);
#else
    return fs::path(utf8);
#endif
}

std::string u8string(const fs::path& p) {
#ifdef _WIN32
    if (utf8_paths_old()) return p.string();
    const std::wstring& w = p.native();
    if (w.empty()) return std::string();
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return p.string();
    std::string s(std::size_t(n), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
    return s;
#else
    return p.string();
#endif
}

bool utf8_command_line(std::vector<std::string>& out) {
#ifdef _WIN32
    if (utf8_paths_old()) return false;
    int argc = 0;
    LPWSTR* wargv = ::CommandLineToArgvW(::GetCommandLineW(), &argc);
    if (!wargv) return false;
    out.clear();
    for (int i = 0; i < argc; ++i) out.push_back(u8string(fs::path(std::wstring(wargv[i]))));
    ::LocalFree(wargv);
    return true;
#else
    (void)out;
    return false;
#endif
}

std::vector<uint8_t> read_file(const std::string& path) {
    std::ifstream f(u8path(path), std::ios::binary | std::ios::ate);
    if (!f) throw std::runtime_error("cannot open: " + path);
    std::streamsize n = f.tellg();
    f.seekg(0);
    std::vector<uint8_t> buf(static_cast<size_t>(n));
    if (n > 0 && !f.read(reinterpret_cast<char*>(buf.data()), n))
        throw std::runtime_error("read failed: " + path);
    return buf;
}

std::vector<uint8_t> read_file_at(const std::string& path, uint64_t offset,
                                  size_t count) {
    std::ifstream f(u8path(path), std::ios::binary);
    if (!f) throw std::runtime_error("cannot open: " + path);
    f.seekg(std::streamoff(offset));
    std::vector<uint8_t> buf(count);
    if (count > 0 &&
        !f.read(reinterpret_cast<char*>(buf.data()), std::streamsize(count)))
        throw std::runtime_error("short read: " + path);
    return buf;
}

uint64_t file_size(const std::string& path) {
    std::error_code ec;
    auto n = fs::file_size(u8path(path), ec);
    if (ec) throw std::runtime_error("stat failed: " + path);
    return n;
}

bool file_exists(const std::string& path) {
    std::error_code ec;
    return fs::exists(u8path(path), ec);
}

std::vector<std::string> list_dir(const std::string& dir,
                                  const std::string& suffix) {
    std::vector<std::string> out;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(u8path(dir), ec)) {
        if (ec) break;
        if (!e.is_regular_file()) continue;
        std::string name = u8string(e.path().filename());
        if (suffix.empty() ||
            (name.size() >= suffix.size() &&
             name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0))
            out.push_back(u8string(e.path()));
    }
    std::sort(out.begin(), out.end());
    return out;
}

}
