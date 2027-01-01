#pragma once

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "omc/core/upload_page.hpp"
#include "omc/ui/layout_paint.hpp"
#include "omc/video/film.hpp"

namespace omc::video {

struct FilmPicture {
    double seconds = 0.0;
    std::uint32_t w = 0, h = 0;
    std::uint64_t serial = 0;
    std::shared_ptr<const std::vector<std::uint8_t>> rgba;
    std::shared_ptr<core::UploadPage> page = nullptr;
    ui::PaintImage image() const { return rgba ? ui::PaintImage{w, h, rgba.get()} : ui::PaintImage{}; }
};

struct FilmLevel {
    int divisor = 1, rate = 0;
    bool still = false;
};

inline FilmLevel& film_level() {
    static FilmLevel level;
    return level;
}

std::uint32_t film_picture(const FilmFrame& frame, int divisor, std::vector<std::uint8_t>& out, std::uint32_t& height);
bool film_nearly_black(const FilmFrame& frame);
bool film_still_found(double seconds, bool nearly_black);

class FilmFeed {
public:
    using Load = std::function<std::vector<std::uint8_t>(const std::string& path)>;
    using Shape = std::function<void(std::uint32_t& w, std::uint32_t& h, std::vector<std::uint8_t>& rgba)>;
    enum class Need { Nothing, Length, Sound, Pictures };
    struct Screen {
        std::uint32_t w = 0, h = 0;
    };
    struct Counts {
        long long loads = 0, decoded = 0, widened = 0, shown = 0;
        std::size_t held = 0;
        bool open = false;
    };

    explicit FilmFeed(Load load, std::string tag = {}, Shape shape = {}) : load_(std::move(load)), shape_(std::move(shape)), tag_(std::move(tag)) {}
    ~FilmFeed();
    FilmFeed(const FilmFeed&) = delete;
    FilmFeed& operator=(const FilmFeed&) = delete;

    void set_screen(const Screen& screen) { screen_ = screen; }
    void ask(const std::string& path, Need need, bool loop, double seconds);
    bool at(double seconds);
    void show(const FilmPicture& picture);
    void drop();
    void close();

    const FilmPicture& picture() const { return shown_; }
    bool started() const { return started_; }
    std::shared_ptr<FilmPlayer> player() const;
    bool known() const;
    bool failed() const;
    bool idle() const;
    double length() const;
    std::vector<FilmMark> marks() const;
    std::string error() const;
    Counts counts() const;

private:
    using Pixels = std::shared_ptr<std::vector<std::uint8_t>>;
    struct Ready {
        double seconds = 0.0;
        std::uint32_t w = 0, h = 0;
        Pixels rgba;
        std::shared_ptr<core::UploadPage> page = nullptr;
    };
    bool wanted() const;
    void empty_ready();
    void keep(Pixels rgba);
    void run();
    std::shared_ptr<core::UploadPage> written(const FilmFrame& frame) const;
    std::shared_ptr<FilmPlayer> open(const std::string& path, bool play, bool loop, double from, std::string& why) const;

    Load load_;
    Shape shape_;
    Screen screen_;
    std::string tag_;
    FilmPicture shown_;
    Pixels own_;
    std::vector<Pixels> lent_;
    bool started_ = false;
    std::set<std::string> told_;

    mutable std::mutex lock_;
    std::condition_variable work_;
    std::thread worker_;
    std::string path_, error_;
    Need need_ = Need::Nothing;
    FilmLevel level_;
    bool held_ = false;
    bool loop_ = false, known_ = false, failed_ = false, running_ = false, stop_ = false;
    std::uint64_t asked_ = 0, turn_ = 0;
    double seconds_ = 0.0, length_ = 0.0;
    std::vector<FilmMark> marks_;
    std::shared_ptr<FilmPlayer> playing_;
    std::deque<Ready> ready_;
    std::vector<Pixels> spare_;
    Counts counts_;
};

}
