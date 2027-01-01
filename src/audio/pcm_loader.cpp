#include "omc/audio/pcm_loader.hpp"

#include <algorithm>
#include <exception>

namespace omc::audio {

PcmLoader::~PcmLoader() {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        stop_ = true;
    }
    wake_.notify_all();
    if (thread_.joinable()) thread_.join();
}

PcmFeedRef PcmLoader::load(std::vector<Way> ways) {
    std::lock_guard<std::mutex> lk(mtx_);
    const auto same = [&](const Way& a, const Way& b) { return a.key == b.key; };
    for (const JobRef& j : jobs_)
        if (std::equal(j->ways.begin(), j->ways.end(), ways.begin(), ways.end(), same)) return j->feed;
    auto job = std::make_shared<Job>();
    job->ways = std::move(ways);
    job->feed = std::make_shared<PcmFeed>();
    if (closed_) {
        job->feed->state.store(PcmFeed::State::Failed);
        return job->feed;
    }
    jobs_.push_back(job);
    if (!thread_.joinable()) thread_ = std::thread([this] { run(); });
    wake_.notify_all();
    return job->feed;
}

void PcmLoader::close() {
    std::unique_lock<std::mutex> lk(mtx_);
    closed_ = true;
    for (auto it = jobs_.begin(); it != jobs_.end();) {
        if ((*it)->opened || (*it)->feed->state.load() != PcmFeed::State::Waiting) {
            ++it;
            continue;
        }
        (*it)->feed->state.store(PcmFeed::State::Failed);
        it = jobs_.erase(it);
    }
    opened_.wait(lk, [this] { return !opening_; });
}

PcmLoader::JobRef PcmLoader::pick() const {
    JobRef best;
    for (const JobRef& j : jobs_) {
        if (!j->opened) return j;
        if (!best || j->feed->ready.load() < best->feed->ready.load()) best = j;
    }
    return best;
}

bool PcmLoader::step(Job& job) {
    PcmFeed& feed = *job.feed;
    PcmClip& clip = *feed.clip;
    if (job.pieces) {
        std::vector<std::int16_t> part;
        const std::size_t channels = std::size_t(clip.channels), at = feed.ready.load();
        const bool more = job.pieces->read(part, kPieceFrames);
        const std::size_t n = std::min(part.size() / channels, clip.frames() - at);
        std::copy_n(part.begin(), n * channels, clip.samples.begin() + std::ptrdiff_t(at * channels));
        feed.ready.store(at + n);
        if (more && at + n < clip.frames()) return true;
        job.pieces.reset();
    }
    return false;
}

void PcmLoader::run() {
    std::unique_lock<std::mutex> lk(mtx_);
    while (true) {
        wake_.wait(lk, [this] { return stop_ || !jobs_.empty(); });
        if (stop_) return;
        const JobRef job = pick();
        const Way& way = job->ways[job->feed->variant];
        const bool fresh = !job->opened;
        job->opened = true;
        opening_ = fresh;
        lk.unlock();
        bool more = false;
        try {
            if (fresh) {
                PcmWork work = way.open();
                PcmClip& clip = *job->feed->clip;
                if (work.pieces) {
                    clip.channels = work.pieces->channels();
                    clip.rate = work.pieces->rate();
                    clip.samples.resize(work.pieces->frames() * std::size_t(clip.channels));
                    job->pieces = std::move(work.pieces);
                } else {
                    clip = std::move(work.whole);
                    job->feed->ready.store(clip.frames());
                }
                lk.lock();
                opening_ = false;
                lk.unlock();
                opened_.notify_all();
            }
            more = step(*job);
            if (more) job->feed->state.store(PcmFeed::State::Running);
        } catch (const std::exception&) {
            job->pieces.reset();
            more = false;
        }
        const bool whole = !more && job->feed->ready.load() > 0;
        const bool next = !more && !whole && job->feed->variant + 1 < job->ways.size();
        if (!more && !next) job->feed->state.store(whole ? PcmFeed::State::Whole : PcmFeed::State::Failed);
        if (!more && done_) done_(way.key, whole ? PcmRef(job->feed->clip) : PcmRef());
        lk.lock();
        opening_ = false;
        if (next && closed_) job->feed->state.store(PcmFeed::State::Failed);
        if (next && !closed_) {
            ++job->feed->variant;
            job->opened = false;
            more = true;
        }
        opened_.notify_all();
        if (!more) jobs_.erase(std::remove(jobs_.begin(), jobs_.end(), job), jobs_.end());
    }
}

}
