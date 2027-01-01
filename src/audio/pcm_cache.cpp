#include "omc/audio/pcm_cache.hpp"

#include <algorithm>
#include <cstdlib>
#include <limits>

namespace omc::audio {

namespace {

constexpr std::size_t kEntryBytes = 128;

std::size_t default_limit() {
    if (std::getenv("OMC_SOUND_CACHE_OLD")) return std::numeric_limits<std::size_t>::max();
    const char* text = std::getenv("OMC_SOUND_CACHE_MB");
    const long mb = text ? std::atol(text) : 0;
    return mb > 0 && mb <= 65536 ? std::size_t(mb) << 20 : PcmCache::kDefaultLimit;
}

}

PcmCache::PcmCache() : limit_(default_limit()) {}

PcmRef PcmCache::get(const std::string& key, const std::function<PcmClip()>& make) {
    std::vector<PcmRef> dropped;
    {
        std::lock_guard<std::mutex> lock(mtx_);
        const auto it = entries_.find(key);
        if (it != entries_.end()) {
            it->second.used = ++clock_;
            PcmRef out = it->second.clip;
            trim(dropped);
            return out;
        }
    }
    std::shared_ptr<PcmClip> made = std::make_shared<PcmClip>(make());
    made->samples.shrink_to_fit();
    const std::size_t bytes = made->samples.size() * sizeof(std::int16_t) + key.size() + kEntryBytes;
    std::lock_guard<std::mutex> lock(mtx_);
    const auto [it, added] = entries_.try_emplace(key);
    it->second.used = ++clock_;
    if (added) {
        it->second.clip = std::move(made);
        it->second.bytes = bytes;
        bytes_ += bytes;
    }
    PcmRef out = it->second.clip;
    trim(dropped);
    return out;
}

PcmRef PcmCache::find(const std::string& key) {
    std::lock_guard<std::mutex> lock(mtx_);
    const auto it = entries_.find(key);
    if (it == entries_.end()) return nullptr;
    it->second.used = ++clock_;
    return it->second.clip;
}

void PcmCache::put(const std::string& key, const PcmRef& clip) {
    std::vector<PcmRef> dropped;
    std::lock_guard<std::mutex> lock(mtx_);
    const auto [it, added] = entries_.try_emplace(key);
    it->second.used = ++clock_;
    if (added) {
        it->second.clip = clip;
        it->second.bytes = clip->samples.size() * sizeof(std::int16_t) + key.size() + kEntryBytes;
        bytes_ += it->second.bytes;
    }
    trim(dropped);
}

void PcmCache::trim(std::vector<PcmRef>& dropped) {
    if (bytes_ <= limit_) return;
    std::vector<std::pair<std::uint64_t, const std::string*>> idle;
    for (auto& [key, e] : entries_)
        if (e.clip.use_count() == 1) idle.emplace_back(e.used, &key);
        else e.used = clock_;
    std::sort(idle.begin(), idle.end());
    for (const auto& [used, key] : idle) {
        if (bytes_ <= limit_) break;
        const auto it = entries_.find(*key);
        bytes_ -= it->second.bytes;
        dropped.push_back(std::move(it->second.clip));
        entries_.erase(it);
    }
}

void PcmCache::trim() {
    std::vector<PcmRef> dropped;
    std::lock_guard<std::mutex> lock(mtx_);
    trim(dropped);
}

void PcmCache::set_limit(std::size_t bytes) {
    std::vector<PcmRef> dropped;
    std::lock_guard<std::mutex> lock(mtx_);
    limit_ = bytes;
    trim(dropped);
}

std::size_t PcmCache::limit() const {
    std::lock_guard<std::mutex> lock(mtx_);
    return limit_;
}

std::size_t PcmCache::bytes() const {
    std::lock_guard<std::mutex> lock(mtx_);
    return bytes_;
}

std::size_t PcmCache::count() const {
    std::lock_guard<std::mutex> lock(mtx_);
    return entries_.size();
}

}
