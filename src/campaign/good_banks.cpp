#include "omc/campaign/good_banks.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>
#include <vector>

#include "omc/campaign/mission_script.hpp"
#include "omc/campaign/reward_note.hpp"
#include "omc/platform/file.hpp"

namespace omc::campaign {

namespace {

constexpr const char* kHead = "banks 1";
constexpr const char* kTail = "end";

std::filesystem::path good_path(const std::string& dir) { return platform::u8path(dir + "/CampaignGood.txt"); }

bool line(const std::string& from, std::size_t& at, std::string& out) {
    const std::size_t end = from.find('\n', at);
    if (end == std::string::npos) return false;
    out = from.substr(at, end - at);
    at = end + 1;
    return true;
}

bool sized(const std::string& from, std::size_t& at, std::string& out) {
    std::string digits;
    if (!line(from, at, digits) || digits.empty() || digits.size() > 9 || digits.find_first_not_of("0123456789") != std::string::npos) return false;
    const std::size_t n = std::stoul(digits);
    if (n >= from.size() - at || from[at + n] != '\n') return false;
    out = from.substr(at, n);
    at += n + 1;
    return true;
}

bool read_good_banks(const std::string& dir, BankFiles& out) {
    std::ifstream in(good_path(dir), std::ios::binary);
    if (!in) return false;
    const std::string body((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::size_t at = 0;
    std::string word;
    if (!line(body, at, word) || word != kHead) return false;
    while (line(body, at, word) && word == "bank") {
        BankFile b;
        if (!sized(body, at, b.file) || !sized(body, at, b.text) || !bank_name_allowed(b.file) || !bank_whole(b.text)) return false;
        out.push_back(std::move(b));
    }
    return word == kTail && at == body.size();
}

}

static bool mend_from_note(const std::string& dir, const BankFiles& now) {
    RewardNote note;
    if (!read_reward_note(dir, note)) return false;
    std::vector<const RewardNote::Bank*> torn;
    for (const BankFile& b : now) {
        const auto known = std::find_if(note.banks.begin(), note.banks.end(), [&](const RewardNote::Bank& n) { return n.file == b.file; });
        const bool whole = bank_whole(b.text);
        if (known == note.banks.end() || !known->had || !bank_whole(known->before)) {
            if (!whole) return false;
        } else if (!whole) {
            torn.push_back(&*known);
        } else if (b.text != known->before) {
            return false;
        }
    }
    return std::all_of(torn.begin(), torn.end(), [&](const RewardNote::Bank* b) { return write_bank_file(dir, b->file, b->before); });
}

bool bank_whole(const std::string& text) {
    BankStore probe;
    return probe.from_xml(text);
}

bool keep_good_banks(const std::string& dir, const BankFiles& files) {
    if (dir.empty() || native_switch("OMC_BANK_MEND_OLD")) return false;
    std::string body = std::string(kHead) + "\n";
    for (const BankFile& b : files) {
        if (!bank_whole(b.text)) return false;
        body += "bank\n" + std::to_string(b.file.size()) + "\n" + b.file + "\n" + std::to_string(b.text.size()) + "\n" + b.text + "\n";
    }
    return platform::replace_file(good_path(dir), body + kTail + "\n");
}

BankMend mend_banks(const std::string& dir) {
    if (dir.empty() || native_switch("OMC_BANK_MEND_OLD")) return BankMend::None;
    const BankFiles now = read_bank_files(dir);
    if (std::all_of(now.begin(), now.end(), [](const BankFile& b) { return bank_whole(b.text); })) return BankMend::None;
    if (mend_from_note(dir, now)) return BankMend::Restored;
    BankFiles good;
    if (!read_good_banks(dir, good) || good.empty()) return BankMend::Lost;
    bool ok = true;
    for (const BankFile& b : good) {
        const BankFile* there = find_bank_file(now, b.file);
        if (there && there->text == b.text) continue;
        if (there && bank_whole(there->text)) ok = keep_newer_bank(dir, b.file, {}) && ok;
        ok = write_bank_file(dir, b.file, b.text) && ok;
    }
    for (const BankFile& b : now)
        if (!find_bank_file(good, b.file)) ok = delete_bank_file(dir, b.file) && ok;
    return ok ? BankMend::Restored : BankMend::Lost;
}

void drop_good_banks(const std::string& dir) {
    std::error_code ec;
    if (!dir.empty()) std::filesystem::remove(good_path(dir), ec);
}

}
