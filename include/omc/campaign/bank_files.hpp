#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace omc::campaign {

struct BankStoreValue {
    enum class Type : std::uint8_t { Int, Fixed, Flag, String, Text, Point } type = Type::Int;
    std::int64_t i = 0;
    std::string s;
    double x = 0, y = 0;
};

struct BankStore {
    std::string name;
    int player = 0;
    bool exists = false;
    std::vector<std::pair<std::string, std::vector<std::pair<std::string, BankStoreValue>>>> sections;
    std::vector<std::pair<std::string, BankStoreValue>>* section(const std::string& n, bool create);
    BankStoreValue* value(const std::string& sec, const std::string& key, bool create);
    std::string to_xml() const;
    bool from_xml(const std::string& xml);
};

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
struct WrittenBank {
    std::string file;
    bool has = false, had = false;
    std::string text, before;
};
bool give_back_banks(const std::string& dir, const std::vector<WrittenBank>& written);
bool delete_bank_file(const std::string& dir, const std::string& file, const std::vector<std::string>& known = {});
std::string room_bank_name(const std::string& file);
void forget_room_banks(const std::string& dir);

}
