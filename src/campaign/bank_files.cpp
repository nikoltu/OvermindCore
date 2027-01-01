#include "omc/campaign/bank_files.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>

#include "omc/campaign/mission_script.hpp"
#include "omc/platform/file.hpp"

namespace omc::campaign {

namespace {

namespace fs = std::filesystem;

constexpr const char* kBankSuffix = ".bank";
constexpr const char* kRoomPrefix = "room_";

std::string upper_ascii(std::string s) {
    for (char& c : s)
        if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
    return s;
}

bool device_name(const std::string& name) {
    std::string stem = upper_ascii(name.substr(0, name.find('.')));
    while (!stem.empty() && stem.back() == ' ') stem.pop_back();
    while (!stem.empty() && stem.front() == ' ') stem.erase(stem.begin());
    for (const char* k : {"CON", "PRN", "AUX", "NUL", "CONIN$", "CONOUT$", "CLOCK$"})
        if (stem == k) return true;
    const std::string port = stem.substr(0, 3), digit = stem.size() > 3 ? stem.substr(3) : std::string();
    if (port != "COM" && port != "LPT") return false;
    if (digit.size() == 1) return digit[0] >= '0' && digit[0] <= '9';
    return digit == "\xC2\xB9" || digit == "\xC2\xB2" || digit == "\xC2\xB3";
}

bool read_whole(const fs::path& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return !f.bad();
}

}

bool bank_files_old() {
    const char* e = std::getenv("OMC_BANK_FILES_OLD");
    return e && *e && *e != '0';
}

bool bank_name_allowed(const std::string& name) {
    if (name.empty() || name.size() > 200) return false;
    if (name.find_first_not_of(". ") == std::string::npos) return false;
    for (char ch : name) {
        const auto c = static_cast<unsigned char>(ch);
        if (c < 0x20 || c == 0x7f || ch == '/' || ch == '\\' || ch == ':' || ch == '*' || ch == '?' || ch == '"' || ch == '<' ||
            ch == '>' || ch == '|')
            return false;
    }
    return !device_name(name);
}

std::string bank_file_name(const std::string& name, int player) { return std::to_string(player) + "_" + name + kBankSuffix; }

BankFiles read_bank_files(const std::string& dir) {
    BankFiles out;
    if (dir.empty()) return out;
    std::error_code ec;
    fs::directory_iterator it(platform::u8path(dir), ec);
    for (; !ec && it != fs::directory_iterator(); it.increment(ec)) {
        std::error_code type;
        if (!it->is_regular_file(type) || type || it->path().extension() != kBankSuffix) continue;
        BankFile b;
        b.file = platform::u8string(it->path().filename());
        if (read_whole(it->path(), b.text)) out.push_back(std::move(b));
    }
    std::sort(out.begin(), out.end(), [](const BankFile& a, const BankFile& b) { return a.file < b.file; });
    return out;
}

const BankFile* find_bank_file(const BankFiles& files, const std::string& file) {
    for (const BankFile& b : files)
        if (b.file == file) return &b;
    const std::string want = upper_ascii(file);
    for (const BankFile& b : files)
        if (upper_ascii(b.file) == want) return &b;
    return nullptr;
}

bool keep_newer_bank(const std::string& dir, const std::string& file, const std::vector<std::string>& known) {
    const fs::path path = platform::u8path(dir + "/" + file);
    std::error_code ec;
    const bool there = fs::exists(path, ec);
    if (ec) return false;
    if (!there) return true;
    std::string now;
    if (!read_whole(path, now)) return false;
    if (std::find(known.begin(), known.end(), now) != known.end()) return true;
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char stamp[32];
    const std::string day(stamp, std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tm));
    const std::string head = file + ".", today = head + day + "-";
    std::vector<std::string> kept;
    for (fs::directory_iterator it(platform::u8path(dir), ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        const std::string name = platform::u8string(it->path().filename());
        if (name.size() == today.size() + 8 && name.compare(0, head.size(), head) == 0 && it->path().extension() == ".kept") kept.push_back(name);
    }
    std::sort(kept.begin(), kept.end());
    int number = 1;
    for (const std::string& k : kept)
        if (k.compare(0, today.size(), today) == 0) number = std::atoi(k.c_str() + today.size()) + 1;
    if (number > 999) return false;
    char tail[24];
    std::snprintf(tail, sizeof tail, "%03d.kept", number);
    if (!fs::copy_file(path, platform::u8path(dir + "/" + today + tail), ec) || ec) return false;
    for (std::size_t i = 0; i + kNewerBanksKept < kept.size() + 1; ++i) fs::remove(platform::u8path(dir + "/" + kept[i]), ec);
    return true;
}

bool write_bank_file(const std::string& dir, const std::string& file, const std::string& text) {
    const fs::path path = platform::u8path(dir + "/" + file);
    std::error_code ec;
    if (fs::is_regular_file(path, ec)) {
        std::string before;
        BankStore probe;
        if (!read_whole(path, before) || !probe.from_xml(before)) {
            fs::rename(path, platform::u8path(dir + "/" + file + ".bad"), ec);
            if (ec) return false;
        }
    }
    return platform::replace_file(path, text);
}

bool delete_bank_file(const std::string& dir, const std::string& file, const std::vector<std::string>& known) {
    const fs::path path = platform::u8path(dir + "/" + file);
    std::error_code ec;
    const fs::file_status found = fs::symlink_status(path, ec);
    if (found.type() == fs::file_type::not_found) return true;
    if (ec || found.type() != fs::file_type::regular || path.extension() != kBankSuffix) return false;
    return keep_newer_bank(dir, file, known) && fs::remove(path, ec) && !ec;
}

bool give_back_banks(const std::string& dir, const std::vector<WrittenBank>& written) {
    const BankFiles stored = read_bank_files(dir);
    bool ok = true;
    for (const WrittenBank& w : written) {
        const BankFile* there = find_bank_file(stored, w.file);
        if (there ? !w.has || there->text != w.text : w.has) continue;
        if (w.had == w.has && w.text == w.before) continue;
        if (w.had) ok = write_bank_file(dir, w.file, w.before) && ok;
        else ok = delete_bank_file(dir, w.file) && ok;
    }
    return ok;
}

std::string room_bank_name(const std::string& file) { return kRoomPrefix + file; }

void forget_room_banks(const std::string& dir) {
    for (const BankFile& b : read_bank_files(dir)) {
        std::error_code ec;
        if (b.file.rfind(kRoomPrefix, 0) == 0) fs::remove(platform::u8path(dir + "/" + b.file), ec);
    }
}

}
