#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "omc/data/catalog.hpp"
#include "omc/data/production.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {

struct FormsState {
    std::set<std::uint32_t> given, told, depots;
    std::map<std::uint32_t, std::string> home;
    bool empty() const { return given.empty() && told.empty() && depots.empty() && home.empty(); }
};

class ComputerForms {
public:
    using Body = std::function<std::optional<sim::Unit>(std::uint32_t unit, const std::string& ability, const std::string& type)>;
    using Depot = std::function<bool(std::uint32_t unit, bool down)>;
    using Change = std::function<bool(std::uint32_t unit, const std::string& ability)>;

    ComputerForms() = default;
    ComputerForms(const ComputerForms&) = default;
    ComputerForms& operator=(const ComputerForms& saved) {
        state_ = saved.state_;
        return *this;
    }
    static bool off();
    void set_body(Body f) { body_ = std::move(f); }
    void set_depot(Depot f) { depot_ = std::move(f); }
    FormsState& state() { return state_; }
    const FormsState& state() const { return state_; }
    void script_ordered(const data::Catalog* cat, std::uint32_t unit, const std::string& ability);
    void step(sim::World& world, const data::Catalog& cat, std::int64_t now,
              const std::function<bool(const sim::Unit&)>& ours, const Change& change);

private:
    struct Form {
        std::string ability, type;
    };
    const std::vector<Form>& forms(const data::Catalog& cat, const std::string& type);
    bool change_form(sim::World& world, const data::Catalog& cat, std::uint32_t id, const Change& change);
    void change_depot(sim::World& world, const data::Catalog& cat, std::uint32_t id);

    FormsState state_;
    Body body_;
    Depot depot_;
    const data::Catalog* read_ = nullptr;
    data::Production production_;
    std::map<std::string, std::vector<Form>> forms_;
};

}
