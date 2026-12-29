#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace omc::campaign {

struct BankFile {
    std::string file;
    std::string text;
};
using BankFiles = std::vector<BankFile>;

bool bank_files_old();
bool bank_name_allowed(const std::string& name);
std::string bank_file_name(const std::string& name, int player);
BankFiles read_bank_files(const std::string& dir);
const BankFile* find_bank_file(const BankFiles& files, const std::string& file);
inline constexpr std::size_t kNewerBanksKept = 5;
bool keep_newer_bank(const std::string& dir, const std::string& file, const std::vector<std::string>& known);
bool write_bank_file(const std::string& dir, const std::string& file, const std::string& text);
bool delete_bank_file(const std::string& dir, const std::string& file);

}
