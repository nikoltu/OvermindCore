#include "omc/video/film_feed.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <utility>

namespace omc::video {

namespace {

constexpr std::size_t kReady = 2, kSpare = 3;
constexpr int kWaitMs = 10;
constexpr double kSameTime = 1.0e-6;
constexpr double kBack = 0.1;

std::uint64_t next_serial() {
    static std::atomic<std::uint64_t> last{std::uint64_t(1) << 32};
    return ++last;
}

}

std::uint32_t film_picture(const FilmFrame& frame, int divisor, std::vector<std::uint8_t>& out, std::uint32_t& height) {
    if (divisor <= 1 || frame.width < 2 || frame.height < 2) {
        frame.to_rgba(out);
        height = frame.height;
        return frame.width;
    }
    const std::uint32_t w = frame.width / 2, h = frame.height / 2;
    out.resize(std::size_t(w) * h * 4);
    const auto byte = [](int v) { return std::uint8_t(std::clamp(v, 0, 255)); };
    for (std::uint32_t y = 0; y < h; ++y) {
        const std::uint8_t* const top = frame.planes[0].pixels.data() + std::size_t(y) * 2 * frame.planes[0].width;
        const std::uint8_t* const low = top + frame.planes[0].width;
        const std::size_t row = std::size_t((y * 2 + frame.chroma_skip_y) >> frame.chroma_shift_y) * frame.planes[1].width;
        std::uint8_t* to = out.data() + std::size_t(y) * w * 4;
        for (std::uint32_t x = 0; x < w; ++x, to += 4) {
            const std::uint32_t cx = (x * 2 + frame.chroma_skip_x) >> frame.chroma_shift_x;
            const int mean = (int(top[x * 2]) + top[x * 2 + 1] + low[x * 2] + low[x * 2 + 1] + 2) / 4;
            const int l = 298 * (mean - 16) + 128, b = int(frame.planes[1].pixels[row + cx]) - 128, r = int(frame.planes[2].pixels[row + cx]) - 128;
            to[0] = byte((l + 409 * r) >> 8);
            to[1] = byte((l - 100 * b - 208 * r) >> 8);
            to[2] = byte((l + 516 * b) >> 8);
            to[3] = 255;
        }
    }
    height = h;
    return w;
}

bool film_nearly_black(const FilmFrame& frame) {
    constexpr std::uint64_t kDarkLuma = 24;
    const std::vector<std::uint8_t>& luma = frame.planes[0].pixels;
    std::uint64_t sum = 0, seen = 0;
    for (std::size_t i = 0; i < luma.size(); i += 7, ++seen) sum += luma[i];
    return sum < seen * kDarkLuma;
}

bool film_still_found(double seconds, bool nearly_black) { return !nearly_black || seconds >= 2.0; }

FilmFeed::~FilmFeed() {
    {
        const std::lock_guard<std::mutex> hold(lock_);
        stop_ = true;
    }
    work_.notify_all();
    if (worker_.joinable()) worker_.join();
}

bool FilmFeed::wanted() const {
    if (path_.empty() || failed_) return false;
    return need_ == Need::Pictures || need_ == Need::Sound || (need_ == Need::Length && !known_);
}

void FilmFeed::keep(Pixels rgba) {
    if (rgba && need_ == Need::Pictures && spare_.size() < kSpare) spare_.push_back(std::move(rgba));
}

void FilmFeed::empty_ready() {
    if (!ready_.empty()) held_ = false;
    for (Ready& r : ready_) keep(std::move(r.rgba));
    ready_.clear();
}

void FilmFeed::ask(const std::string& path, Need need, bool loop, double seconds) {
    const bool fresh = path != path_;
    if (!fresh && need == need_ && loop == loop_) return;
    bool start = false;
    {
        const std::lock_guard<std::mutex> hold(lock_);
        need_ = need;
        loop_ = loop;
        if (fresh) {
            path_ = path;
            level_ = film_level();
            error_.clear();
            known_ = failed_ = started_ = held_ = false;
            length_ = 0.0;
            marks_.clear();
            seconds_ = seconds;
            playing_.reset();
            ++asked_;
        }
        if (fresh || need != Need::Pictures) empty_ready();
        if (need != Need::Pictures) spare_.clear();
        start = wanted() && !running_;
        if (start) running_ = true;
    }
    if (start) {
        if (worker_.joinable()) worker_.join();
        worker_ = std::thread([this] { run(); });
    }
    work_.notify_all();
}

bool FilmFeed::at(double seconds) {
    bool taken = false, turned = false, changed = false;
    {
        const std::lock_guard<std::mutex> hold(lock_);
        changed = level_.still != film_level().still;
        level_ = film_level();
        if (changed) held_ = false;
        const bool back = seconds + kBack < seconds_;
        const bool lost = shown_.page && !shown_.page->open();
        if (lost) {
            shown_.page.reset();
            held_ = false;
        }
        turned = back || lost || (changed && !level_.still);
        if (turned) {
            ++turn_;
            empty_ready();
        }
        seconds_ = back ? seconds : std::max(seconds, seconds_);
        while (!ready_.empty() && ready_.front().seconds <= seconds_ + kSameTime) {
            Ready next = std::move(ready_.front());
            ready_.pop_front();
            if (own_) lent_.push_back(std::move(own_));
            own_ = next.rgba;
            shown_ = {next.seconds, next.w, next.h, 0, std::move(next.rgba), std::move(next.page)};
            taken = true;
        }
        for (auto it = lent_.begin(); it != lent_.end();) {
            if (it->use_count() > 1) {
                ++it;
                continue;
            }
            keep(std::move(*it));
            it = lent_.erase(it);
        }
        if (taken) {
            shown_.serial = next_serial();
            started_ = true;
            ++counts_.shown;
        }
    }
    if (taken || turned || changed) work_.notify_all();
    return taken;
}

void FilmFeed::show(const FilmPicture& picture) {
    drop();
    shown_ = picture;
}

void FilmFeed::drop() {
    const std::lock_guard<std::mutex> hold(lock_);
    shown_ = FilmPicture{};
    own_.reset();
    lent_.clear();
}

void FilmFeed::close() {
    ask({}, Need::Nothing, false, 0.0);
    drop();
}

std::shared_ptr<FilmPlayer> FilmFeed::player() const {
    const std::lock_guard<std::mutex> hold(lock_);
    return playing_;
}

bool FilmFeed::known() const {
    const std::lock_guard<std::mutex> hold(lock_);
    return known_;
}

bool FilmFeed::failed() const {
    const std::lock_guard<std::mutex> hold(lock_);
    return failed_;
}

bool FilmFeed::idle() const {
    const std::lock_guard<std::mutex> hold(lock_);
    return !running_;
}

double FilmFeed::length() const {
    const std::lock_guard<std::mutex> hold(lock_);
    return length_;
}

std::vector<FilmMark> FilmFeed::marks() const {
    const std::lock_guard<std::mutex> hold(lock_);
    return marks_;
}

std::string FilmFeed::error() const {
    const std::lock_guard<std::mutex> hold(lock_);
    return error_;
}

FilmFeed::Counts FilmFeed::counts() const {
    const std::lock_guard<std::mutex> hold(lock_);
    Counts c = counts_;
    c.held = shown_.rgba ? shown_.rgba->capacity() : 0;
    if (shown_.page) c.held += shown_.page->bytes();
    for (const Ready& r : ready_) c.held += (r.rgba ? r.rgba->capacity() : 0) + (r.page ? r.page->bytes() : 0);
    for (const auto* many : {&lent_, &spare_})
        for (const Pixels& p : *many) c.held += p->capacity();
    return c;
}

std::shared_ptr<FilmPlayer> FilmFeed::open(const std::string& path, bool play, bool loop, double from, std::string& why) const {
    auto player = std::make_shared<FilmPlayer>();
    try {
        std::vector<std::uint8_t> file = load_ ? load_(path) : std::vector<std::uint8_t>{};
        FilmLimits limits;
        limits.play = play;
        limits.jump = true;
        limits.from = from;
        player->set_loop(loop);
        if (file.empty()) why = "the file was not found";
        else if (!player->open(std::move(file), limits)) why = player->error();
    } catch (const std::exception& e) {
        why = e.what();
    }
    return player;
}

std::shared_ptr<core::UploadPage> FilmFeed::written(const FilmFrame& frame) const {
    static const bool kOld = std::getenv("OMC_FILM_UPLOAD_PAGES_OLD") != nullptr;
    if (kOld || screen_.w == 0 || frame.width != screen_.w || frame.height != screen_.h) return nullptr;
    std::shared_ptr<core::UploadPage> page = core::UploadPages::shared().take(std::size_t(frame.width) * frame.height * 4);
    if (page && !page->use([&frame](std::uint8_t* at) { frame.write_rgba(at); })) page.reset();
    return page;
}

void FilmFeed::run() {
    std::shared_ptr<FilmPlayer> player;
    std::uint64_t mine = 0, turn = 0, seen = 0;
    std::int64_t next = 0, last = -1, frames = 0;
    double step = 0.0;
    bool looped = false;
    std::string path;
    const auto tell = [&](const std::string& why) {
        if (!tag_.empty() && told_.insert(path).second) std::fprintf(stderr, "[%s] %s: %s\n", tag_.c_str(), path.c_str(), why.c_str());
    };
    std::unique_lock<std::mutex> hold(lock_);
    for (;;) {
        if (stop_ || !wanted()) {
            playing_.reset();
            empty_ready();
            if (player) {
                hold.unlock();
                player.reset();
                hold.lock();
                counts_.open = false;
                continue;
            }
            running_ = false;
            return;
        }
        if (!player || asked_ != mine) {
            mine = asked_;
            turn = turn_;
            looped = loop_;
            next = 0;
            last = -1;
            seen = 0;
            path = path_;
            const bool play = need_ != Need::Length;
            const double from = seconds_;
            std::string why;
            hold.unlock();
            player.reset();
            std::shared_ptr<FilmPlayer> made = open(path, play, looped, from, why);
            if (!why.empty()) tell(why);
            hold.lock();
            counts_.open = false;
            ++counts_.loads;
            if (asked_ == mine) {
                known_ = true;
                failed_ = !why.empty();
                error_ = why;
                length_ = failed_ ? 0.0 : made->info().seconds();
                if (!failed_) {
                    marks_ = made->info().marks;
                    trace_film_marks(path, marks_, made->info().notes);
                }
                if (!failed_ && play) {
                    frames = made->info().frames;
                    step = double(made->info().rate_den) / double(made->info().rate_num);
                    player = playing_ = std::move(made);
                    counts_.open = true;
                }
            }
            if (made) {
                hold.unlock();
                made.reset();
                hold.lock();
            }
            continue;
        }
        if (held_ && need_ == Need::Pictures) {
            work_.wait(hold);
            continue;
        }
        if (turn != turn_) {
            turn = turn_;
            next = 0;
            last = -1;
            player->restart();
        }
        if (looped != loop_) {
            looped = loop_;
            player->set_loop(looped);
        }
        const std::int64_t end = looped ? -1 : (std::max<std::int64_t>(last, 0) / frames + 1) * frames - 1;
        if (need_ != Need::Pictures || ready_.size() >= kReady || (!looped && last >= end)) {
            work_.wait(hold);
            continue;
        }
        next = std::max(next, std::int64_t(std::floor(seconds_ / step)));
        if (!looped) next = std::min(next, end);
        const FilmLevel level = level_;
        const std::int64_t apart = level.rate > 0 ? std::max<std::int64_t>(1, std::int64_t(std::ceil(1.0 / (double(level.rate) * step) - 1.0e-6))) : 1;
        Pixels rgba;
        if (!spare_.empty()) {
            rgba = std::move(spare_.back());
            spare_.pop_back();
        }
        hold.unlock();
        if (!rgba) rgba = std::make_shared<std::vector<std::uint8_t>>();
        const double at = double(next) * step;
        const FilmFramePtr frame = player->wait_frame_at(at + step * 0.25, kWaitMs);
        const bool fresh = frame && frame->serial != seen && frame->seconds > at - step * 0.5;
        const bool broke = !fresh && player->failed();
        Ready made;
        bool shows = false;
        if (fresh) {
            last = std::int64_t(std::llround(frame->seconds / step));
            next = last + (level.still ? 1 : apart);
            shows = !level.still || film_still_found(frame->seconds, film_nearly_black(*frame)) || (!looped && last >= end);
        } else if (player->buffered_frames()) {
            ++next;
        }
        if (shows) {
            made = {frame->seconds, frame->width, frame->height, nullptr, written(*frame)};
            if (!made.page) {
                made.rgba = rgba;
                made.w = film_picture(*frame, shape_ ? 1 : level.divisor, *rgba, made.h);
                if (shape_) shape_(made.w, made.h, *rgba);
            }
        }
        if (broke) tell(player->error());
        hold.lock();
        if (fresh) {
            counts_.decoded += static_cast<long long>(frame->serial - seen);
            counts_.widened += shows;
            seen = frame->serial;
        }
        if (shows && asked_ == mine && turn_ == turn && need_ == Need::Pictures && level_.still == level.still) {
            if (level.still) made.seconds = std::min(made.seconds, seconds_);
            held_ = level.still;
            if (made.page) keep(std::move(rgba));
            ready_.push_back(std::move(made));
        } else {
            keep(std::move(rgba));
        }
        if (broke && asked_ == mine) {
            failed_ = true;
            error_ = player->error();
        }
    }
}

}
