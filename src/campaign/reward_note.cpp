#include "omc/campaign/reward_note.hpp"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>

#include "omc/campaign/bank_files.hpp"
#include "omc/platform/file.hpp"

namespace omc::campaign {

namespace {

constexpr const char* kHead = "reward 1\n";
constexpr const char* kTail = "end\n";

std::filesystem::path note_path(const std::string& dir) { return platform::u8path(dir + "/CampaignReward.txt"); }

void put(std::string& out, const std::string& text) { out += std::to_string(text.size()) + "\n" + text + "\n"; }

struct Reader {
    const std::string& from;
    std::size_t at = 0;
    bool ok = true;

    bool word(const std::string& text) {
        ok = ok && from.compare(at, text.size(), text) == 0;
        if (ok) at += text.size();
        return ok;
    }
    std::size_t number() {
        std::size_t n = 0, digits = 0;
        for (; at < from.size() && from[at] >= '0' && from[at] <= '9' && digits < 9; ++at, ++digits) n = n * 10 + std::size_t(from[at] - '0');
        ok = ok && digits > 0 && word("\n");
        return ok ? n : 0;
    }
    std::string text() {
        const std::size_t n = number();
        ok = ok && n <= from.size() - at;
        if (!ok) return {};
        std::string out = from.substr(at, n);
        at += n;
        word("\n");
        return out;
    }
};

}

bool write_reward_note(const std::string& dir, const RewardNote& note) {
    std::string body = kHead;
    put(body, note.room);
    body += std::to_string(note.banks.size()) + "\n";
    for (const RewardNote::Bank& b : note.banks) {
        body += std::to_string(int(b.had) + 2 * int(b.has) + 4 * int(b.keep)) + "\n";
        put(body, b.file);
        put(body, b.before);
        put(body, b.after);
    }
    return platform::replace_file(note_path(dir), body + kTail);
}

bool read_reward_note(const std::string& dir, RewardNote& note) {
    std::ifstream in(note_path(dir), std::ios::binary);
    if (!in) return false;
    const std::string body((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    Reader r{body};
    RewardNote out;
    r.word(kHead);
    out.room = r.text();
    const std::size_t count = r.number();
    for (std::size_t i = 0; i < count && r.ok; ++i) {
        RewardNote::Bank b;
        const std::size_t flags = r.number();
        b.had = (flags & 1) != 0;
        b.has = (flags & 2) != 0;
        b.keep = (flags & 4) != 0;
        b.file = r.text();
        b.before = r.text();
        b.after = r.text();
        r.ok = r.ok && bank_name_allowed(b.file);
        out.banks.push_back(std::move(b));
    }
    if (!r.word(kTail) || r.at != body.size()) return false;
    note = std::move(out);
    return true;
}

RewardPaid pay_reward_note(const std::string& dir, const RewardNote& note) {
    const BankFiles stored = read_bank_files(dir);
    const auto is = [](const BankFile* there, bool there_then, const std::string& text) { return there ? there_then && there->text == text : !there_then; };
    std::vector<const RewardNote::Bank*> open;
    for (const RewardNote::Bank& b : note.banks) {
        const BankFile* there = find_bank_file(stored, b.file);
        if (is(there, b.has, b.after)) continue;
        if (!is(there, b.had, b.before)) return RewardPaid::No;
        open.push_back(&b);
    }
    for (const RewardNote::Bank* b : open) {
        if (b->keep && b->has && !keep_newer_bank(dir, b->file, {})) return RewardPaid::Failed;
        if (!(b->has ? write_bank_file(dir, b->file, b->after) : delete_bank_file(dir, b->file))) return RewardPaid::Failed;
    }
    return RewardPaid::Yes;
}

void drop_reward_note(const std::string& dir) {
    std::error_code ec;
    if (!dir.empty()) std::filesystem::remove(note_path(dir), ec);
}

}
