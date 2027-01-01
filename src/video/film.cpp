#include "omc/video/film.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <exception>
#include <iterator>
#include <map>
#include <utility>

#include <ogg/ogg.h>
#include <theora/theoradec.h>

namespace omc::video {

struct FilmStreams {
    std::vector<std::uint8_t> bytes;
    int film_serial = 0;
    std::vector<std::int64_t> whole;
};

namespace {

constexpr std::size_t kFeedBytes = 65536;
constexpr int kMostSkipped = 8;
constexpr std::size_t kSoundGroup = 16;

using Packets = std::vector<std::vector<std::uint8_t>>;

class PageReader {
public:
    explicit PageReader(const std::vector<std::uint8_t>& bytes) : bytes_(bytes) { ogg_sync_init(&sync_); }
    ~PageReader() { ogg_sync_clear(&sync_); }
    PageReader(const PageReader&) = delete;
    PageReader& operator=(const PageReader&) = delete;

    int next(ogg_page& page) {
        for (;;) {
            const long got = ogg_sync_pageseek(&sync_, &page);
            if (got > 0) return 1;
            if (got < 0) return -1;
            const std::size_t left = bytes_.size() - at_;
            if (!left) return sync_.fill > sync_.returned ? -1 : 0;
            const std::size_t n = std::min(left, kFeedBytes);
            char* to = ogg_sync_buffer(&sync_, long(n));
            if (!to) return -1;
            std::memcpy(to, bytes_.data() + at_, n);
            ogg_sync_wrote(&sync_, long(n));
            at_ += n;
        }
    }

private:
    const std::vector<std::uint8_t>& bytes_;
    std::size_t at_ = 0;
    ogg_sync_state sync_;
};

class Stream {
public:
    explicit Stream(int serial) { ok_ = ogg_stream_init(&state_, serial) == 0; }
    ~Stream() {
        if (ok_) ogg_stream_clear(&state_);
    }
    Stream(const Stream&) = delete;
    Stream& operator=(const Stream&) = delete;
    bool put(ogg_page& page) { return ok_ && ogg_stream_pagein(&state_, &page) == 0; }
    int next(ogg_packet& packet) { return ok_ ? ogg_stream_packetout(&state_, &packet) : -1; }

private:
    ogg_stream_state state_;
    bool ok_ = false;
};

class Headers {
public:
    Headers() {
        th_info_init(&info);
        th_comment_init(&comment);
    }
    ~Headers() {
        th_setup_free(setup);
        th_comment_clear(&comment);
        th_info_clear(&info);
    }
    Headers(const Headers&) = delete;
    Headers& operator=(const Headers&) = delete;
    bool take(ogg_packet& packet) { return th_decode_headerin(&info, &comment, &setup, &packet) > 0; }

    th_info info;
    th_comment comment;
    th_setup_info* setup = nullptr;
};

bool starts_with(const ogg_packet& p, const char* word, std::size_t n) { return p.bytes >= long(n) && std::memcmp(p.packet, word, n) == 0; }

const char* check_info(const th_info& i, const FilmLimits& l) {
    if (!i.pic_width || !i.pic_height) return "film: empty picture";
    if (i.frame_width > l.max_width || i.frame_height > l.max_height) return "film: picture too large";
    if (i.pic_x > i.frame_width || i.pic_width > i.frame_width - i.pic_x || i.pic_y > i.frame_height || i.pic_height > i.frame_height - i.pic_y)
        return "film: picture outside its frame";
    if (!i.fps_numerator || !i.fps_denominator) return "film: no frame rate";
    if (i.pixel_fmt != TH_PF_420 && i.pixel_fmt != TH_PF_422 && i.pixel_fmt != TH_PF_444) return "film: unknown pixel layout";
    return nullptr;
}

std::vector<std::uint8_t> sound_group(Packets& packets, std::size_t from, std::size_t to) {
    std::vector<std::uint8_t> out;
    ogg_stream_state s;
    if (ogg_stream_init(&s, 1) != 0) return out;
    ogg_page page;
    const auto keep = [&] {
        out.insert(out.end(), page.header, page.header + page.header_len);
        out.insert(out.end(), page.body, page.body + page.body_len);
    };
    ogg_int64_t number = 0;
    const auto add = [&](std::vector<std::uint8_t>& data) {
        ogg_packet p{};
        p.packet = data.data();
        p.bytes = long(data.size());
        p.b_o_s = number == 0;
        p.packetno = number++;
        ogg_stream_packetin(&s, &p);
        while (ogg_stream_pageout(&s, &page)) keep();
    };
    for (std::size_t i = 0; i < 3; ++i) add(packets[i]);
    for (std::size_t i = from; i < to; ++i) add(packets[i]);
    while (ogg_stream_flush(&s, &page)) keep();
    ogg_stream_clear(&s);
    return out;
}

class SideStreams {
public:
    void add(int serial, const ogg_packet& head, std::unique_ptr<Stream> stream, FilmInfo& info) {
        info.notes.push_back("stream " + std::to_string(serial) + " begins '" + film_words(head.packet, std::size_t(head.bytes)) + "'");
        streams_[serial] = std::move(stream);
    }
    void put(int serial, ogg_page& page, double seconds, FilmInfo& info) {
        const auto at = streams_.find(serial);
        if (at == streams_.end() || !at->second->put(page)) return;
        ogg_packet packet;
        while (at->second->next(packet) == 1 && info.marks.size() < kMostMarks) {
            std::string words = film_words(packet.packet, std::size_t(packet.bytes));
            if (!words.empty()) info.marks.push_back({seconds, serial, std::move(words)});
        }
    }

private:
    static constexpr std::size_t kMostMarks = 4096;
    std::map<int, std::unique_ptr<Stream>> streams_;
};

void note_comments(const th_comment& from, FilmInfo& info) {
    for (int i = 0; i < from.comments; ++i)
        info.notes.push_back("comment '" + film_words(reinterpret_cast<const std::uint8_t*>(from.user_comments[i]), std::size_t(from.comment_lengths[i])) + "'");
}

std::uint8_t clamp8(int v) { return std::uint8_t(v < 0 ? 0 : v > 255 ? 255 : v); }

}

struct FilmPlayer::Decoder {
    explicit Decoder(const FilmStreams& s) : streams(s), reader(s.bytes), stream(s.film_serial) {}
    ~Decoder() { th_decode_free(ctx); }

