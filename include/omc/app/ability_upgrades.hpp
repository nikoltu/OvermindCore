#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>

namespace omc::data {
class Catalog;
class UpgradeCatalog;
}

namespace omc::sim {
class World;
}

namespace omc::app {

class AbilityUpgrades {
public:
    struct Written {
        std::string writes;
        std::shared_ptr<const data::Catalog> catalog;
    };

    void set_upgrades(const data::UpgradeCatalog* upgrades) { upgrades_ = upgrades; }
    const data::UpgradeCatalog* upgrades() const { return upgrades_; }
    const Written* written(const data::Catalog& base, const sim::World& world, std::int32_t player, const std::string& ability,
                           bool flat = false) const;

private:
    struct Held {
        std::uint32_t level = 0;
        std::size_t size = 0;
        std::string last;
        Written now;
    };
    Written write(const data::Catalog& base, const sim::World& world, std::int32_t player, const std::string& ability, bool flat) const;

    const data::UpgradeCatalog* upgrades_ = nullptr;
    mutable std::unordered_map<std::string, Held> held_;
};

}
