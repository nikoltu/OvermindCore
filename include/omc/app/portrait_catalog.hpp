#pragma once
#include <string>
#include <vector>

#include "omc/app/melee_game.hpp"
#include "omc/session/race.hpp"
#include "omc/render/scene.hpp"
#include "omc/app/ui_icons.hpp"
#include "omc/data/strings.hpp"

namespace omc::casc {
class Storage;
}
namespace omc::data {
class Catalog;
}

namespace omc::app {

struct PortraitRef {
    enum class Kind { RaceDefault, Unit, Hero };
    Kind kind = Kind::RaceDefault;
    std::string id;
    static PortraitRef parse(const std::string& s);
    std::string format() const;
    bool operator==(const PortraitRef& o) const { return kind == o.kind && id == o.id; }
    bool operator!=(const PortraitRef& o) const { return !(*this == o); }
};

class PortraitCatalog {
public:
    struct Entry {
        PortraitRef ref;
        std::string name;
        char race = 'N';
        std::string texture;
        std::uint32_t w = 0, h = 0;
    };

    static const char* worker_unit(Race r);
    static std::string unit_portrait_model(const data::Catalog& cat, const std::string& unit_id);
    static std::string unit_texture(const data::Catalog& cat, const std::string& portrait_model_id);

    const IconAtlas::Icon* image(const data::Catalog& cat, casc::Storage& store, const PortraitRef& ref, Race race);
    struct Framing {
        float cx = 0.5f, cy = 0.5f, side = 1.0f;
    };
    static bool framing_old();
    static Framing framing_for(const std::string& key, std::uint32_t w, std::uint32_t h);
    static IconAtlas::Icon crop_square(const IconAtlas::Icon& src, const Framing& f);
    const IconAtlas::Icon* framed(const data::Catalog& cat, casc::Storage& store, const PortraitRef& ref, Race race, std::string* key = nullptr);
    const IconAtlas::Icon* framed_texture(casc::Storage& store, const std::string& texture);
    const IconAtlas::Icon* ai_avatar(casc::Storage& store);
    const IconAtlas::Icon* race_mark(casc::Storage& store, LobbyRace race);
    const IconAtlas::Icon* texture(casc::Storage& store, const std::string& name);

    bool scan(const data::Catalog& cat, casc::Storage& store, int budget);
    std::size_t picture_bytes() const { return atlas_.bytes(); }
    bool scanned() const { return scan_done_; }
    int scan_done() const { return int(cursor_); }
    int scan_total() const { return int(todo_.size()); }
    const std::vector<Entry>& units() const { return units_; }
    const std::vector<Entry>& heroes() const { return heroes_; }

private:
    struct Todo {
        bool hero = false;
        std::string id, name, texture;
        char race = 'N';
    };
    void plan(const data::Catalog& cat);
    const IconAtlas::Icon* cropped(const std::string& key, const IconAtlas::Icon& src);
    IconAtlas::Size measured(casc::Storage& store, const std::string& name);
    const IconAtlas::Icon* resolve(const data::Catalog& cat, casc::Storage& store, const PortraitRef& ref, Race race, std::string* key);
    IconAtlas atlas_;
    data::StringTable hero_text_;
    std::vector<Entry> units_, heroes_;
    std::vector<Todo> todo_;
    std::size_t cursor_ = 0;
    bool planned_ = false, scan_done_ = false;
};

}
