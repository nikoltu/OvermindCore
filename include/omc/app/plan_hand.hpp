#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "omc/app/plan.hpp"
#include "omc/data/production.hpp"
#include "omc/formats/map_archive.hpp"
#include "omc/session/replay.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {
class MissionScript;
}

namespace omc::app {

class MeleeGame;

bool take_hand_order(MeleeGame& game, const MissionInput& in);
int plan_level();
bool plan_over();

class PlanHand {
public:
    static std::shared_ptr<PlanHand> open(MeleeGame& game, campaign::MissionScript& script, const formats::PlacedObjects& objects,
                                          const std::string& mission);
    static void join(MeleeGame& game, campaign::MissionScript& script, const formats::PlacedObjects& objects, const std::string& map_path,
                     std::weak_ptr<void> match);
    PlanHand(MeleeGame& game, campaign::MissionScript& script, const formats::PlacedObjects& objects, plan::Plan plan);

    void tick();
    std::size_t at() const { return at_; }
    bool done() const { return at_ >= plan_.lines.size(); }
    int check() const;

private:
    struct Spot {
        double x = 0, y = 0;
    };
    using Ids = std::vector<std::uint32_t>;

    const sim::Unit& unit(std::uint32_t id) const;
    static Spot spot(const sim::Unit& u) { return {u.x.to_double(), u.y.to_double()}; }
    double away(std::uint32_t id, Spot p) const;
    bool enemy(const sim::Unit& u) const;
    bool armed_near(Spot p, double reach) const;
    bool hittable(const sim::Unit& u) const;
    bool is(const sim::Unit& u, const plan::Which& w) const;
    std::optional<Spot> place(const plan::Where& w) const;
    Ids find(const plan::Goal& g) const;
    bool holds(const plan::When& w) const;
    void look();
    void find_home();
    Spot middle(const Ids& ids) const;
    Ids army_for(const plan::Line& line) const;

    void send(std::uint32_t id, const std::string& what, int command, std::uint32_t target, std::optional<Spot> at);
    bool order(std::uint32_t id, const std::string& what, int command, std::uint32_t target, std::optional<Spot> at);
    void move(std::uint32_t id, Spot p, bool fight, double slack = 0.6);
    void attack(std::uint32_t id, std::uint32_t target, bool only);

    void duties();
    bool duty(const plan::Line& line);
    void mine(const plan::Line& line);
    bool train(const plan::Line& line);
    bool build(const plan::Line& line, bool wanted);
    bool warp(const plan::Line& line, const data::ProductInfo& how, std::uint32_t gate);
    bool addon(const plan::Line& line, std::int32_t kind);
    bool place_building(const plan::Line& line, const data::ProductInfo& how, std::uint32_t worker);
    std::vector<Spot> sites(const plan::Where& at, const sim::Unit& proto) const;
    void fill(const plan::Line& line);
    void repair(const plan::Line& line);
    void cast(const plan::Line& line);

    void step();
    bool act(const plan::Line& line);
    bool go(const plan::Line& line, const Ids& army);
    void hold(Spot p, const Ids& army, double reach, double ring = 0);
    bool destroy(const plan::Line& line, const Ids& army, bool only);
    bool collect(const plan::Line& line, const Ids& army);
    void escort(const plan::Line& line, const Ids& army);
    bool give(const plan::Line& line);
    std::vector<std::int32_t> buttons() const;
    std::int32_t button(const std::string& name, std::string& why) const;
    bool press(std::int32_t item);
    void answer();
    bool rests(const Ids& army);
    bool stuck(double left, bool busy);
    void next(const char* why);
    void skip_duty(const plan::Line& line);
    void mark();
    void resume();
    std::string state() const;
    void recall(const std::string& kept);
    std::string troubles(const plan::Line* line) const;
    std::vector<std::string> missing(const plan::Line& line) const;
    std::string why_not(const plan::Line& line) const;
    std::string waits_for(const plan::Line& line) const;
    void watch_stall(const plan::Line& line);
    void stall(const plan::Line& line) const;
    void say(const std::string& what) const;

    MeleeGame& game_;
    campaign::MissionScript& script_;
    const formats::PlacedObjects& objects_;
    plan::Plan plan_;
    data::Production production_;
    Ids army_, workers_, buildings_;
    std::set<std::uint32_t> taken_;
    std::vector<plan::Line> duties_;
    std::map<std::string, std::pair<std::uint32_t, int>> building_;
    std::set<std::uint32_t> given_up_;
    std::optional<Spot> home_;
    std::string answer_ = "yes";
    std::int32_t answered_ = 0;
    std::size_t at_ = 0;
    int home_known_ = 0;
    std::string stall_key_;
    int stall_since_ = 0;
    int next_look_ = 0, begun_ = 0, moved_ = 0, told_ = 0, rest_since_ = -1, looks_ = 0;
    double best_ = 0;
    double rest_ = 0;
    bool crowded_ = false, scenes_ = true, started_ = false, over_ = false, joined_ = false;
};

}
