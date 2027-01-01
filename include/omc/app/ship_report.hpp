#pragma once

#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <vector>

#include "omc/app/mission_overlay.hpp"
#include "omc/app/ship_wires.hpp"
#include "omc/render/input.hpp"

namespace omc::app {

class FrontEnd;

struct ShipReportOptions {
    std::vector<std::string> won;
    std::string ending = "EndCampaignMission";
    int difficulty = 2;
    int talk_seconds = 12;
    bool last_only = false;
    std::vector<std::string> stops;
    std::string from, keep;
    std::vector<ShipWire> wires;
    std::function<void(const std::string&)> say;
};

class ShipReport {
public:
    ShipReport(FrontEnd& fe, ShipReportOptions options) : fe_(fe), opt_(std::move(options)) {}

    std::string run();
    bool good() const { return problems_.empty(); }

    struct Press {
        std::uint32_t unit = 0;
        std::int32_t item = 0;
    };

private:
    struct Talk {
        std::string id;
        bool blocking = false;
        std::int64_t skip = 0;
        bool can_run = false;
        int played = 0;
        int lines = 0;
    };
    struct Outcome {
        std::vector<Talk> talks;
        std::vector<std::string> followed;
        std::vector<std::string> did;
        std::vector<std::string> missing;
        std::string room;
        std::string window;
        std::string camera, back;
        std::vector<std::string> shown;
        std::string why;
        MissionCopy at;
        bool looks() const { return !camera.empty() || !shown.empty(); }
        bool nothing() const { return talks.empty() && room.empty() && window.empty() && did.empty() && !looks(); }
    };

    struct Visit {
        std::string room, by, left_by;
        int from = 0, to = 0, open = 0;
        bool scene = true;
    };
    struct Entry {
        MissionCopy copy;
        std::vector<Visit> rooms;
    };

    bool frame(float ms = 100.0f);
    bool until(const std::function<bool()>& done, int most);
    bool settled();
    bool watch_ending();
    void click(const std::string& id);
    bool landed(const std::string& map);
    bool at_room() const;
    bool launch(const std::string& map, std::string& way);
    int planet_to(const std::string& map);
    bool win(std::string& why);
    void settle_ship();
    bool wanted(const std::string& after) const;
    void keep_stop(const std::string& after) const;
    bool take_stop(const std::string& after);
    std::string busy() const;
    MissionCopy again(const std::vector<std::uint8_t>& state, const sim::World& world, std::string* why = nullptr) const;
    Entry enter(const std::vector<std::uint8_t>& state, const sim::World& world, const Press* press, int most_ticks = 0) const;
    void walk_on(const std::vector<std::uint8_t>& state, const sim::World& world, const std::string& from, const std::string& to, const Press& press, std::set<std::string>& seen, std::string& out);
    bool bare(const campaign::MissionScript& s, const sim::World& world) const;
    bool campaign_ends(const std::string& map) const;
    std::string camera_of(const campaign::MissionScript& s) const;
    void look_back(Outcome& out, const std::string& camera, const std::vector<std::int32_t>& before) const;
    void push(campaign::MissionScript& s, const Press& press) const;
    Outcome follow(const std::vector<std::uint8_t>& state, const sim::World& world, const Press& press) const;
    void rooms(std::string& out);
    void room(const std::vector<std::uint8_t>& state, const sim::World& world, std::set<std::string>& seen, std::string& out);
    std::string mission_stem(const std::string& name);
    void note(ShipFact fact, const Outcome* o);
    std::string wires_json();
    std::string talk_json(const Talk& talk) const;
    std::string followed_json(const Outcome& o) const;
    void dead_click(const ShipFact& fact, const Outcome& o);
    void problem(const std::string& text);

    FrontEnd& fe_;
    ShipReportOptions opt_;
    render::InputState in_;
    std::vector<std::string> arrival_, windows_, passed_, ending_;
    std::string dead_clicks_, bare_, way_in_;
    std::vector<std::string> problems_;
    std::vector<ShipFact> facts_;
    std::string stop_, stop_won_;
    int player_ = 1;
};

}
