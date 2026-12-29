#include "omc/app/platform.hpp"
#include "omc/app/shell_emblem.hpp"
#include "omc/app/splash_painter.hpp"
#include "omc/core/client_identity.hpp"
#include "omc/platform/file.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <psapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <winsock2.h>
#include <ws2tcpip.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

namespace omc::app::platform {

namespace {

std::string narrow(const std::wstring& w) {
    if (w.empty()) return {};
    int n = ::WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}
std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(n, L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}

bool utf8_old() {
    const char* e = std::getenv("OMC_UTF8_PATH_OLD");
    return e && *e && *e != '0';
}

fs::path config_dir() {
    fs::path base;
    if (utf8_old()) {
        const char* appdata = std::getenv("APPDATA");
        if (appdata && *appdata) base = fs::path(appdata);
    } else {
        wchar_t buf[32768];
        const DWORD n = ::GetEnvironmentVariableW(L"APPDATA", buf, DWORD(sizeof(buf) / sizeof(buf[0])));
        if (n > 0 && n < sizeof(buf) / sizeof(buf[0])) base = fs::path(std::wstring(buf, n));
    }
    if (base.empty()) base = fs::temp_directory_path();
    const fs::path dir = base / identity::kConfigFolder;
    static std::once_flag migrated;
    std::call_once(migrated, [&] {
        std::error_code ec;
        const fs::path legacy = base / identity::kLegacyConfigFolder;
        if (!fs::exists(dir, ec) && fs::is_directory(legacy, ec)) fs::copy(legacy, dir, fs::copy_options::recursive, ec);
    });
    return dir;
}

}

std::string config_path() {
    const fs::path dir = config_dir();
    static std::mutex made_mutex;
    static std::string made;
    std::lock_guard<std::mutex> lock(made_mutex);
    const std::string key = omc::platform::u8string(dir);
    std::error_code ec;
    if (utf8_old() || made != key || !fs::is_directory(dir, ec)) {
        fs::create_directories(dir, ec);
        made = key;
    }
    return omc::platform::u8string(dir / "config.txt");
}

std::string pick_folder(const std::string& title) {
    ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    std::wstring wtitle = widen(title);
    wchar_t display[MAX_PATH] = {0};
    BROWSEINFOW bi = {};
    bi.hwndOwner = nullptr;
    bi.pszDisplayName = display;
    bi.lpszTitle = wtitle.c_str();
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    std::string result;
    if (LPITEMIDLIST pidl = ::SHBrowseForFolderW(&bi)) {
        wchar_t path[MAX_PATH] = {0};
        if (::SHGetPathFromIDListW(pidl, path)) result = narrow(path);
        ::CoTaskMemFree(pidl);
    }
    ::CoUninitialize();
    return result;
}

void alert(const std::string& title, const std::string& message) {
    ::MessageBoxW(nullptr, widen(message).c_str(), widen(title).c_str(), MB_OK | MB_ICONWARNING);
}

void process_memory_mb(double& working_set, double& private_bytes) {
    working_set = private_bytes = 0.0;
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    pmc.cb = sizeof(pmc);
    if (::K32GetProcessMemoryInfo(::GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc))) {
        working_set = double(pmc.WorkingSetSize) / (1024.0 * 1024.0);
        private_bytes = double(pmc.PrivateUsage) / (1024.0 * 1024.0);
    }
}

std::vector<MapEntry> list_maps(const std::string& root, int max_depth) {
    std::vector<MapEntry> out;
    std::error_code ec;
    if (root.empty() || !fs::exists(omc::platform::u8path(root), ec)) return out;
    fs::recursive_directory_iterator it(omc::platform::u8path(root), fs::directory_options::skip_permission_denied, ec), end;
    for (; it != end; it.increment(ec)) {
        if (ec) { ec.clear(); continue; }
        if (it.depth() > max_depth) { it.disable_recursion_pending(); continue; }
        const fs::path& p = it->path();
        std::string ext = omc::platform::u8string(p.extension());
        std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
        if (ext == ".sc2map") {
            out.push_back({omc::platform::u8string(p), omc::platform::u8string(p.stem())});
            it.disable_recursion_pending();
        }
    }
    std::sort(out.begin(), out.end(),
              [](const MapEntry& a, const MapEntry& b) { return a.name < b.name; });
    return out;
}

