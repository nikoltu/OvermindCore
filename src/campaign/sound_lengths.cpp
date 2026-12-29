#include "omc/campaign/sound_lengths.hpp"

#include <cstdlib>
#include <exception>

#include "omc/audio/vorbis.hpp"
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

SoundLengths::SoundLengths(const casc::Storage& store, std::vector<std::string> asset_roots)
    : store_(store), roots_(std::move(asset_roots)) {}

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
    cache_.clear();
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

std::vector<std::uint8_t> SoundLengths::bytes(const std::string& sound, int index) const {
    const std::vector<std::string> fs = files(sound);
    if (fs.empty()) return {};
    const std::string& f = fs[index >= 0 && std::size_t(index) < fs.size() ? std::size_t(index) : 0];
    for (const std::string& r : roots_)
        for (const char* sub : {"/enus.sc2assets/", "/base.sc2assets/"}) {
            try {
                std::vector<std::uint8_t> out = store_.read_by_name(r + sub + f);
                if (!out.empty()) return out;
            } catch (const std::exception&) {
            }
        }
    return {};
}

double SoundLengths::seconds(const std::string& sound, int index) {
    ++lookups_;
    const std::string key = sound + "#" + std::to_string(index);
    auto c = cache_.find(key);
    if (c != cache_.end()) {
        if (c->second > 0) ++found_;
        return c->second;
    }
    const std::vector<std::string> fs = files(sound);
    double len = 0.0;
    if (!fs.empty()) {
        const std::string& f = fs[index >= 0 && std::size_t(index) < fs.size() ? std::size_t(index) : 0];
        for (const std::string& r : roots_) {
            for (const char* sub : {"/enus.sc2assets/", "/base.sc2assets/"}) {
                try {
                    len = ogg_seconds(store_.read_by_name(r + sub + f));
                } catch (const std::exception&) {
                    len = 0.0;
                }
                if (len > 0) break;
            }
            if (len > 0) break;
        }
    }
    cache_[key] = len;
    if (len > 0) ++found_;
    return len;
}

}