    bool packet(ogg_packet& out) {
        for (;;) {
            const int got = stream.next(out);
            if (got > 0) return true;
            if (got < 0) return false;
            ogg_page page;
            do {
                if (reader.next(page) != 1) return false;
            } while (ogg_page_serialno(&page) != streams.film_serial);
            if (!stream.put(page)) return false;
        }
    }

    bool start() {
        ogg_packet p;
        for (int i = 0; i < 3; ++i)
            if (!packet(p) || !headers.take(p)) return false;
        ctx = th_decode_alloc(&headers.info, headers.setup);
        return ctx != nullptr;
    }

    const FilmStreams& streams;
    PageReader reader;
    Stream stream;
    Headers headers;
    th_dec_ctx* ctx = nullptr;
};

void FilmFrame::to_rgba(std::vector<std::uint8_t>& out) const {
    out.resize(std::size_t(width) * height * 4);
    write_rgba(out.data());
}

void FilmFrame::write_rgba(std::uint8_t* out) const {
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::uint8_t* luma = planes[0].pixels.data() + std::size_t(y) * planes[0].width;
        const std::size_t row = std::size_t((y + chroma_skip_y) >> chroma_shift_y) * planes[1].width;
        const std::uint8_t* cb = planes[1].pixels.data() + row;
        const std::uint8_t* cr = planes[2].pixels.data() + row;
        std::uint8_t* to = out + std::size_t(y) * width * 4;
        for (std::uint32_t x = 0; x < width; ++x, to += 4) {
            const std::uint32_t cx = (x + chroma_skip_x) >> chroma_shift_x;
            const int l = 298 * (int(luma[x]) - 16) + 128, b = int(cb[cx]) - 128, r = int(cr[cx]) - 128;
            to[0] = clamp8((l + 409 * r) >> 8);
            to[1] = clamp8((l - 100 * b - 208 * r) >> 8);
            to[2] = clamp8((l + 516 * b) >> 8);
            to[3] = 255;
        }
    }
}