namespace {

class SplashWindow {
public:
    SplashWindow() : wake_(::CreateEventW(nullptr, FALSE, FALSE, nullptr)), thread_([this] { run(); }) {}
    ~SplashWindow() {
        {
            std::lock_guard<std::mutex> lk(mu_);
            stop_ = true;
        }
        ::SetEvent(wake_);
        thread_.join();
        ::CloseHandle(wake_);
    }
    SplashWindow(const SplashWindow&) = delete;
    SplashWindow& operator=(const SplashWindow&) = delete;

    void set(float frac, const std::string& stage) {
        std::lock_guard<std::mutex> lk(mu_);
        frac_ = frac;
        stage_ = stage;
    }

private:
    static LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_CREATE) {
            ::SetWindowLongPtr(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCT*>(lp)->lpCreateParams));
            return 0;
        }
        auto* self = reinterpret_cast<SplashWindow*>(::GetWindowLongPtr(h, GWLP_USERDATA));
        if (msg == WM_PAINT && self) {
            PAINTSTRUCT ps;
            HDC dc = ::BeginPaint(h, &ps);
            self->blit(dc, 0, 0, self->w_, self->h_);
            ::EndPaint(h, &ps);
            return 0;
        }
        if (msg == WM_ERASEBKGND) return 1;
        if (msg == WM_CLOSE) return 0;
        return ::DefWindowProcW(h, msg, wp, lp);
    }

    BITMAPINFO info() const {
        BITMAPINFO bi = {};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = w_;
        bi.bmiHeader.biHeight = -h_;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        return bi;
    }

    void blit(HDC dc, int x, int y, int w, int h) const {
        if (frame_.empty()) return;
        BITMAPINFO bi = info();
        bi.bmiHeader.biHeight = -h;
        ::StretchDIBits(dc, x, y, w, h, x, 0, w, h, &frame_[std::size_t(y) * std::size_t(w_) * 4], &bi, DIB_RGB_COLORS, SRCCOPY);
    }

    void put(const SplashLayer& l) {
        for (int y = 0; y < l.h; ++y) {
            const std::uint8_t* s = &l.rgba[std::size_t(y) * std::size_t(l.w) * 4];
            std::uint8_t* d = &frame_[(std::size_t(l.y + y) * std::size_t(w_) + std::size_t(l.x)) * 4];
            for (int x = 0; x < l.w; ++x, s += 4, d += 4) {
                d[0] = s[2];
                d[1] = s[1];
                d[2] = s[0];
                d[3] = 255;
            }
        }
    }

    void shot(float frac) {
        if (shot_done_ || frac < 0.5f) return;
        shot_done_ = true;
        const char* path = std::getenv("OMC_SPLASH_SHOT");
        if (!path || !*path) return;
        const BITMAPINFO bi = info();
        BITMAPFILEHEADER fh = {};
        fh.bfType = 0x4D42;
        fh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
        fh.bfSize = DWORD(fh.bfOffBits + frame_.size());
        std::ofstream f(omc::platform::u8path(path), std::ios::binary);
        f.write(reinterpret_cast<const char*>(&fh), sizeof fh);
        f.write(reinterpret_cast<const char*>(&bi.bmiHeader), sizeof(BITMAPINFOHEADER));
        f.write(reinterpret_cast<const char*>(frame_.data()), std::streamsize(frame_.size()));
    }

    void run() {
        ::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        try {
            show();
        } catch (const std::exception&) {
        }
        if (hwnd_) ::DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }

    void show() {
        const auto start = std::chrono::steady_clock::now();
        const int sw = ::GetSystemMetrics(SM_CXSCREEN), sh = ::GetSystemMetrics(SM_CYSCREEN);
        const int w = std::min({sw * 2 / 3, sh * 4 / 5 * 16 / 9, 1920});
        const IconAtlas::Icon& mark = shell_emblem(false);
        SplashPainter art(w, w * 9 / 16, {}, identity::kWordmark, SplashImage{mark.rgba.data(), int(mark.w), int(mark.h)});
        w_ = art.width();
        h_ = art.height();
        frame_.resize(std::size_t(w_) * std::size_t(h_) * 4);
        put(art.base());
        for (const SplashLayer& l : art.overlays()) put(l);

        WNDCLASSW wc = {};
        wc.lpfnWndProc = &SplashWindow::proc;
        wc.hInstance = ::GetModuleHandle(nullptr);
        wc.lpszClassName = identity::kLoadingWindowClass;
        wc.hCursor = ::LoadCursor(nullptr, IDC_ARROW);
        ::RegisterClassW(&wc);
        hwnd_ = ::CreateWindowExW(WS_EX_TOPMOST, wc.lpszClassName, widen(identity::kName).c_str(), WS_POPUP, (sw - w_) / 2, (sh - h_) / 2, w_, h_,
                                  nullptr, nullptr, wc.hInstance, this);
        if (!hwnd_) return;
        ::ShowWindow(hwnd_, SW_SHOW);
        ::UpdateWindow(hwnd_);
        for (;;) {
            float frac;
            std::string stage;
            {
                std::lock_guard<std::mutex> lk(mu_);
                if (stop_) return;
                frac = frac_;
                stage = stage_;
            }
            art.update(std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(), frac, stage);
            HDC dc = ::GetDC(hwnd_);
            for (const SplashLayer& l : art.overlays()) {
                if (!l.changed) continue;
                put(l);
                if (dc) blit(dc, l.x, l.y, l.w, l.h);
            }
            if (dc) ::ReleaseDC(hwnd_, dc);
            shot(frac);
            const auto next = std::chrono::steady_clock::now() + std::chrono::milliseconds(SplashPainter::kFrameMs);
            for (;;) {
                MSG msg;
                while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                    ::TranslateMessage(&msg);
                    ::DispatchMessageW(&msg);
                }
                const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(next - std::chrono::steady_clock::now()).count();
                if (left <= 0 || ::MsgWaitForMultipleObjects(1, &wake_, FALSE, DWORD(left), QS_ALLINPUT) == WAIT_OBJECT_0) break;
            }
        }
    }

    HANDLE wake_;
    std::mutex mu_;
    bool stop_ = false;
    float frac_ = 0.0f;
    std::string stage_ = "Starting";
    HWND hwnd_ = nullptr;
    int w_ = 0, h_ = 0;
    bool shot_done_ = false;
    std::vector<std::uint8_t> frame_;
    std::thread thread_;
};

}

