#include "omc/app/portrait_catalog.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <map>
#include <memory>

#include "omc/app/menu_ahead.hpp"
#include "omc/casc/storage.hpp"
#include "omc/data/catalog.hpp"
#include "omc/platform/memory_size.hpp"

namespace omc::app {

namespace {

bool id_ok(const std::string& id) {
    if (id.empty() || id.size() > 48) return false;
    for (char c : id)
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
    return true;
}

std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

std::string words(const std::string& id) {
    std::string out;
    for (std::size_t i = 0; i < id.size(); ++i) {
        const char c = id[i];
        if (c == '_') {
            out.push_back(' ');
            continue;
        }
        const bool up = c >= 'A' && c <= 'Z';
        const bool prev_low = i > 0 && ((id[i - 1] >= 'a' && id[i - 1] <= 'z') || (id[i - 1] >= '0' && id[i - 1] <= '9'));
        if (up && prev_low) out.push_back(' ');
        out.push_back(c);
    }
    return out;
}

std::string model_file(const data::Catalog& cat, const std::string& model_id) {
    const std::optional<std::string> path = cat.scalar("CModel", model_id, "Model");
    if (!path || path->empty()) return {};
    std::string rel = cat.expand_entry_tokens("CModel", model_id, *path);
    for (char& c : rel)
        if (c == '\\') c = '/';
    return rel;
}

struct Hero {
    const char* text_key;
    char race;
    const char* stills[3];
};
const Hero kHeroes[] = {
    {"Character/Name/Raynor", 'T', {"raynorcommanderportrait_static", "raynormarineportrait_static", nullptr}},
    {"Unit/Name/SMMarine01", 'T', {"tychusportrait_static", nullptr, nullptr}},
    {"Character/Name/Nova", 'T', {"novaportrait_static", "smx3_nova_portrait_static", nullptr}},
    {"Character/Name/Swann", 'T', {"swannportrait_static", nullptr, nullptr}},
    {"Character/Name/Horner", 'T', {"hornerportrait_static", nullptr, nullptr}},
    {"Character/Name/MiraHan", 'T', {"smx1_hanportrait_static", "hanportrait_static", nullptr}},
    {"Character/Name/BelshirScientist", 'T', {"stetmannportrait_static", "stetmann_portrait_static", nullptr}},
    {"Unit/Name/Tosh", 'T', {"toshportrait_static", nullptr, nullptr}},
    {"Unit/Name/SMCivilian", 'T', {"hansonportrait_static", nullptr, nullptr}},
    {"Unit/Name/SMArcturusMengsk", 'T', {"arcturusportrait_static", nullptr, nullptr}},
    {"Character/Name/Valerian", 'T', {"valerianportrait_static", "sm_valeriant1portrait_static", nullptr}},
    {"Character/Name/GeneralWarfield", 'T', {"warfieldportrait_static", nullptr, nullptr}},
    {"Reward/Name/Kerrigan_70_Portrait_Ghost_Kerrigan", 'T', {"kerriganghostportrait_static", nullptr, nullptr}},
    {"Character/Name/Kerrigan", 'Z', {"kerriganportrait_static", "smx1_kerriganinfestedportrait_static", nullptr}},
    {"Character/Name/Zagara", 'Z', {"smx1_zagaraportrait_static", "zagaraportrait_static", nullptr}},
    {"Unit/Name/Dehaka", 'Z', {"dehakaportrait_static", nullptr, nullptr}},
    {"Character/Name/Abathur", 'Z', {"smx1_evolutionmasterportrait_static", "smx1_evolutionmaster_static", "evolutionmasterportrait_static"}},
    {"Character/Name/Stukov", 'Z', {"smx1_infestedstukovportrait_static", nullptr, nullptr}},
    {"Unit/Name/Overmind", 'Z', {"overmindportrait_static", nullptr, nullptr}},
    {"Character/Name/Zeratul", 'P', {"zeratulportrait_static", nullptr, nullptr}},
    {"Character/Name/Artanis", 'P', {"artanisportrait_static", "artanisex2portrait_static", nullptr}},
    {"Character/Name/Karax", 'P', {"karaxportrait_static", "karaxex2portrait_static", nullptr}},
    {"Character/Name/ProtossAI", 'P', {"fenixportrait_static", nullptr, nullptr}},
    {"Character/Name/Vorazun", 'P', {"vorazunportrait_static", "vorazunex2portrait_static", nullptr}},
    {"Character/Name/Alarak", 'P', {"alarakportrait_static", nullptr, nullptr}},
    {"Character/Name/TassadarAnnouncer", 'P', {"tassadarportrait_static", nullptr, nullptr}},
    {"Character/Name/Selendis", 'P', {"selendisportrait_static", nullptr, nullptr}},
    {"Unit/Name/Urun", 'P', {"urunportrait_static", nullptr, nullptr}},
    {"Unit/Name/Mohandar", 'P', {"mohandarportrait_static", nullptr, nullptr}},
    {"Unit/Name/AmonEpilogue03Unit", 'N', {"amonportrait_static", nullptr, nullptr}},
    {"Reward/Name/VoidBrutal20_Portrait", 'N', {"ourosportrait_static", nullptr, nullptr}},
    {"Character/Name/Narud", 'N', {"narudportrait_static", "narudex1portrait_static", nullptr}},
};
const char* const kHeroTextFiles[] = {
    "campaigns/liberty.sc2campaign/enus.sc2data/LocalizedData/GameStrings.txt",
    "campaigns/swarm.sc2campaign/enus.sc2data/LocalizedData/GameStrings.txt",
    "campaigns/void.sc2campaign/enus.sc2data/LocalizedData/GameStrings.txt",
    "campaigns/libertystory.sc2campaign/enus.sc2data/LocalizedData/GameStrings.txt",
    "campaigns/swarmstory.sc2campaign/enus.sc2data/LocalizedData/GameStrings.txt",
    "campaigns/voidstory.sc2campaign/enus.sc2data/LocalizedData/GameStrings.txt",
};
std::string trimmed(const std::string& s) {
    std::size_t b = 0, e = s.size();
    while (b < e && (s[b] == ' ' || s[b] == '\t')) ++b;
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r')) --e;
    return s.substr(b, e - b);
}
data::StringTable read_hero_text(casc::Storage& store) {
    data::StringTable out;
    for (const char* f : kHeroTextFiles) {
        try {
            out.load(store.read_by_name(f));
        } catch (const std::exception&) {
        }
    }
    return out;
}
const char* const kHeroRoots[] = {
    "campaigns/liberty.sc2campaign/base.sc2assets/Assets/Textures/", "campaigns/swarm.sc2campaign/base.sc2assets/Assets/Textures/",
    "campaigns/void.sc2campaign/base.sc2assets/Assets/Textures/",    "mods/liberty.sc2mod/base.sc2assets/Assets/Textures/",
    "mods/swarm.sc2mod/base.sc2assets/Assets/Textures/",             "mods/void.sc2mod/base.sc2assets/Assets/Textures/",
    "mods/core.sc2mod/base.sc2assets/Assets/Textures/",
};

}

PortraitRef PortraitRef::parse(const std::string& s) {
    PortraitRef r;
    const std::size_t colon = s.find(':');
    if (colon == std::string::npos) return r;
    const std::string kind = s.substr(0, colon), id = s.substr(colon + 1);
    if (!id_ok(id)) return r;
    if (kind == "unit") r.kind = Kind::Unit;
    else if (kind == "hero") r.kind = Kind::Hero;
    else return r;
    r.id = id;
    return r;
}

std::string PortraitRef::format() const {
    if (kind == Kind::Unit && id_ok(id)) return "unit:" + id;
    if (kind == Kind::Hero && id_ok(id)) return "hero:" + id;
    return {};
}

const char* PortraitCatalog::worker_unit(Race r) { return r == Race::Protoss ? "Probe" : (r == Race::Zerg ? "Drone" : "SCV"); }

std::string PortraitCatalog::unit_portrait_model(const data::Catalog& cat, const std::string& unit_id) {
    if (unit_id.empty()) return {};
    std::optional<std::string> pm = cat.scalar("CActorUnit", unit_id, "PortraitModel");
    if (!pm || pm->empty()) pm = unit_id + "Portrait";
    for (std::size_t at; (at = pm->find("##unitName##")) != std::string::npos;) pm->replace(at, 12, unit_id);
    std::string id = *pm;
    if (!cat.find("CModel", id)) return {};
    for (int depth = 0; depth < 16; ++depth) {
        const data::Catalog::Entry* e = cat.find("CModel", id);
        if (!e || e->parent.empty()) break;
        bool own_model = false;
        for (const core::XmlNode& n : e->own)
            if (n.name == "Model") {
                own_model = true;
                break;
            }
        const data::Catalog::Entry* pe = cat.find("CModel", e->parent);
        if (own_model || !pe || pe->is_default) break;
        id = e->parent;
    }
    return id;
}

std::string PortraitCatalog::unit_texture(const data::Catalog& cat, const std::string& portrait_model_id) {
    if (portrait_model_id.empty() || !cat.find("CModel", portrait_model_id)) return {};
    const std::string file = model_file(cat, portrait_model_id);
    const std::string lf = lower(file);
    if (lf.find("assets/portraits/") == std::string::npos || lf.size() < 4 || lf.compare(lf.size() - 3, 3, ".m3") != 0) return {};
    if (lf.find("portraittransition") != std::string::npos) return {};
    const std::size_t slash = lf.find_last_of('/');
    return lf.substr(slash + 1, lf.size() - slash - 4) + "_static";
}

PortraitCatalog::PortraitCatalog() {
    constexpr std::uint64_t kSmall = 8000000000ull;
    const std::uint64_t memory = platform::memory_bytes();
    kept_limit_ = std::size_t(memory && memory < kSmall ? 16 : 32) << 20;
}

void PortraitCatalog::keep(const std::string& name, IconAtlas::Icon icon) {
    Kept& k = kept_[name];
    if (k.there) return;
    k.icon = std::move(icon);
    k.used = IconAtlas::frame();
    k.there = true;
    kept_bytes_ += k.icon.rgba.size();
}

void PortraitCatalog::trim(casc::Storage& store) {
    const auto drop = [this](Kept& k) {
        kept_bytes_ -= k.icon.rgba.size();
        k.icon = IconAtlas::Icon{};
        k.there = false;
    };
    if (store.opened_id() != opened_ || store.overlay_id() != overlay_) {
        opened_ = store.opened_id();
        overlay_ = store.overlay_id();
        for (auto& kv : kept_) drop(kv.second);
    }
    const std::uint64_t now = IconAtlas::frame();
    if (now == trimmed_at_) return;
    trimmed_at_ = now;
    if (kept_bytes_ <= kept_limit_) return;
    constexpr std::uint64_t kRests = 120;
    std::vector<Kept*> old;
    for (auto& kv : kept_)
        if (!kv.second.icon.rgba.empty() && kv.second.used + kRests <= now) old.push_back(&kv.second);
    std::stable_sort(old.begin(), old.end(), [](const Kept* a, const Kept* b) { return a->used < b->used; });
    for (Kept* k : old) {
        if (kept_bytes_ <= kept_limit_) return;
        drop(*k);
    }
}

const IconAtlas::Icon* PortraitCatalog::texture(casc::Storage& store, const std::string& name) {
    if (name.empty()) return nullptr;
    if (!ahead || window_whole_old()) {
        const IconAtlas::Icon& ic = atlas_.get(store, name);
        return ic.ok() ? &ic : nullptr;
    }
    trim(store);
    const auto read = [name](casc::Storage& from) { return IconAtlas(IconAtlas::Own{}).get(from, name); };
    Kept* k = &kept_[name];
    if (!k->there && ahead->on) {
        ahead->ask("picture|" + name, [this, name, read, &store, opened = opened_, overlay = overlay_](RetailGlue&) -> MenuAhead::Adopt {
            auto got = std::make_shared<IconAtlas::Icon>(read(store));
            return [this, name, got, opened, overlay] {
                if (opened == opened_ && overlay == overlay_) keep(name, std::move(*got));
            };
        });
        waits_ = true;
        return nullptr;
    }
    if (!k->there) keep(name, read(store));
    k->used = IconAtlas::frame();
    return k->icon.ok() ? &k->icon : nullptr;
}

IconAtlas::Size PortraitCatalog::measured(casc::Storage& store, const std::string& name) {
    static const bool old = std::getenv("OMC_PORTRAIT_SCAN_OLD") != nullptr;
    if (!old) return name.empty() ? IconAtlas::Size{} : atlas_.measure(store, name);
    const IconAtlas::Icon* ic = texture(store, name);
    return ic ? IconAtlas::Size{ic->w, ic->h} : IconAtlas::Size{};
}

const IconAtlas::Icon* PortraitCatalog::resolve(const data::Catalog& cat, casc::Storage& store, const PortraitRef& ref, Race race, std::string* key) {
    waits_ = false;
    if (ref.kind == PortraitRef::Kind::Unit) {
        const std::string t = held_on_ ? held_[ref.id] : unit_texture(cat, ref.id);
        if (const IconAtlas::Icon* ic = texture(store, t)) {
            if (key) *key = lower(t);
            return ic;
        }
        if (waits_) return nullptr;
    } else if (ref.kind == PortraitRef::Kind::Hero) {
        for (const char* root : kHeroRoots) {
            if (const IconAtlas::Icon* ic = texture(store, std::string(root) + ref.id + ".dds")) {
                if (key) *key = lower(ref.id);
                return ic;
            }
            if (waits_) return nullptr;
        }
    }
    const std::string t = held_on_ ? held_[worker_unit(race)] : unit_texture(cat, unit_portrait_model(cat, worker_unit(race)));
    if (key) *key = lower(t);
    return texture(store, t);
}

void PortraitCatalog::hold(const data::Catalog& cat, const PortraitRef& ref) {
    held_.clear();
    for (const Race race : {Race::Terran, Race::Zerg, Race::Protoss}) held_[worker_unit(race)] = unit_texture(cat, unit_portrait_model(cat, worker_unit(race)));
    if (ref.kind == PortraitRef::Kind::Unit) held_[ref.id] = unit_texture(cat, ref.id);
    held_on_ = true;
}

const IconAtlas::Icon* PortraitCatalog::image(const data::Catalog& cat, casc::Storage& store, const PortraitRef& ref, Race race) {
    return resolve(cat, store, ref, race, nullptr);
}

bool PortraitCatalog::framing_old() {
    static const bool old = std::getenv("OMC_PORTRAIT_FRAME_OLD") != nullptr;
    return old;
}

namespace {

struct FramingRow {
    const char* key;
    float cx, cy, side;
};

const FramingRow kFraming[] = {
#include "portrait_framing.inc"
    {nullptr, 0.0f, 0.0f, 0.0f},
};

}

PortraitCatalog::Framing PortraitCatalog::framing_for(const std::string& key, std::uint32_t w, std::uint32_t h) {
    for (const FramingRow* r = kFraming; r->key; ++r)
        if (key == r->key) return Framing{r->cx, r->cy, r->side};
    Framing f;
    f.side = 1.0f;
    f.cx = 0.5f;
    f.cy = h > 0 ? std::min(0.5f, 0.5f * float(w) / float(h)) : 0.5f;
    return f;
}

IconAtlas::Icon PortraitCatalog::crop_square(const IconAtlas::Icon& src, const Framing& f) {
    IconAtlas::Icon out;
    if (!src.ok()) return out;
    const int m = int(std::min(src.w, src.h));
    const int side = std::max(8, std::min(m, int(std::lround(f.side * float(m)))));
    int x0 = int(std::lround(f.cx * float(src.w))) - side / 2;
    int y0 = int(std::lround(f.cy * float(src.h))) - side / 2;
    x0 = std::max(0, std::min(int(src.w) - side, x0));
    y0 = std::max(0, std::min(int(src.h) - side, y0));
    out.w = std::uint32_t(side);
    out.h = std::uint32_t(side);
    out.rgba.resize(std::size_t(side) * std::size_t(side) * 4);
    for (int y = 0; y < side; ++y)
        std::copy_n(src.rgba.begin() + (std::size_t(y0 + y) * src.w + std::size_t(x0)) * 4, std::size_t(side) * 4, out.rgba.begin() + std::size_t(y) * std::size_t(side) * 4);
    return out;
}

const IconAtlas::Icon* PortraitCatalog::cropped(const std::string& key, const IconAtlas::Icon& src) {
    const Framing f = framing_for(key, src.w, src.h);
    static const bool old = std::getenv("OMC_ICON_SHARED_OLD") != nullptr;
    if (!old && src.w == src.h && std::lround(f.side * float(src.w)) >= long(src.w) && src.w >= 8) return &src;
    const IconAtlas::Icon& ic = atlas_.made("crop:" + key, [&] { return crop_square(src, f); });
    return ic.ok() ? &ic : &src;
}

const IconAtlas::Icon* PortraitCatalog::framed(const data::Catalog& cat, casc::Storage& store, const PortraitRef& ref, Race race, std::string* key_out) {
    std::string key;
    const IconAtlas::Icon* src = resolve(cat, store, ref, race, &key);
    if (key_out) *key_out = key;
    if (!src || framing_old()) return src;
    return cropped(key, *src);
}

const IconAtlas::Icon* PortraitCatalog::framed_texture(casc::Storage& store, const std::string& texture_name) {
    const IconAtlas::Icon* src = texture(store, texture_name);
    if (!src || framing_old()) return src;
    std::string key = lower(texture_name);
    const std::size_t slash = key.find_last_of('/');
    if (slash != std::string::npos) key = key.substr(slash + 1);
    if (key.size() > 4 && key.compare(key.size() - 4, 4, ".dds") == 0) key.resize(key.size() - 4);
    return cropped(key, *src);
}

const IconAtlas::Icon* PortraitCatalog::ai_avatar(casc::Storage& store) { return texture(store, "ai_avatar"); }

const IconAtlas::Icon* PortraitCatalog::race_mark(casc::Storage& store, LobbyRace race) {
    const char* word = race == LobbyRace::Protoss ? "protoss" : (race == LobbyRace::Zerg ? "zerg" : (race == LobbyRace::Random ? "random" : "terran"));
    return texture(store, std::string("sc2_ui_loadingscreen_playercard_raceindicator_") + word);
}

void PortraitCatalog::plan(const data::Catalog& cat) {
    planned_ = true;
    todo_.clear();
    struct Group {
        std::vector<std::string> units;
        std::string texture;
    };
    std::map<std::string, Group> by_model;
    std::vector<std::string> ids = cat.ids("CUnit");
    std::sort(ids.begin(), ids.end());
    for (const std::string& uid : ids) {
        const std::string model = unit_portrait_model(cat, uid);
        if (model.empty() || !id_ok(model)) continue;
        Group& g = by_model[model];
        if (g.units.empty()) g.texture = unit_texture(cat, model);
        g.units.push_back(uid);
    }
    for (const auto& kv : by_model) {
        const Group& g = kv.second;
        if (g.texture.empty()) continue;
        const std::string stem = g.texture.substr(0, g.texture.size() - 7);
        std::string lead;
        for (const std::string& u : g.units)
            if (lower(u) + "portrait" == stem) lead = u;
        if (lead.empty()) lead = *std::min_element(g.units.begin(), g.units.end(), [](const std::string& a, const std::string& b) {
            return a.size() != b.size() ? a.size() < b.size() : a < b;
        });
        Todo t;
        t.id = kv.first;
        t.name = words(lead);
        t.texture = g.texture;
        const std::string race = cat.scalar("CUnit", lead, "Race").value_or("");
        t.race = race == "Terr" ? 'T' : (race == "Prot" ? 'P' : (race == "Zerg" ? 'Z' : 'N'));
        todo_.push_back(std::move(t));
    }
    std::sort(todo_.begin(), todo_.end(), [](const Todo& a, const Todo& b) { return a.name < b.name; });
    int hero_no = 0;
    for (const Hero& h : kHeroes) {
        Todo t;
        t.hero = true;
        ++hero_no;
        const std::string* text = hero_text_.find(h.text_key);
        if (!text || trimmed(*text).empty()) text = cat.strings().find(h.text_key);
        t.name = text && !trimmed(*text).empty() ? trimmed(*text) : "Portrait " + std::to_string(hero_no);
        t.race = h.race;
        for (const char* s : h.stills) {
            if (!s) break;
            if (!t.id.empty()) t.id.push_back('|');
            t.id += s;
        }
        todo_.push_back(std::move(t));
    }
}

void PortraitCatalog::look(const Todo& t, const Measure& measure, Found& out) {
    const auto add = [&t](std::vector<Entry>& to, PortraitRef::Kind kind, const std::string& id, const std::string& texture, IconAtlas::Size size) {
        Entry e;
        e.ref.kind = kind;
        e.ref.id = id;
        e.name = t.name;
        e.race = t.race;
        e.texture = texture;
        e.w = size.w;
        e.h = size.h;
        to.push_back(std::move(e));
    };
    if (!t.hero) {
        if (const IconAtlas::Size size = measure(t.texture); size.ok()) add(out.units, PortraitRef::Kind::Unit, t.id, t.texture, size);
        return;
    }
    for (std::size_t start = 0; start <= t.id.size();) {
        std::size_t bar = t.id.find('|', start);
        if (bar == std::string::npos) bar = t.id.size();
        const std::string stem = t.id.substr(start, bar - start);
        start = bar + 1;
        for (const char* root : kHeroRoots) {
            const std::string path = std::string(root) + stem + ".dds";
            if (const IconAtlas::Size size = measure(path); size.ok()) {
                add(out.heroes, PortraitRef::Kind::Hero, stem, path, size);
                return;
            }
        }
    }
}

void PortraitCatalog::take(Found&& found, std::size_t count) {
    std::move(found.units.begin(), found.units.end(), std::back_inserter(units_));
    std::move(found.heroes.begin(), found.heroes.end(), std::back_inserter(heroes_));
    cursor_ += count;
    scan_done_ = cursor_ >= todo_.size();
}

void PortraitCatalog::ask_scan(const data::Catalog& cat, casc::Storage& store) {
    if (!planned_) {
        ahead->ask("portrait names", [this, &cat, &store](RetailGlue&) -> MenuAhead::Adopt {
            auto got = std::make_shared<data::StringTable>(read_hero_text(store));
            return [this, &cat, got] {
                if (planned_) return;
                hero_text_ = std::move(*got);
                plan(cat);
            };
        }, false);
        return;
    }
    constexpr std::size_t kAtOnce = 24;
    const std::size_t from = cursor_, count = std::min(kAtOnce, todo_.size() - cursor_);
    auto some = std::make_shared<std::vector<Todo>>(todo_.begin() + std::ptrdiff_t(from), todo_.begin() + std::ptrdiff_t(from + count));
    ahead->ask("portraits|" + std::to_string(from), [this, &store, from, count, some](RetailGlue&) -> MenuAhead::Adopt {
        IconAtlas own{IconAtlas::Own{}};
        auto found = std::make_shared<Found>();
        for (const Todo& t : *some) look(t, [&](const std::string& name) { return name.empty() ? IconAtlas::Size{} : own.measure(store, name); }, *found);
        return [this, from, count, found] {
            if (cursor_ == from) take(std::move(*found), count);
        };
    }, false);
}

bool PortraitCatalog::scan(const data::Catalog& cat, casc::Storage& store, int budget) {
    if (scan_done_) return true;
    if (ahead && ahead->on && !window_whole_old()) {
        ask_scan(cat, store);
        return false;
    }
    if (!planned_) {
        hero_text_ = read_hero_text(store);
        plan(cat);
    }
    const std::size_t count = std::min(todo_.size() - cursor_, std::size_t(std::max(0, budget)));
    Found found;
    for (std::size_t i = 0; i < count; ++i) look(todo_[cursor_ + i], [&](const std::string& name) { return measured(store, name); }, found);
    take(std::move(found), count);
    return scan_done_;
}

}