bool FilmPlayer::open(std::vector<std::uint8_t> bytes, const FilmLimits& limits) {
    close();
    error_.clear();
    failed_ = false;
    limits_ = limits;
    limits_.frames_ahead = std::max<std::size_t>(1, limits.frames_ahead);
    if (bytes.size() > limits_.max_file_bytes) return fail("film: file too large"), false;

    auto streams = std::make_shared<FilmStreams>();
    streams->bytes = std::move(bytes);
    FilmInfo info;
    Packets track;
    std::shared_ptr<audio::VorbisPcm> pcm;
    {
        PageReader reader(streams->bytes);
        std::unique_ptr<Stream> film, sound;
        int sound_serial = 0, film_headers = 0;
        std::int64_t sound_end = 0;
        const auto keep_sound = [&track](const ogg_packet& p) {
            if (track.size() < 3 || (p.bytes > 0 && !(p.packet[0] & 1))) track.emplace_back(p.packet, p.packet + p.bytes);
        };
        bool heads = true;
        Headers headers;
        SideStreams side;
        ogg_page page;
        ogg_packet packet;
        int got;
        while ((got = reader.next(page)) == 1) {
            const int serial = ogg_page_serialno(&page);
            if (ogg_page_bos(&page)) {
                if (!heads) return fail("film: chained streams"), false;
                auto probe = std::make_unique<Stream>(serial);
                if (!probe->put(page) || probe->next(packet) != 1) return fail("film: damaged stream start"), false;
                if (!film && starts_with(packet, "\x80theora", 7)) {
                    if (!headers.take(packet)) return fail("film: damaged picture header"), false;
                    if (const char* why = check_info(headers.info, limits_)) return fail(why), false;
                    film_headers = 1;
                    streams->film_serial = serial;
                    film = std::move(probe);
                } else if (!sound && starts_with(packet, "\x01vorbis", 7)) {
                    sound_serial = serial;
                    keep_sound(packet);
                    sound = std::move(probe);
                } else {
                    side.add(serial, packet, std::move(probe), info);
                }
                continue;
            }
            heads = false;
            if (film && serial == streams->film_serial) {
                if (!film->put(page)) return fail("film: damaged picture page"), false;
                int n;
                while ((n = film->next(packet)) == 1) {
                    if (film_headers < 3) {
                        if (!headers.take(packet)) return fail("film: damaged picture header"), false;
                        ++film_headers;
                    } else {
                        if (th_packet_iskeyframe(&packet) > 0) streams->whole.push_back(info.frames);
                        ++info.frames;
                    }
                }
                if (n < 0) return fail("film: missing picture page"), false;
            } else if (sound && serial == sound_serial) {
                if (!sound->put(page)) return fail("film: damaged sound page"), false;
                int n;
                while ((n = sound->next(packet)) == 1) keep_sound(packet);
                if (n < 0) return fail("film: missing sound page"), false;
                sound_end = std::max<std::int64_t>(sound_end, ogg_page_granulepos(&page));
            } else {
                side.put(serial, page, headers.info.fps_numerator ? double(info.frames) * headers.info.fps_denominator / headers.info.fps_numerator : 0.0, info);
            }
        }
        if (got < 0) return fail("film: damaged or cut container"), false;
        if (!film || film_headers < 3 || !info.frames) return fail("film: no pictures"), false;
        note_comments(headers.comment, info);
        info.width = headers.info.pic_width;
        info.height = headers.info.pic_height;
        info.rate_num = headers.info.fps_numerator;
        info.rate_den = headers.info.fps_denominator;
        if (sound) {
            if (track.size() < 3) return fail("film: damaged sound header"), false;
            try {
                const std::vector<std::uint8_t> head = sound_group(track, 0, 0);
                const audio::VorbisIdent id = audio::probe_ogg_vorbis(head);
                if (id.channels <= 0 || !id.rate || id.blocksize1 <= 0) return fail("film: damaged sound header"), false;
                audio::decode_ogg_vorbis(head);
                const double most = double(track.size() - 3) * double(id.blocksize1 / 2);
                const std::int64_t frames = std::min(sound_end, std::int64_t(most));
                if (double(frames) * double(id.channels) * 2.0 > double(limits_.max_sound_bytes)) return fail("film: sound too long"), false;
                if (frames > 0) {
                    pcm = std::make_shared<audio::VorbisPcm>();
                    pcm->channels = id.channels;
                    pcm->rate = id.rate;
                    pcm->final_granule = sound_end;
                    pcm->interleaved.resize(std::size_t(frames) * std::size_t(id.channels));
                    info.has_sound = true;
                    info.sound_channels = id.channels;
                    info.sound_rate = id.rate;
                    info.sound_frames = frames;
                }
            } catch (const std::exception& e) {
                return fail(std::string("film: ") + e.what()), false;
            }
        }
    }
    info_ = info;
    streams_ = std::move(streams);
    stop_ = false;
    if (!limits_.play) return true;
    wanted_ = std::max(0.0, limits_.from);
    pcm_ = std::move(pcm);
    sound_ready_ = 0;
    sound_pending_ = info_.has_sound;
    try {
        video_ = std::thread([this] {
            try {
                run_video();
            } catch (const std::exception& e) {
                fail(std::string("film: ") + e.what());
            }
        });
        if (info_.has_sound) sound_worker_ = std::thread([this, t = std::move(track)]() mutable { run_sound(std::move(t)); });
    } catch (const std::exception& e) {
        const std::string why = std::string("film: ") + e.what();
        close();
        return fail(why), false;
    }
    return true;
}

