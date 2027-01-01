#pragma once

#include <string>

#include "omc/campaign/bank_files.hpp"

namespace omc::campaign {

enum class BankMend { None, Restored, Lost };

bool bank_whole(const std::string& text);
bool keep_good_banks(const std::string& dir, const BankFiles& files);
BankMend mend_banks(const std::string& dir);
void drop_good_banks(const std::string& dir);

}
