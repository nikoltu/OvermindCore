#include "omc/app/platform.hpp"
#include "omc/app/shell_emblem.hpp"
#include "omc/app/splash_painter.hpp"
#include "omc/core/client_identity.hpp"
#include "omc/platform/app_host.hpp"

#include <android/log.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <thread>

namespace fs = std::filesystem;

namespace omc::app::platform {

namespace {

fs::path config_dir() {
    const std::string base = omc::platform::host_internal_dir();
    return fs::path(base.empty() ? std::string(".") : base) / identity::kConfigFolder;
}

}

std::string config_path() {
    static bool made = false;
    const char* old = std::getenv("OMC_SETTINGS_CACHE_OLD");
    std::error_code ec;
    if (!made || !fs::is_directory(config_dir(), ec) || (old && *old && *old != '0')) {
        fs::create_directories(config_dir(), ec);
        made = true;
    }
    return (config_dir() / "config.txt").string();
}

std::string pick_folder(const std::string& title) {
    const std::string dir = omc::platform::host_external_dir();
    const std::string msg = "Copy the game data folder to:\n" + dir;
    const char* old = std::getenv("OMC_ANDROID_QUIT_OLD");
    if (old && *old && *old != '0') {
        omc::platform::host_dialog(title, msg, "OK", "");
        return dir;
    }
    if (omc::platform::host_quit_requested()) return std::string();
    const int answer = omc::platform::host_dialog(title, msg, "Retry", "Quit");
    if (answer != 1 || omc::platform::host_quit_requested()) return std::string();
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

namespace {

class PosixSocket {
public:
    explicit PosixSocket(int s) : s_(s) {}
    ~PosixSocket() { ::close(s_); }
    PosixSocket(const PosixSocket&) = delete;
    PosixSocket& operator=(const PosixSocket&) = delete;

    int fd() const { return s_; }
    bool open() const { return open_.load(); }
    void shut() {
        if (open_.exchange(false)) ::shutdown(s_, SHUT_RDWR);
    }

private:
    const int s_;
    std::atomic<bool> open_{true};
};

class PosixConnection final : public Connection {
public:
    explicit PosixConnection(int s) : s_(s) {}

    int recv(void* buf, int len) override {
        if (!s_.open() || len < 0) return -1;
        ssize_t n;
        do {
            n = ::recv(s_.fd(), buf, std::size_t(len), 0);
        } while (n < 0 && errno == EINTR);
        return int(n);
    }
    bool send_all(const void* buf, int len) override {
        if (!s_.open()) return false;
        const char* p = static_cast<const char*>(buf);
        while (len > 0) {
            const ssize_t n = ::send(s_.fd(), p, std::size_t(len), MSG_NOSIGNAL);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) return false;
            p += n;
            len -= int(n);
        }
        return true;
    }
    void close() override { s_.shut(); }

private:
    PosixSocket s_;
};

class PosixListener final : public Listener {
public:
    explicit PosixListener(int s) : s_(s) {}

    std::unique_ptr<Connection> accept() override {
        while (s_.open()) {
            const int c = ::accept4(s_.fd(), nullptr, nullptr, SOCK_CLOEXEC);
            if (c < 0 && (errno == EINTR || errno == ECONNABORTED)) continue;
            if (c < 0) return nullptr;
            const int on = 1;
            ::setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
            return std::make_unique<PosixConnection>(c);
        }
        return nullptr;
    }
    void close() override { s_.shut(); }

private:
    PosixSocket s_;
};

}

std::unique_ptr<Listener> listen_tcp(int port, std::string& error) {
    if (port < 0 || port > 65535) {
        error = "port " + std::to_string(port) + " is out of range";
        return nullptr;
    }
    const int s = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (s < 0) {
        error = std::string("socket() failed: ") + std::strerror(errno);
        return nullptr;
    }
    const int on = 1;
    ::setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(uint16_t(port));
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::bind(s, reinterpret_cast<const sockaddr*>(&addr), sizeof addr) != 0 || ::listen(s, 1) != 0) {
        error = "listening on 127.0.0.1:" + std::to_string(port) + " failed: " + std::strerror(errno);
        ::close(s);
        return nullptr;
    }
    return std::make_unique<PosixListener>(s);
}