void FilmPlayer::close() {
    {
        const std::lock_guard<std::mutex> hold(lock_);
        stop_ = true;
    }
    room_.notify_all();
    ready_.notify_all();
    if (video_.joinable()) video_.join();
    if (sound_worker_.joinable()) sound_worker_.join();
    ahead_.clear();
    current_.reset();
    pcm_.reset();
    streams_.reset();
    info_ = FilmInfo{};
    wanted_ = 0.0;
    idle_ = false;
    sound_pending_ = false;
    ++generation_;
}

void FilmPlayer::fail(const std::string& why) {
    {
        const std::lock_guard<std::mutex> hold(lock_);
        if (error_.empty()) error_ = why;
        idle_ = failed_ = true;
    }
    ready_.notify_all();
}

void FilmPlayer::run_sound(std::vector<std::vector<std::uint8_t>> packets) {
    audio::VorbisPcm& to = *pcm_;
    std::size_t at = 0;
    try {
        for (std::size_t from = 3; !stop_ && from + 1 < packets.size() && at < to.interleaved.size(); from += kSoundGroup) {
            const std::size_t end = std::min(packets.size(), from + kSoundGroup + 1);
            const audio::VorbisPcm part = audio::decode_ogg_vorbis(sound_group(packets, from, end));
            if (part.channels != to.channels) break;
            const std::size_t n = std::min(part.interleaved.size(), to.interleaved.size() - at);
            std::copy_n(part.interleaved.begin(), n, to.interleaved.begin() + std::ptrdiff_t(at));
            at += n;
            sound_ready_ = std::int64_t(at / std::size_t(to.channels));
        }
    } catch (const std::exception& e) {
        const std::lock_guard<std::mutex> hold(lock_);
        if (error_.empty()) error_ = std::string("film: ") + e.what();
    }
    sound_pending_ = false;
}

void FilmPlayer::run_video() {
    const std::shared_ptr<const FilmStreams> streams = streams_;
    const double step = double(info_.rate_den) / double(info_.rate_num);
    std::unique_ptr<Decoder> dec;
    std::uint64_t generation = 0, serial = 0;
    std::int64_t index = 0, loop = 0, whole = 0;
    int skipped = 0;
    {
        const std::lock_guard<std::mutex> hold(lock_);
        generation = generation_;
    }
    for (;;) {
        double wanted = 0.0;
        {
            std::unique_lock<std::mutex> hold(lock_);
            room_.wait(hold, [&] {
                if (index >= info_.frames && !loop_ && !idle_ && generation == generation_) {
                    idle_ = true;
                    ready_.notify_all();
                }
                return stop_ || generation != generation_ || (index >= info_.frames ? loop_ : ahead_.size() < limits_.frames_ahead);
            });
            if (stop_) return;
            if (generation != generation_) {
                generation = generation_;
                index = loop = 0;
                skipped = 0;
                dec.reset();
            } else if (index >= info_.frames) {
                index = 0;
                ++loop;
                dec.reset();
            }
            idle_ = false;
            wanted = wanted_;
            if (limits_.jump) {
                const std::int64_t to = std::int64_t(std::floor(wanted / step + 1.0e-6));
                if (loop_ && to / info_.frames > loop) {
                    loop = to / info_.frames;
                    index = 0;
                    dec.reset();
                }
                const auto after = std::upper_bound(streams->whole.begin(), streams->whole.end(), to - loop * info_.frames);
                whole = after == streams->whole.begin() ? 0 : *std::prev(after);
            }
        }
        if (!dec) {
            dec = std::make_unique<Decoder>(*streams);
            if (!dec->start()) return fail("film: decoder refused the stream");
        }
        ogg_packet packet;
        for (; index < whole; ++index)
            if (!dec->packet(packet)) return fail("film: missing picture");
        if (!dec->packet(packet)) return fail("film: missing picture");
        const int got = th_decode_packetin(dec->ctx, &packet, nullptr);
        if (got != 0 && got != TH_DUPFRAME) return fail("film: damaged picture");
        const std::int64_t shown = loop * info_.frames + index;
        const double at = double(shown) * step;
        const bool last = index + 1 >= info_.frames;
        ++index;
        if (at + step <= wanted && !last && skipped < kMostSkipped) {
            ++skipped;
            continue;
        }
        skipped = 0;
        th_ycbcr_buffer raw;
        if (th_decode_ycbcr_out(dec->ctx, raw) != 0) return fail("film: no decoded picture");
        const th_info& ti = dec->headers.info;
        auto frame = std::make_shared<FilmFrame>();
        frame->serial = ++serial;
        frame->index = index - 1;
        frame->loop = loop;
        frame->seconds = at;
        frame->width = info_.width;
        frame->height = info_.height;
        frame->chroma_shift_x = ti.pixel_fmt == TH_PF_444 ? 0 : 1;
        frame->chroma_shift_y = ti.pixel_fmt == TH_PF_420 ? 1 : 0;
        frame->chroma_skip_x = ti.pic_x & frame->chroma_shift_x;
        frame->chroma_skip_y = ti.pic_y & frame->chroma_shift_y;
        for (int i = 0; i < 3; ++i) {
            const std::uint32_t sx = i ? frame->chroma_shift_x : 0, sy = i ? frame->chroma_shift_y : 0;
            const std::uint32_t x0 = ti.pic_x >> sx, y0 = ti.pic_y >> sy;
            FilmPlane& p = frame->planes[i];
            p.width = ((ti.pic_x + ti.pic_width + sx) >> sx) - x0;
            p.height = ((ti.pic_y + ti.pic_height + sy) >> sy) - y0;
            p.pixels.resize(std::size_t(p.width) * p.height);
            for (std::uint32_t y = 0; y < p.height; ++y)
                std::memcpy(p.pixels.data() + std::size_t(y) * p.width, raw[i].data + std::ptrdiff_t(y0 + y) * raw[i].stride + x0, p.width);
        }
        {
            const std::lock_guard<std::mutex> hold(lock_);
            if (generation == generation_) {
                ahead_.push_back(std::move(frame));
                idle_ = last && !loop_;
            }
        }
        ready_.notify_all();
    }
}

