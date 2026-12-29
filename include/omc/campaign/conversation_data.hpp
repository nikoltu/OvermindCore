#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "omc/campaign/conversation_player.hpp"
#include "omc/core/xml.hpp"

namespace omc::campaign {

inline constexpr const char* kConversationEndTarget = "!end";

class ConversationDefs {
  public:
    void add_catalog_xml(const std::vector<std::uint8_t>& xml);
    bool build(const std::string& id, ConversationNode& out) const;
    std::size_t size() const { return raw_.size(); }

  private:
    std::map<std::string, core::XmlNode> raw_;
};

}
