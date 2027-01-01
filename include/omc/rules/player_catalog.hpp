#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <string>

namespace omc::data {
class Catalog;
class UpgradeCatalog;
}
namespace omc::sim {
class World;
}

namespace omc::app {

bool catalog_view_old();
bool catalog_view_acts(const data::Catalog& cat, const std::string& catalog, const std::string& entry, const std::string& path);

class PlayerCatalogs {
public:
    PlayerCatalogs();
    ~PlayerCatalogs();
    PlayerCatalogs(const PlayerCatalogs& o);
    PlayerCatalogs& operator=(const PlayerCatalogs& o);
    std::shared_ptr<const data::Catalog> of(const data::Catalog* cat, const sim::World& world, std::int32_t player);
    void set_upgrades(const data::UpgradeCatalog* up) { upgrades_ = up; }

private:
    struct View;
    const data::UpgradeCatalog* upgrades_ = nullptr;
    std::map<std::int32_t, std::unique_ptr<View>> views_;
};

class PlayerCatalogScope {
public:
    PlayerCatalogScope(PlayerCatalogs& views, const data::Catalog*& slot, const sim::World& world, std::int32_t player)
        : slot_(slot), was_(slot) {
        held_ = views.of(slot_, world, player);
        slot_ = held_.get();
    }
    ~PlayerCatalogScope() { slot_ = was_; }
    PlayerCatalogScope(const PlayerCatalogScope&) = delete;
    PlayerCatalogScope& operator=(const PlayerCatalogScope&) = delete;

private:
    const data::Catalog*& slot_;
    const data::Catalog* was_;
    std::shared_ptr<const data::Catalog> held_;
};

}