struct LoadingScreen::Impl {
    // Splash art is the project's own picture, linked into the executable as bitmap resource 101
    // (assets/splash.bmp). The progress bar and status line are drawn on top in the art's free left area.
    static constexpr int kSplashBitmap = 101;
    static constexpr int kArtW = 960, kArtH = 540;
    static constexpr int kBarX0 = 72, kBarX1 = 520, kBarY = 400, kBarH = 6, kTextY = 418;

    std::unique_ptr<SplashWindow> window;
    HWND hwnd = nullptr;
    HBITMAP art = nullptr;
    bool old_look = false;
    bool shot_done = false;
    std::wstring title;
    std::wstring status;
    float frac = 0.0f;

    static LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_CREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCT*>(lp);
            ::SetWindowLongPtr(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return 0;
        }
        auto* self = reinterpret_cast<Impl*>(::GetWindowLongPtr(h, GWLP_USERDATA));
        if (msg == WM_PAINT && self) {
            PAINTSTRUCT ps;
            HDC dc = ::BeginPaint(h, &ps);
            self->paint(dc);
            ::EndPaint(h, &ps);
            return 0;
        }
        if (msg == WM_ERASEBKGND) return 1;
        return ::DefWindowProcW(h, msg, wp, lp);
    }

    static void fill(HDC dc, int x0, int y0, int x1, int y1, COLORREF c) {
        if (x1 <= x0 || y1 <= y0) return;
        HBRUSH b = ::CreateSolidBrush(c);
        RECT r = {x0, y0, x1, y1};
        ::FillRect(dc, &r, b);
        ::DeleteObject(b);
    }

    static COLORREF mix(COLORREF a, COLORREF b, float t) {
        auto ch = [&](int x, int y) { return int(x + (y - x) * t + 0.5f); };
        return RGB(ch(GetRValue(a), GetRValue(b)), ch(GetGValue(a), GetGValue(b)), ch(GetBValue(a), GetBValue(b)));
    }

    void paint_art(HDC mem, const RECT& rc) {
        const int w = rc.right, hgt = rc.bottom;
        HDC src = ::CreateCompatibleDC(mem);
        HGDIOBJ prev = ::SelectObject(src, art);
        ::SetStretchBltMode(mem, HALFTONE);
        ::StretchBlt(mem, 0, 0, w, hgt, src, 0, 0, kArtW, kArtH, SRCCOPY);
        ::SelectObject(src, prev);
        ::DeleteDC(src);

        const float sx = float(w) / kArtW, sy = float(hgt) / kArtH;
        const int x0 = int(kBarX0 * sx), x1 = int(kBarX1 * sx);
        const int y0 = int(kBarY * sy), y1 = y0 + std::max(2, int(kBarH * sy));
        const int fx = x0 + int((x1 - x0) * std::max(0.0f, std::min(1.0f, frac)));
        const COLORREF track = RGB(14, 28, 52), glow = RGB(42, 138, 255), core = RGB(90, 208, 255);
        fill(mem, x0, y0, x1, y1, track);
        if (fx > x0) {
            // soft glow: widening rings that fade towards the track colour
            for (int r = 4; r >= 1; --r) fill(mem, x0 - r, y0 - r, fx + r, y1 + r, mix(track, glow, 0.18f * float(5 - r)));
            fill(mem, x0, y0, fx, y1, core);
            fill(mem, std::max(x0, fx - 3), y0, fx, y1, RGB(225, 248, 255));
        }

        ::SetBkMode(mem, TRANSPARENT);
        HFONT fstat = ::CreateFontW(-std::max(11, int(15 * sy)), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                    DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                    DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
        HGDIOBJ of = ::SelectObject(mem, fstat);
        ::SetTextColor(mem, RGB(170, 205, 235));
        RECT sr = {x0, int(kTextY * sy), w, int(kTextY * sy) + int(30 * sy)};
        ::DrawTextW(mem, status.c_str(), -1, &sr, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
        ::SelectObject(mem, of);
        ::DeleteObject(fstat);
    }

    // Debug aid: OMC_SPLASH_SHOT=<file.bmp> writes the first painted frame with progress >= 0.5.
    void maybe_shot(HDC mem, HBITMAP bmp, int w, int hgt) {
        if (shot_done || frac < 0.5f) return;
        const char* path = std::getenv("OMC_SPLASH_SHOT");
        if (!path || !*path) return;
        shot_done = true;
        BITMAPINFO bi = {};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = hgt;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 24;
        bi.bmiHeader.biCompression = BI_RGB;
        const std::size_t stride = std::size_t((w * 3 + 3) & ~3);
        std::vector<char> px(stride * std::size_t(hgt));
        if (!::GetDIBits(mem, bmp, 0, UINT(hgt), px.data(), &bi, DIB_RGB_COLORS)) return;
        BITMAPFILEHEADER fh = {};
        fh.bfType = 0x4D42;
        fh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
        fh.bfSize = DWORD(fh.bfOffBits + px.size());
        std::ofstream f(omc::platform::u8path(path), std::ios::binary);
        f.write(reinterpret_cast<const char*>(&fh), sizeof fh);
        f.write(reinterpret_cast<const char*>(&bi.bmiHeader), sizeof(BITMAPINFOHEADER));
        f.write(px.data(), std::streamsize(px.size()));
    }

    void paint(HDC dc) {
        RECT rc;
        ::GetClientRect(hwnd, &rc);
        int w = rc.right, hgt = rc.bottom;
        HDC mem = ::CreateCompatibleDC(dc);
        HBITMAP bmp = ::CreateCompatibleBitmap(dc, w, hgt);
        HGDIOBJ old = ::SelectObject(mem, bmp);
        if (art && !old_look) {
            paint_art(mem, rc);
            ::BitBlt(dc, 0, 0, w, hgt, mem, 0, 0, SRCCOPY);
            ::SelectObject(mem, old);
            maybe_shot(mem, bmp, w, hgt);
            ::DeleteObject(bmp);
            ::DeleteDC(mem);
            return;
        }

        HBRUSH bg = ::CreateSolidBrush(RGB(10, 14, 22));
        ::FillRect(mem, &rc, bg);
        ::DeleteObject(bg);

        ::SetBkMode(mem, TRANSPARENT);
        HFONT ftitle = ::CreateFontW(34, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                     OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                     DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
        HGDIOBJ of = ::SelectObject(mem, ftitle);
        ::SetTextColor(mem, RGB(120, 200, 255));
        RECT tr = {0, hgt / 2 - 90, w, hgt / 2 - 50};
        ::DrawTextW(mem, title.c_str(), -1, &tr, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
        ::SelectObject(mem, of);
        ::DeleteObject(ftitle);

        int bx0 = w / 2 - 220, bx1 = w / 2 + 220, by0 = hgt / 2, by1 = hgt / 2 + 24;
        HBRUSH frame = ::CreateSolidBrush(RGB(40, 56, 84));
        RECT fr = {bx0 - 2, by0 - 2, bx1 + 2, by1 + 2};
        ::FillRect(mem, &fr, frame);
        ::DeleteObject(frame);
        HBRUSH track = ::CreateSolidBrush(RGB(18, 24, 36));
        RECT trk = {bx0, by0, bx1, by1};
        ::FillRect(mem, &trk, track);
        ::DeleteObject(track);
        int fillw = int((bx1 - bx0) * std::max(0.0f, std::min(1.0f, frac)));
        HBRUSH fillb = ::CreateSolidBrush(RGB(80, 150, 220));
        RECT fl = {bx0, by0, bx0 + fillw, by1};
        ::FillRect(mem, &fl, fillb);
        ::DeleteObject(fillb);

        HFONT fstat = ::CreateFontW(18, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                    OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                    DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
        of = ::SelectObject(mem, fstat);
        ::SetTextColor(mem, RGB(150, 165, 185));
        RECT sr = {0, by1 + 14, w, by1 + 44};
        ::DrawTextW(mem, status.c_str(), -1, &sr, DT_CENTER | DT_SINGLELINE);
        ::SelectObject(mem, of);
        ::DeleteObject(fstat);

        ::BitBlt(dc, 0, 0, w, hgt, mem, 0, 0, SRCCOPY);
        ::SelectObject(mem, old);
        ::DeleteObject(bmp);
        ::DeleteDC(mem);
    }
};

LoadingScreen::LoadingScreen(const std::string& title) : impl_(std::make_unique<Impl>()) {
    impl_->title = widen(title);
    impl_->status = L"Starting...";
    const char* old_env = std::getenv("OMC_SPLASH_OLD");
    if (!old_env || !*old_env || *old_env == '0') {
        impl_->window = std::make_unique<SplashWindow>();
        return;
    }
    impl_->old_look = *old_env == '2';
    if (!impl_->old_look)
        impl_->art = static_cast<HBITMAP>(::LoadImageW(::GetModuleHandle(nullptr), MAKEINTRESOURCEW(Impl::kSplashBitmap),
                                                       IMAGE_BITMAP, 0, 0, LR_CREATEDIBSECTION));

    WNDCLASSW wc = {};
    wc.lpfnWndProc = &Impl::proc;
    wc.hInstance = ::GetModuleHandle(nullptr);
    wc.lpszClassName = identity::kLoadingWindowClass;
    wc.hCursor = ::LoadCursor(nullptr, IDC_ARROW);
    ::RegisterClassW(&wc);

    int sw = ::GetSystemMetrics(SM_CXSCREEN), sh = ::GetSystemMetrics(SM_CYSCREEN);
    int w = 640, h = 360;
    if (impl_->art) {
        // the art's own size, shrunk on small screens with its aspect kept
        w = std::min(Impl::kArtW, sw * 3 / 4);
        h = w * Impl::kArtH / Impl::kArtW;
    }
    impl_->hwnd = ::CreateWindowExW(WS_EX_TOPMOST, wc.lpszClassName, impl_->title.c_str(),
                                    WS_POPUP | (impl_->art ? 0 : WS_BORDER), (sw - w) / 2, (sh - h) / 2, w, h,
                                    nullptr, nullptr, wc.hInstance, impl_.get());
    if (impl_->hwnd) {
        ::ShowWindow(impl_->hwnd, SW_SHOW);
        ::UpdateWindow(impl_->hwnd);
    }
}

LoadingScreen::~LoadingScreen() { close(); }

bool LoadingScreen::holds() const {
    const char* old = std::getenv("OMC_SPLASH_GAP_OLD");
    return impl_ && impl_->window && !(old && *old && *old != '0');
}

void LoadingScreen::hold(float frac, const std::string& label) {
    if (impl_ && impl_->window) impl_->window->set(frac, label);
}

void LoadingScreen::progress(float frac, const std::string& label) {
    hold(frac, label);
    if (!impl_ || !impl_->hwnd) return;
    impl_->frac = frac;
    impl_->status = widen(label);
    ::InvalidateRect(impl_->hwnd, nullptr, FALSE);
    MSG msg;
    while (::PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) {
        ::TranslateMessage(&msg);
        ::DispatchMessage(&msg);
    }
    ::UpdateWindow(impl_->hwnd);
}

void LoadingScreen::close() {
    if (impl_) impl_->window.reset();
    if (impl_ && impl_->hwnd) {
        ::DestroyWindow(impl_->hwnd);
        impl_->hwnd = nullptr;
    }
    if (impl_ && impl_->art) {
        ::DeleteObject(impl_->art);
        impl_->art = nullptr;
    }
}

double double_click_ms() {
    const UINT ms = ::GetDoubleClickTime();
    return ms > 0 ? double(ms) : 500.0;
}

std::string clipboard_text() {
    std::string out;
    if (!::IsClipboardFormatAvailable(CF_UNICODETEXT) || !::OpenClipboard(nullptr)) return out;
    if (HANDLE h = ::GetClipboardData(CF_UNICODETEXT)) {
        if (const wchar_t* w = static_cast<const wchar_t*>(::GlobalLock(h))) {
            out = narrow(std::wstring(w));
            ::GlobalUnlock(h);
        }
    }
    ::CloseClipboard();
    return out;
}

bool open_folder(const std::string& path) {
    std::error_code ec;
    if (path.empty() || !fs::is_directory(path, ec)) return false;
    const HINSTANCE r = ::ShellExecuteW(nullptr, L"open", widen(path).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<INT_PTR>(r) > 32;
}

bool attach_parent_console() {
    const HANDLE existing = ::GetStdHandle(STD_OUTPUT_HANDLE);
    if (existing && existing != INVALID_HANDLE_VALUE) return true;
    if (!::AttachConsole(ATTACH_PARENT_PROCESS)) return false;
    const bool out = std::freopen("CONOUT$", "w", stdout) != nullptr;
    std::freopen("CONOUT$", "w", stderr);
    return out;
}

namespace {

bool winsock_ready() {
    static const bool ok = [] {
        WSADATA wsa{};
        return ::WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
    }();
    return ok;
}

class WinConnection final : public Connection {
public:
    explicit WinConnection(SOCKET s) : s_(s) {}
    ~WinConnection() override { close(); }

    int recv(void* buf, int len) override {
        if (s_ == INVALID_SOCKET) return -1;
        return ::recv(s_, static_cast<char*>(buf), len, 0);
    }
    bool send_all(const void* buf, int len) override {
        if (s_ == INVALID_SOCKET) return false;
        const char* p = static_cast<const char*>(buf);
        while (len > 0) {
            const int n = ::send(s_, p, len, 0);
            if (n <= 0) return false;
            p += n;
            len -= n;
        }
        return true;
    }
    void close() override {
        if (s_ != INVALID_SOCKET) {
            ::shutdown(s_, SD_BOTH);
            ::closesocket(s_);
            s_ = INVALID_SOCKET;
        }
    }

private:
    SOCKET s_ = INVALID_SOCKET;
};

class WinListener final : public Listener {
public:
    explicit WinListener(SOCKET s) : s_(s) {}
    ~WinListener() override { close(); }

    std::unique_ptr<Connection> accept() override {
        if (s_ == INVALID_SOCKET) return nullptr;
        const SOCKET c = ::accept(s_, nullptr, nullptr);
        if (c == INVALID_SOCKET) return nullptr;
        BOOL one = TRUE;
        ::setsockopt(c, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof one);
        return std::make_unique<WinConnection>(c);
    }
    void close() override {
        if (s_ != INVALID_SOCKET) {
            ::closesocket(s_);
            s_ = INVALID_SOCKET;
        }
    }

private:
    SOCKET s_ = INVALID_SOCKET;
};

}

std::unique_ptr<Listener> listen_tcp(int port, std::string& error) {
    if (!winsock_ready()) {
        error = "WSAStartup failed: no Winsock 2.2 on this system";
        return nullptr;
    }
    const SOCKET s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) {
        error = "socket() failed with WSA error " + std::to_string(::WSAGetLastError());
        return nullptr;
    }
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = ::htons(static_cast<unsigned short>(port));
    addr.sin_addr.s_addr = ::htonl(INADDR_LOOPBACK);
    if (::bind(s, reinterpret_cast<const sockaddr*>(&addr), sizeof addr) == SOCKET_ERROR) {
        const int e = ::WSAGetLastError();
        ::closesocket(s);
        error = "bind to 127.0.0.1:" + std::to_string(port) + " failed with WSA error " +
                std::to_string(e) +
                (e == WSAEADDRINUSE ? " (that port is already in use - another client is listening"
                                      " on it; pass --api-port N)"
                                    : "");
        return nullptr;
    }
    if (::listen(s, 1) == SOCKET_ERROR) {
        const int e = ::WSAGetLastError();
        ::closesocket(s);
        error = "listen() failed with WSA error " + std::to_string(e);
        return nullptr;
    }
    return std::make_unique<WinListener>(s);
}

}
