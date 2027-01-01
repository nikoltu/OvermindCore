#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace omc::core {
struct XmlNode;
}

namespace omc::campaign {

enum class TalkSkip { Recorded = 0, Whole = 1, Line = 2 };

struct ConversationIndex {
    std::string id;
    std::string name;
    std::string image_path;
    std::string movie_path;
    std::string attach_point;
    std::string color;
    int image_edge = 0;
    std::vector<std::pair<std::string, std::string>> text;
    std::vector<std::pair<std::string, double>> value;
    std::vector<std::pair<std::string, std::string>> upgrade;
    std::vector<std::pair<std::string, std::string>> model;
    struct AbilCmd {
        std::string id;
        std::string abil;
        int cmd = 0;
    };
    std::vector<AbilCmd> abilcmd;
    bool removed = false;
};

struct ConversationStateDef {
    std::string id;
    std::vector<ConversationIndex> indices;
};

class ConversationStates {
  public:
    void add_catalog(const core::XmlNode& root);
    void add_catalog_xml(const std::vector<std::uint8_t>& xml);

    const ConversationStateDef* state(const std::string& id) const;
    const ConversationIndex* index(const std::string& state_index) const;
    std::size_t index_count(const std::string& state_id) const;
    std::string index_key(const std::string& state_id, int i) const;

    int mission_reward(const std::vector<std::string>& words) const;

    std::size_t raw_states() const { return raw_.size(); }

  private:
    struct Raw {
        std::string parent;
        std::vector<core::XmlNode> nodes;
    };
    std::map<std::string, Raw> raw_;
    mutable std::unordered_map<std::string, ConversationStateDef> resolved_;
    const ConversationStateDef* resolve(const std::string& id, int depth) const;
};

}
