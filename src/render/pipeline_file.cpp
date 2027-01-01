#include "omc/render/pipeline_file.hpp"

#include <algorithm>
#include <cstring>
#include <exception>
#include <filesystem>
#include <mutex>

#include "omc/platform/file.hpp"

namespace omc::render {

namespace {

constexpr std::uint8_t kMagic[8] = {'O', 'M', 'C', 'P', 'I', 'P', 'E', 0};
constexpr std::uint32_t kVersion = 1;
constexpr std::size_t kSumAt = kPipelineFileHead - 8;

void put(std::vector<std::uint8_t>& to, std::uint64_t v, int bytes) {
    for (int i = 0; i < bytes; ++i) to.push_back(std::uint8_t(v >> (8 * i)));
}

std::uint64_t get(const std::uint8_t* p, int bytes) {
    std::uint64_t v = 0;
    for (int i = 0; i < bytes; ++i) v |= std::uint64_t(p[i]) << (8 * i);
    return v;
}

std::uint64_t mix(std::uint64_t h, const std::uint8_t* p, std::size_t n) {
    constexpr std::uint64_t kPrime = 1099511628211ull;
    for (; n >= 8; p += 8, n -= 8) {
        std::uint64_t word = 0;
        std::memcpy(&word, p, 8);
        h = (h ^ word) * kPrime;
        h ^= h >> 32;
    }
    for (; n > 0; ++p, --n) h = (h ^ *p) * kPrime;
    return h;
}

std::uint64_t checksum(const std::uint8_t* head, const std::uint8_t* data, std::size_t size) {
    return mix(mix(14695981039346656037ull, head, kSumAt), data, size);
}

bool same_driver(const std::uint8_t* data, const PipelineDriver& d) {
    return get(data + 8, 4) == d.vendor && get(data + 12, 4) == d.device && std::equal(d.uuid.begin(), d.uuid.end(), data + 16);
}

bool sound_head(const std::uint8_t* data, std::size_t size) {
    if (size < kPipelineDataHead) return false;
    const std::uint64_t head = get(data, 4);
    return head >= kPipelineDataHead && head <= size && get(data + 4, 4) == 1;
}

}

const char* pipeline_file_word(PipelineFile state) {
    switch (state) {
        case PipelineFile::Off: return "file off";
        case PipelineFile::Used: return "file used";
        case PipelineFile::Absent: return "no file yet";
        case PipelineFile::TooLarge: return "file ignored: too large";
        case PipelineFile::Damaged: return "file ignored: damaged";
        case PipelineFile::OtherVersion: return "file ignored: other version";
        case PipelineFile::OtherDriver: return "file ignored: other driver";
        case PipelineFile::Refused: return "file ignored: refused by the driver";
        case PipelineFile::LastStartDied: return "file deleted: the last start died while using it";
    }
    return "";
}

std::vector<std::uint8_t> pack_pipelines(const std::vector<std::uint8_t>& data, const PipelineDriver& driver) {
    std::vector<std::uint8_t> out;
    out.reserve(kPipelineFileHead + data.size());
    out.insert(out.end(), std::begin(kMagic), std::end(kMagic));
    put(out, kVersion, 4);
    put(out, sizeof(void*), 4);
    put(out, driver.vendor, 4);
    put(out, driver.device, 4);
    put(out, driver.version, 4);
    out.insert(out.end(), driver.uuid.begin(), driver.uuid.end());
    put(out, data.size(), 8);
    put(out, checksum(out.data(), data.data(), data.size()), 8);
    out.insert(out.end(), data.begin(), data.end());
    return out;
}

PipelineFile unpack_pipelines(const std::vector<std::uint8_t>& file, const PipelineDriver& driver, std::vector<std::uint8_t>& data) {
    data.clear();
    if (file.size() > kPipelineFileMost) return PipelineFile::TooLarge;
    if (file.size() < 12 || !std::equal(std::begin(kMagic), std::end(kMagic), file.begin())) return PipelineFile::Damaged;
    const std::uint8_t* p = file.data();
    if (get(p + 8, 4) != kVersion) return PipelineFile::OtherVersion;
    if (file.size() < kPipelineFileHead) return PipelineFile::Damaged;
    const std::uint8_t* body = p + kPipelineFileHead;
    const std::size_t size = file.size() - kPipelineFileHead;
    if (get(p + 44, 8) != size || get(p + kSumAt, 8) != checksum(p, body, size)) return PipelineFile::Damaged;
    if (get(p + 12, 4) != sizeof(void*) || get(p + 16, 4) != driver.vendor || get(p + 20, 4) != driver.device || get(p + 24, 4) != driver.version ||
        !std::equal(driver.uuid.begin(), driver.uuid.end(), p + 28))
        return PipelineFile::OtherDriver;
    if (!sound_head(body, size)) return PipelineFile::Damaged;
    if (!same_driver(body, driver)) return PipelineFile::OtherDriver;
    data.assign(body, body + size);
    return PipelineFile::Used;
}

PipelineFile read_pipeline_file(const std::string& path, const PipelineDriver& driver, std::vector<std::uint8_t>& data) {
    data.clear();
    if (!platform::file_exists(path)) return PipelineFile::Absent;
    try {
        if (platform::file_size(path) > kPipelineFileMost) return PipelineFile::TooLarge;
        return unpack_pipelines(platform::read_file(path), driver, data);
    } catch (const std::exception&) {
        data.clear();
        return PipelineFile::Damaged;
    }
}

bool write_pipeline_file(const std::string& path, const PipelineDriver& driver, const std::vector<std::uint8_t>& data) {
    static std::mutex one;
    const std::lock_guard<std::mutex> hold(one);
    if (data.size() + kPipelineFileHead > kPipelineFileMost) {
        std::error_code ec;
        std::filesystem::remove(platform::u8path(path), ec);
        return false;
    }
    if (!sound_head(data.data(), data.size()) || !same_driver(data.data(), driver)) return false;
    return platform::replace_file(path, pack_pipelines(data, driver));
}

}
