#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace omc::audio {

struct PcmClip {
    std::vector<std::int16_t> samples;
    std::uint32_t rate = 0;
    int channels = 0;
    bool empty() const { return samples.empty() || channels < 1; }
    std::size_t frames() const { return channels > 0 ? samples.size() / std::size_t(channels) : 0; }
};

using PcmRef = std::shared_ptr<const PcmClip>;

class PcmCache {
public:
    static constexpr std::size_t kDefaultLimit = std::size_t(128) << 20;

    PcmCache();
    explicit PcmCache(std::size_t limit) : limit_(limit) {}

    PcmRef get(const std::string& key, const std::function<PcmClip()>& make);
    PcmRef find(const std::string& key);
    void put(const std::string& key, const PcmRef& clip);
    void trim();
    void set_limit(std::size_t bytes);

    std::size_t limit() const;
    std::size_t bytes() const;
    std::size_t count() const;

private:
    struct Entry {
        PcmRef clip;
        std::size_t bytes = 0;
        std::uint64_t used = 0;
    };
    void trim(std::vector<PcmRef>& dropped);

    mutable std::mutex mtx_;
    std::unordered_map<std::string, Entry> entries_;
    std::size_t limit_ = 0;
    std::size_t bytes_ = 0;
    std::uint64_t clock_ = 0;
};

}