struct LoadingScreen::Impl {
    std::string title;
    float frac = 0.0f;
    std::string stage;
    bool stop = false;
    int w = 0, h = 0;
    SplashInsets safe;
    std::mutex mu;
    std::condition_variable wake;
    std::thread painter;

    void run() {
        ::setpriority(PRIO_PROCESS, id_t(::gettid()), 10);
        try {
            paint();
        } catch (const std::exception& e) {
            __android_log_print(ANDROID_LOG_WARN, identity::kSlug, "loading screen stopped: %s", e.what());
        }
        omc::platform::host_detach_worker();
    }

    void paint() {
        const auto start = std::chrono::steady_clock::now();
        const IconAtlas::Icon& mark = shell_emblem(false);
        SplashPainter art(w, h, safe, identity::kWordmark, SplashImage{mark.rgba.data(), int(mark.w), int(mark.h)});
        auto send = [&](int id, const SplashLayer& l) {
            if (l.changed) omc::platform::host_loading_layer(id, l.x, l.y, l.w, l.h, art.width(), art.height(), l.rgba.data());
        };
        send(0, art.base());
        for (;;) {
            float now_frac = 0.0f;
            std::string now_stage;
            {
                std::lock_guard<std::mutex> lk(mu);
                if (stop) return;
                now_frac = frac;
                now_stage = stage;
            }
            if (!omc::platform::host_paused()) {
                art.update(std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(), now_frac, now_stage);
                for (int i = 0; i < int(art.overlays().size()); ++i) send(i + 1, art.overlays()[std::size_t(i)]);
            }
            std::unique_lock<std::mutex> lk(mu);
            if (wake.wait_for(lk, std::chrono::milliseconds(SplashPainter::kFrameMs), [this] { return stop; })) return;
        }
    }
};

LoadingScreen::LoadingScreen(const std::string& title) : impl_(std::make_unique<Impl>()) {
    impl_->title = title;
    const char* old = std::getenv("OMC_SPLASH_OLD");
    if (old && *old && *old != '0') return;
    omc::platform::host_window_size(impl_->w, impl_->h);
    if (impl_->w <= 0 || impl_->h <= 0) {
        impl_->w = 1920;
        impl_->h = 1080;
    }
    const omc::platform::HostInsets in = omc::platform::host_safe_insets();
    impl_->safe = SplashInsets{in.left, in.top, in.right, in.bottom};
    impl_->painter = std::thread([self = impl_.get()] { self->run(); });
}

LoadingScreen::~LoadingScreen() { close(); }

bool LoadingScreen::holds() const {
    const char* old = std::getenv("OMC_SPLASH_GAP_OLD");
    return impl_ && impl_->painter.joinable() && !(old && *old && *old != '0');
}

void LoadingScreen::hold(float frac, const std::string& label) {
    if (!impl_) return;
    std::lock_guard<std::mutex> lk(impl_->mu);
    impl_->frac = frac;
    impl_->stage = label;
}

void LoadingScreen::progress(float frac, const std::string& label) {
    if (!impl_) return;
    hold(frac, label);
    __android_log_print(ANDROID_LOG_INFO, identity::kSlug, "%s %3d%% %s", impl_->title.c_str(), int(frac * 100.0f), label.c_str());
    omc::platform::host_loading(std::clamp(int(frac * 100.0f), 0, 100));
    static const bool old = std::getenv("OMC_LOADING_PUMP_OLD") != nullptr;
    if (!old) omc::platform::host_pump(0);
}

void LoadingScreen::close() {
    if (!impl_) return;
    if (impl_->painter.joinable()) {
        {
            std::lock_guard<std::mutex> lk(impl_->mu);
            impl_->stop = true;
        }
        impl_->wake.notify_all();
        impl_->painter.join();
    }
    omc::platform::host_loading(-1);
    impl_.reset();
}

}
