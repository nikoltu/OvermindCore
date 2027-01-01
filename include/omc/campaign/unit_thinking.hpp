#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "omc/data/catalog.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {

inline constexpr const char* kThinkField = "TacticalAIThink";

class UnitThinking {
public:
    struct Cast {
        std::string ability;
        std::uint32_t target = sim::kNoTarget;
        bool at_point = false;
        double x = 0.0, y = 0.0;
    };
    using Chooser = std::function<bool(std::uint32_t unit, Cast& out)>;
    struct Ways {
        std::function<bool(const sim::Unit&)> ours;
        std::function<const std::string*(const sim::Unit&)> written;
        std::function<bool(const std::string& function, std::uint32_t unit, const std::vector<std::uint32_t>& near)> call;
        std::function<bool(std::uint32_t unit, const Cast&)> cast;
    };

    UnitThinking() = default;
    UnitThinking(const UnitThinking&) = default;
    UnitThinking& operator=(const UnitThinking&) { return *this; }
    static bool off();
    bool in_thought() const;
    void set_chooser(Chooser f) { chooser_ = std::move(f); }
    void step(sim::World& world, const data::Catalog& cat, std::int64_t now, const Ways& ways) const;

private:
    Chooser chooser_;
    mutable bool in_thought_ = false;
};

}
