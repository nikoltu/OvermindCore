#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "omc/audio/mixer.hpp"
#include "omc/audio/vorbis.hpp"
#include "omc/video/film_marks.hpp"

namespace omc::video {

struct FilmLimits {
    std::uint32_t max_width = 4096, max_height = 4096;
    std::size_t max_file_bytes = std::size_t(512) << 20;
    std::size_t max_sound_bytes = std::size_t(128) << 20;
    std::size_t frames_ahead = 4;
    bool play = true;
    bool jump = false;
    double from = 0.0;
};

struct FilmInfo {
    std::uint32_t width = 0, height = 0;
    std::uint32_t rate_num = 0, rate_den = 0;
    std::int64_t frames = 0;
    bool has_sound = false;
    int sound_channels = 0;
    std::uint32_t sound_rate = 0;
    std::int64_t sound_frames = 0;
    std::vector<FilmMark> marks;
    std::vector<std::string> notes;
    double seconds() const { return rate_num ? double(frames) * double(rate_den) / double(rate_num) : 0.0; }
};

struct FilmPlane {
    std::uint32_t width = 0, height = 0;
    std::vector<std::uint8_t> pixels;
};

struct FilmFrame {
    std::uint64_t serial = 0;
    std::int64_t index = 0;
    std::int64_t loop = 0;
    double seconds = 0.0;
    std::uint32_t width = 0, height = 0;
    std::uint32_t chroma_shift_x = 0, chroma_shift_y = 0;
    std::uint32_t chroma_skip_x = 0, chroma_skip_y = 0;
    FilmPlane planes[3];
    void to_rgba(std::vector<std::uint8_t>& out) const;
    void write_rgba(std::uint8_t* out) const;
};

using FilmFramePtr = std::shared_ptr<const FilmFrame>;

struct FilmStreams;

class FilmPlayer {
public:
    FilmPlayer() = default;
    ~FilmPlayer() { close(); }
    FilmPlayer(const FilmPlayer&) = delete;
    FilmPlayer& operator=(const FilmPlayer&) = delete;

    bool open(std::vector<std::uint8_t> bytes, const FilmLimits& limits = {});
    void close();
    bool is_open() const { return streams_ != nullptr; }
    const FilmInfo& info() const { return info_; }

    FilmFramePtr frame_at(double seconds);
    FilmFramePtr wait_frame_at(double seconds, int timeout_ms);
    void restart();
    void set_loop(bool on);
    bool ended(double seconds) const;
    bool failed() const;

    std::shared_ptr<const audio::VorbisPcm> sound() const;
    bool sound_pending() const { return sound_pending_; }
    double sound_ready_seconds() const;
    static audio::Voice sound_voice(const audio::VorbisPcm& pcm);

    std::string error() const;
    std::size_t buffered_frames() const;

private:
    struct Decoder;
    void run_video();
    void run_sound(std::vector<std::vector<std::uint8_t>> packets);
    void take(double seconds);
    void fail(const std::string& why);

    FilmInfo info_;
    FilmLimits limits_;
    std::shared_ptr<const FilmStreams> streams_;
    std::thread video_, sound_worker_;
    std::atomic<bool> stop_{false};
    mutable std::mutex lock_;
    std::condition_variable room_, ready_;
    std::deque<FilmFramePtr> ahead_;
    FilmFramePtr current_;
    std::shared_ptr<audio::VorbisPcm> pcm_;
    std::atomic<std::int64_t> sound_ready_{0};
    std::atomic<bool> sound_pending_{false};
    std::string error_;
    std::uint64_t generation_ = 0;
    double wanted_ = 0.0;
    bool loop_ = false;
    bool idle_ = false;
    bool failed_ = false;
};

}
