#pragma once

#include <string>
#include <utility>
#include <vector>

#include "omc/campaign/flow.hpp"

namespace omc::app {

struct CampaignFlow;

using BankTexts = std::vector<std::pair<std::string, std::string>>;

bool campaign_shelf_old();
std::string campaign_id(const BankTexts& banks);
std::string campaign_id_now();
std::string campaign_words(const std::string& id);
std::string campaign_trouble(const std::string& words);
bool put_campaign_aside(CampaignFlow& now, const campaign::CampaignFlow& flow);
bool bring_campaign(CampaignFlow& now, const campaign::CampaignFlow& flow, const BankTexts& banks);
void mend_campaign_change();

}
