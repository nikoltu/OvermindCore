#include "omc/platform/file.hpp"
#include "omc/platform/host_clock.hpp"

#include <cstdlib>
#include <filesystem>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>

namespace fs = std::filesystem;

namespace omc::platform {

static bool utf8_paths_old() {
    static const bool old = [] {
        const char* e = std::getenv("OMC_UTF8_PATH_OLD");
        return e && *e && *e != '0';
    }();
    return old;
}

fs::path u8path(const std::string& utf8) {
    if (utf8.empty() || utf8_paths_old()) return fs::path(utf8);
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), nullptr, 0);
    if (n <= 0) return fs::path(utf8);
    std::wstring w(std::size_t(n), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), w.data(), n);
    return fs::path(w);
}

std::string u8string(const fs::path& p) {
    if (utf8_paths_old()) return p.string();
    const std::wstring& w = p.native();
    if (w.empty()) return std::string();
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return p.string();
    std::string s(std::size_t(n), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

bool utf8_command_line(std::vector<std::string>& out) {
    if (utf8_paths_old()) return false;
    int argc = 0;
    LPWSTR* wargv = ::CommandLineToArgvW(::GetCommandLineW(), &argc);
    if (!wargv) return false;
    out.clear();
    for (int i = 0; i < argc; ++i) out.push_back(u8string(fs::path(std::wstring(wargv[i]))));
    ::LocalFree(wargv);
    return true;
}

std::int64_t host_ticks() {
    LARGE_INTEGER now;
    ::QueryPerformanceCounter(&now);
    return now.QuadPart;
}

std::int64_t host_tick_rate() {
    LARGE_INTEGER freq;
    ::QueryPerformanceFrequency(&freq);
    return freq.QuadPart;
}

void host_sleep_ms(int ms) { ::Sleep(DWORD(ms)); }

void host_sleep_precise(double ms) {
    if (!(ms > 0.0)) return;
    struct Timer {
        HANDLE h = ::CreateWaitableTimerExW(nullptr, nullptr, 0x00000002, TIMER_ALL_ACCESS);
        Timer() {
            if (!h) h = ::CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
        }
        ~Timer() {
            if (h) ::CloseHandle(h);
        }
    };
    static thread_local const Timer timer;
    LARGE_INTEGER due;
    due.QuadPart = -LONGLONG(ms * 10000.0);
    if (due.QuadPart < 0 && timer.h && ::SetWaitableTimer(timer.h, &due, 0, nullptr, nullptr, FALSE)) ::WaitForSingleObject(timer.h, INFINITE);
}

}