void FilmPlayer::take(double seconds) {
    wanted_ = std::max(wanted_, seconds);
    bool moved = false;
    while (!ahead_.empty() && ahead_.front()->seconds <= seconds) {
        current_ = std::move(ahead_.front());
        ahead_.pop_front();
        moved = true;
    }
    if (moved) room_.notify_all();
}

FilmFramePtr FilmPlayer::frame_at(double seconds) {
    const std::lock_guard<std::mutex> hold(lock_);
    take(seconds);
    return current_;
}

FilmFramePtr FilmPlayer::wait_frame_at(double seconds, int timeout_ms) {
    const double step = info_.rate_num ? double(info_.rate_den) / double(info_.rate_num) : 0.0;
    std::unique_lock<std::mutex> hold(lock_);
    ready_.wait_for(hold, std::chrono::milliseconds(timeout_ms), [&] {
        take(seconds);
        return stop_ || idle_ || !ahead_.empty() || (current_ && current_->seconds + step > seconds);
    });
    return current_;
}

void FilmPlayer::restart() {
    {
        const std::lock_guard<std::mutex> hold(lock_);
        if (!streams_ || stop_ || failed_) return;
        ++generation_;
        ahead_.clear();
        current_.reset();
        wanted_ = 0.0;
        idle_ = false;
    }
    room_.notify_all();
}

void FilmPlayer::set_loop(bool on) {
    {
        const std::lock_guard<std::mutex> hold(lock_);
        loop_ = on;
        if (on && !failed_) idle_ = false;
    }
    room_.notify_all();
}

bool FilmPlayer::ended(double seconds) const {
    const std::lock_guard<std::mutex> hold(lock_);
    return !streams_ || (!loop_ && idle_ && ahead_.empty() && (!current_ || seconds >= current_->seconds + double(info_.rate_den) / double(info_.rate_num)));
}

bool FilmPlayer::failed() const {
    const std::lock_guard<std::mutex> hold(lock_);
    return failed_;
}

std::shared_ptr<const audio::VorbisPcm> FilmPlayer::sound() const {
    const std::lock_guard<std::mutex> hold(lock_);
    return pcm_;
}

double FilmPlayer::sound_ready_seconds() const { return info_.sound_rate ? double(sound_ready_) / double(info_.sound_rate) : 0.0; }

audio::Voice FilmPlayer::sound_voice(const audio::VorbisPcm& pcm) {
    audio::Voice v;
    v.samples = pcm.interleaved.data();
    v.frame_count = pcm.frames();
    v.src_rate = pcm.rate;
    v.channels = pcm.channels;
    return v;
}

std::string FilmPlayer::error() const {
    const std::lock_guard<std::mutex> hold(lock_);
    return error_;
}

std::size_t FilmPlayer::buffered_frames() const {
    const std::lock_guard<std::mutex> hold(lock_);
    return ahead_.size();
}

}
