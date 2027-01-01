#pragma once

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace omc::casc {
class Storage;
}

namespace omc::campaign {

double ogg_seconds(const std::vector<std::uint8_t>& ogg);

using SoundRead = std::function<std::vector<std::uint8_t>()>;

class SoundLengths {
  public:
    using Bytes = std::vector<std::uint8_t>;
    using Read = std::function<Bytes(const std::string& path)>;
    static constexpr std::size_t kHeldBytes = std::size_t(16) << 20;

    SoundLengths(const casc::Storage& store, std::vector<std::string> asset_roots);
    SoundLengths(Read read, std::vector<std::string> asset_roots);
    ~SoundLengths();
    SoundLengths(const SoundLengths&) = delete;
    SoundLengths& operator=(const SoundLengths&) = delete;

    void add_catalog_xml(const std::vector<std::uint8_t>& xml);

    std::vector<std::string> files(const std::string& sound) const;
    double seconds(const std::string& sound, int index);
    double any_seconds(const std::string& sound, int index);
    Bytes bytes(const std::string& sound, int index) const;

    void read_ahead(const std::vector<std::string>& names);
    void prepare(const std::string& sound, int index = -1);
    bool settled() const;
    std::size_t late() const { return late_; }

    std::string attr(const std::string& sound, const std::string& name) const {
        const std::string* v = token(sound, name, 0);
        return v ? *v : std::string();
    }

    std::size_t sounds() const { return defs_.size(); }
    std::size_t lookups() const { return lookups_; }
    std::size_t found() const { return found_; }

  private:
    struct Def {
        std::string parent;
        std::vector<std::pair<std::string, std::string>> attrs;
        std::vector<std::pair<std::string, std::string>> tokens;
        std::vector<std::string> files;
        bool has_files = false;
    };
    struct Length {
        double ogg = 0.0, any = 0.0;
    };
    struct Held {
        std::shared_ptr<const Bytes> bytes;
        std::uint64_t used = 0;
    };
    struct Job {
        std::string file;
        bool keep = false;
    };
    std::string file_of(const std::string& sound, int index) const;
    std::shared_ptr<const Bytes> read(const std::string& file, bool keep) const;
    Length file_length(const std::string& file) const;
    Length length(const std::string& sound, int index);
    void work();

    Read read_;
    std::vector<std::string> roots_;
    std::unordered_map<std::string, Def> defs_;
    mutable std::mutex mtx_;
    mutable std::condition_variable changed_;
    mutable std::map<std::string, Length> lengths_;
    mutable std::map<std::string, Held> held_;
    mutable std::map<std::string, int> reading_;
    mutable std::size_t held_bytes_ = 0;
    mutable std::uint64_t clock_ = 0;
    std::deque<Job> jobs_;
    std::thread worker_;
    bool ahead_ = false, busy_ = false, over_ = false;
    std::size_t late_ = 0;
    std::size_t lookups_ = 0;
    std::size_t found_ = 0;
    const std::string* token(const std::string& id, const std::string& name, int depth) const;
};

}
