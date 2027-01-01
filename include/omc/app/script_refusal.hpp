#pragma once
#include <string>

#include "omc/campaign/order_refusals.hpp"

namespace omc::app {

class MeleeGame;

std::string script_refusal(const MeleeGame& g, const campaign::OrderRefusals::Asked& a);

}
