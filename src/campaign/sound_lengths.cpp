#include "omc/campaign/sound_lengths.hpp"

#include <algorithm>
#include <cstdlib>
#include <exception>

#include "omc/audio/mixer.hpp"
#include "omc/audio/vorbis.hpp"
#include "omc/campaign/mission_natives_state.hpp"
#include "omc/casc/storage.hpp"
#include "omc/core/xml.hpp"

namespace omc::campaign {

double ogg_seconds(const std::vector<std::uint8_t>& ogg) {
    if (ogg.size() < 64) return 0.0;
    std::uint32_t rate = 0;
    try {
        rate = audio::probe_ogg_vorbis(ogg).rate;
    } catch (const std::exception&) {
        return 0.0;
    }
    if (rate == 0) return 0.0;
    for (std::size_t i = ogg.size() - 27; i-- > 0;) {
        if (ogg[i] != 'O' || ogg[i + 1] != 'g' || ogg[i + 2] != 'g' || ogg[i + 3] != 'S') continue;
        std::uint64_t g = 0;
        for (int k = 7; k >= 0; --k) g = (g << 8) | ogg[i + 6 + std::size_t(k)];
        if (g == ~std::uint64_t(0)) continue;
        return double(g) / double(rate);
    }
    return 0.0;
}

static double wav_seconds(const std::vector<std::uint8_t>& bytes) {
    audio::WavData wav;
    try {
        if (audio::decode_wav(bytes, wav) && wav.rate) return double(wav.frames()) / double(wav.rate);
    } catch (const std::exception&) {
    }
    return 0.0;
}

SoundLengths::SoundLengths(const casc::Storage& store, std::vector<std::string> asset_roots)
    : SoundLengths([from = &store](const std::string& path) { return from->read_by_name(path); }, std::move(asset_roots)) {}

SoundLengths::SoundLengths(Read read, std::vector<std::string> asset_roots) : read_(std::move(read)), roots_(std::move(asset_roots)) {}

SoundLengths::~SoundLengths() {
    {
        std::lock_guard<std::mutex> lock(mtx_);
        over_ = true;
    }
    changed_.notify_all();
    if (worker_.joinable()) worker_.join();
}

void SoundLengths::add_catalog_xml(const std::vector<std::uint8_t>& xml) {
    const core::XmlNode root = core::xml_parse(xml);
    const core::XmlNode* cat = root.name == "Catalog" ? &root : nullptr;
    if (!cat)
        for (const core::XmlNode& c : root.children)
            if (c.name == "Catalog") cat = &c;
    if (!cat) return;
    for (const core::XmlNode& e : cat->children) {
        if (e.name != "CSound") continue;
        const std::string* id = e.attr("id");
        if (!id) continue;
        Def& d = defs_[*id];
        for (const auto& [k, v] : e.attrs) {
            if (k == "parent") d.parent = v;
            bool found = false;
            for (auto& kv : d.attrs)
                if (kv.first == k) {
                    kv.second = v;
                    found = true;
                }
            if (!found) d.attrs.emplace_back(k, v);
        }
        for (const core::XmlNode& f : e.children) {
            if (f.name == "?token") {
                const std::string* tid = f.attr("id");
                if (tid) d.tokens.emplace_back(*tid, f.attr_or("value", ""));
                continue;
            }
            if (f.name == "Category" || f.name == "LoopCount") {
                const std::string* value = f.attr("value");
                if (!value) continue;
                bool found = false;
                for (auto& kv : d.attrs)
                    if (kv.first == f.name) {
                        kv.second = *value;
                        found = true;
                    }
                if (!found) d.attrs.emplace_back(f.name, *value);
                continue;
            }
            if (f.name != "AssetArray") continue;
            std::string file;
            if (const std::string* a = f.attr("File")) file = *a;
            for (const core::XmlNode& c : f.children)
                if (c.name == "File")
                    if (const std::string* v = c.attr("value")) file = *v;
            const std::string* ix = f.attr("index");
            const std::string* rm = f.attr("removed");
            if (ix) {
                const std::size_t k = std::size_t(std::strtoul(ix->c_str(), nullptr, 10));
                if (k >= d.files.size()) d.files.resize(k + 1);
                d.files[k] = rm && *rm == "1" ? std::string() : file;
            } else if (!file.empty()) {
                d.files.push_back(file);
            }
            d.has_files = true;
        }
    }
    std::lock_guard<std::mutex> lock(mtx_);
    lengths_.clear();
}

const std::string* SoundLengths::token(const std::string& id, const std::string& name, int depth) const {
    auto it = defs_.find(id);
    if (it == defs_.end() || depth > 16) return nullptr;
    for (const auto& [k, v] : it->second.attrs)
        if (k == name) return &v;
    for (const auto& [k, v] : it->second.tokens)
        if (k == name && !v.empty()) return &v;
    if (it->second.parent.empty()) return nullptr;
    return token(it->second.parent, name, depth + 1);
}

std::vector<std::string> SoundLengths::files(const std::string& sound) const {
    std::vector<std::string> out;
    std::string cur = sound;
    for (int depth = 0; depth < 16 && !cur.empty(); ++depth) {
        auto it = defs_.find(cur);
        if (it == defs_.end()) break;
        if (it->second.has_files) {
            for (const std::string& f : it->second.files)
                if (!f.empty()) out.push_back(f);
            if (!out.empty()) break;
        }
        cur = it->second.parent;
    }
    for (std::string& f : out) {
        std::string r;
        for (std::size_t i = 0; i < f.size();) {
            if (f.compare(i, 2, "##") == 0) {
                const std::size_t end = f.find("##", i + 2);
                if (end != std::string::npos) {
                    const std::string name = f.substr(i + 2, end - i - 2);
                    if (name == "id") r += sound;
                    else if (const std::string* v = token(sound, name, 0)) r += *v;
                    i = end + 2;
                    continue;
                }
            }
            r.push_back(f[i] == '\\' ? '/' : f[i]);
            ++i;
        }
        f = r;
    }
    return out;
}

std::string SoundLengths::file_of(const std::string& sound, int index) const {
    const std::vector<std::string> all = files(sound);
    if (all.empty()) return {};
    return all[index >= 0 && std::size_t(index) < all.size() ? std::size_t(index) : 0];
}

std::shared_ptr<const SoundLengths::Bytes> SoundLengths::read(const std::string& file, bool keep) const {
    std::unique_lock<std::mutex> lock(mtx_);
    for (;;) {
        const auto have = held_.find(file);
        if (have != held_.end()) {
            have->second.used = ++clock_;
            return have->second.bytes;
        }
        const auto other = reading_.find(file);
        if (other == reading_.end()) break;
        ++other->second;
        changed_.wait(lock, [&] { return !reading_.count(file); });
    }
    reading_[file] = 0;
    lock.unlock();
    auto out = std::make_shared<Bytes>();
    Length known;
    for (const std::string& r : roots_) {
        for (const char* sub : {"/enus.sc2assets/", "/base.sc2assets/"}) {
            Bytes bytes;
            try {
                bytes = read_(r + sub + file);
            } catch (const std::exception&) {
            }
            const double seconds = ogg_seconds(bytes);
            if (bytes.empty() || (seconds <= 0.0 && !out->empty())) continue;
            *out = std::move(bytes);
            known.ogg = known.any = seconds;
            if (seconds > 0.0) break;
        }
        if (known.ogg > 0.0) break;
    }
    if (known.any <= 0.0 && !out->empty()) known.any = wav_seconds(*out);
    lock.lock();
    lengths_[file] = known;
    const auto mine = reading_.find(file);
    keep = ahead_ && (keep || mine->second > 0 || held_bytes_ + out->size() <= kHeldBytes / 2);
    reading_.erase(mine);
    if (keep) {
        held_[file] = {out, ++clock_};
        held_bytes_ += out->size();
        while (held_bytes_ > kHeldBytes && held_.size() > 1) {
            const auto oldest = std::min_element(held_.begin(), held_.end(), [](const auto& a, const auto& b) { return a.second.used < b.second.used; });
            held_bytes_ -= oldest->second.bytes->size();
            held_.erase(oldest);
        }
    }
    lock.unlock();
    changed_.notify_all();
    return out;
}

SoundLengths::Bytes SoundLengths::bytes(const std::string& sound, int index) const {
    const std::string file = file_of(sound, index);
    return file.empty() ? Bytes{} : *read(file, true);
}

SoundLengths::Length SoundLengths::file_length(const std::string& file) const {
    {
        std::lock_guard<std::mutex> lock(mtx_);
        const auto it = lengths_.find(file);
        if (it != lengths_.end()) return it->second;
    }
    read(file, true);
    std::lock_guard<std::mutex> lock(mtx_);
    return lengths_[file];
}

SoundLengths::Length SoundLengths::length(const std::string& sound, int index) {
    static const bool one = native_switch("OMC_SOUND_VARIANT_OLD");
    const std::vector<std::string> all = files(sound);
    if (all.empty()) return {};
    const std::size_t first = index >= 0 && std::size_t(index) < all.size() ? std::size_t(index) : 0;
    for (std::size_t k = 0; k < (one ? 1 : all.size()); ++k) {
        const std::string& file = all[(first + k) % all.size()];
        {
            std::lock_guard<std::mutex> lock(mtx_);
            if (ahead_ && !lengths_.count(file)) ++late_;
        }
        const Length l = file_length(file);
        if (l.any > 0.0) return l;
    }
    return {};
}

double SoundLengths::seconds(const std::string& sound, int index) {
    ++lookups_;
    const double s = length(sound, index).ogg;
    if (s > 0) ++found_;
    return s;
}

double SoundLengths::any_seconds(const std::string& sound, int index) { return length(sound, index).any; }

void SoundLengths::read_ahead(const std::vector<std::string>& names) {
    if (native_switch("OMC_SCRIPT_SOUND_AHEAD_OLD")) return;
    std::vector<std::string> all;
    for (const std::string& name : names)
        if (defs_.count(name))
            for (std::string& file : files(name)) all.push_back(std::move(file));
    std::lock_guard<std::mutex> lock(mtx_);
    ahead_ = true;
    for (std::string& file : all) jobs_.push_back({std::move(file), false});
    if (!worker_.joinable()) worker_ = std::thread([this] { work(); });
    changed_.notify_all();
}

void SoundLengths::prepare(const std::string& sound, int index) {
    {
        std::lock_guard<std::mutex> lock(mtx_);
        if (!ahead_) return;
    }
    std::vector<std::string> all = files(sound);
    if (index >= 0 && !all.empty()) all = {all[std::size_t(index) < all.size() ? std::size_t(index) : 0]};
    std::lock_guard<std::mutex> lock(mtx_);
    const auto far = std::find_if(jobs_.begin(), jobs_.end(), [](const Job& j) { return !j.keep; });
    std::vector<Job> add;
    for (std::string& file : all) add.push_back({std::move(file), true});
    jobs_.insert(far, add.begin(), add.end());
    changed_.notify_all();
}

bool SoundLengths::settled() const {
    std::lock_guard<std::mutex> lock(mtx_);
    return jobs_.empty() && !busy_;
}

void SoundLengths::work() {
    std::unique_lock<std::mutex> lock(mtx_);
    for (;;) {
        changed_.wait(lock, [this] { return over_ || !jobs_.empty(); });
        if (over_) return;
        const Job job = std::move(jobs_.front());
        jobs_.pop_front();
        if (job.keep ? held_.count(job.file) : lengths_.count(job.file)) continue;
        busy_ = true;
        lock.unlock();
        read(job.file, job.keep);
        lock.lock();
        busy_ = false;
    }
}

}
