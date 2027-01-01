#pragma once

#include <iosfwd>
#include <set>
#include <string>
#include <vector>

namespace omc::app::plan {

struct Which {
    std::string type;
    int player = -1;
    int unit = 0;
};

struct Where {
    enum class Kind { None, Home, Point, Region, Spot, Units };
    Kind kind = Kind::None;
    int id = 0;
    double x = 0, y = 0;
    double radius = 0;
    Which units;
};

struct Goal {
    Which which;
    Where at;
    std::string text;
};

struct When {
    enum class Kind { None, Time, Army, Count, Gone, Minerals, Gas };
    Kind kind = Kind::None;
    double amount = 0;
    Goal goal;
};

enum class Verb { Go, Walk, Hold, Wait, Destroy, Hunt, Collect, Escort, Order, Press, Mine, Train, Build, Supply, Fill, Repair, Rest, Cast, Scenes, Answer };

struct Line {
    Verb verb = Verb::Wait;
    std::string text;
    int number = 0;
    Goal goal;
    Where at;
    std::set<std::string> with;
    std::string ability;
    int command = 0;
    std::string side;
    double amount = -1, range = 0, limit = 0;
    When until;
    bool duty() const { return verb >= Verb::Mine; }
};

struct Plan {
    std::string mission;
    std::vector<Line> lines;
};

struct Reading {
    std::vector<Plan> plans;
    std::vector<std::string> errors;
    const Plan* find(const std::string& mission) const;
};

bool read_goal(const std::string& word, Goal& out);
bool read_where(const std::string& word, Where& out);
Reading read(std::istream& in);

}
