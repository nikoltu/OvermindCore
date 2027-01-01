#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "omc/audio/pcm_cache.hpp"
#include "omc/audio/vorbis.hpp"

namespace omc::audio {

struct PcmFeed {
    enum class State { Waiting, Running, Whole, Failed };

    std::shared_ptr<PcmClip> clip = std::make_shared<PcmClip>();
    std::atomic<State> state{State::Waiting};
    std::atomic<std::size_t> ready{0};
    std::size_t variant = 0;
};
using PcmFeedRef = std::shared_ptr<const PcmFeed>;

struct PcmSource {
    PcmRef clip;
    PcmFeedRef feed;
    bool empty() const { return !feed && (!clip || clip->empty()); }
};

struct PcmWork {
    PcmClip whole;
    std::unique_ptr<VorbisReader> pieces;
};

class PcmLoader {
public:
    using Open = std::function<PcmWork()>;
    using Done = std::function<void(const std::string& key, const PcmRef& clip)>;

    static constexpr std::size_t kPieceFrames = 16384;

    explicit PcmLoader(Done done) : done_(std::move(done)) {}
    ~PcmLoader();
    PcmLoader(const PcmLoader&) = delete;
    PcmLoader& operator=(const PcmLoader&) = delete;

    struct Way {
        std::string key;
        Open open;
    };
    PcmFeedRef load(std::vector<Way> ways);
    PcmFeedRef load(const std::string& key, Open open) { return load({{key, std::move(open)}}); }
    void close();

private:
    struct Job {
        std::vector<Way> ways;
        bool opened = false;
        std::shared_ptr<PcmFeed> feed;
        std::unique_ptr<VorbisReader> pieces;
    };
    using JobRef = std::shared_ptr<Job>;

    void run();
    JobRef pick() const;
    bool step(Job& job);

    Done done_;
    std::mutex mtx_;
    std::condition_variable wake_, opened_;
    std::vector<JobRef> jobs_;
    std::thread thread_;
    bool opening_ = false;
    bool closed_ = false;
    bool stop_ = false;
};

}
