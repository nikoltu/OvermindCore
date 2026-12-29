#include "omc/campaign/hub_progress.hpp"

#include <cerrno>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>
#include <vector>

#include "omc/campaign/bank_files.hpp"
#include "omc/core/sha256.hpp"
#include "omc/platform/file.hpp"

namespace omc::campaign {

namespace {

namespace fs = std::filesystem;

const std::string kMagic = "OMCSTORY";

std::string packed(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == '\\') out += "\\\\";
        else if (c == '\t') out += "\\t";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else out += c;
    }
    return out;
}

bool unpacked(const std::string& s, std::string& out) {
    out.clear();
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '\\') {
            out += s[i];
            continue;
        }
        if (++i == s.size()) return false;
        if (s[i] == '\\') out += '\\';
        else if (s[i] == 't') out += '\t';
        else if (s[i] == 'n') out += '\n';
        else if (s[i] == 'r') out += '\r';
        else return false;
    }
    return true;
}

bool whole(const std::string& s, std::int64_t& out) {
    if (s.empty() || !(s[0] == '-' || (s[0] >= '0' && s[0] <= '9'))) return false;
    errno = 0;
    char* end = nullptr;
    const long long v = std::strtoll(s.c_str(), &end, 10);
    if (errno || end != s.c_str() + s.size()) return false;
    out = v;
    return true;
}

std::string digest(const std::string& body) { return core::to_hex(core::sha256(body.data(), body.size())); }

std::vector<std::string> cut(const std::string& s, char by) {
    std::vector<std::string> out(1);
    for (char c : s) {
        if (c == by) out.emplace_back();
        else out.back() += c;
    }
    return out;
}

bool read_row(const std::vector<std::string>& f, HubState& s) {
    const std::string& k = f[0];
    const std::size_t n = f.size();
    const auto num = [&f](std::size_t i, std::int64_t lo, std::int64_t& v) { return whole(f[i], v) && v >= lo; };
    std::int64_t a = 0, b = 0, c = 0;
    if (k == "campaign" && n == 2) return s.campaign = f[1], true;
    if (k == "room" && n == 2) return s.room = f[1], true;
    if (k == "difficulty" && n == 2 && num(1, 0, a) && a <= 100) return s.difficulty = int(a), true;
    if (k == "next_run" && n == 2 && num(1, 1, a)) return s.next_run = std::uint64_t(a), true;
    if (k == "run" && n == 5 && num(1, 1, a) && num(3, 0, b) && b <= 100 && num(4, 0, c) && c <= 1)
        return s.run = HubRun{std::uint64_t(a), f[2], int(b), c != 0}, true;
    if (k == "mission" && n == 4 && num(2, 0, a) && a <= 100 && num(3, 0, b)) return s.missions.emplace(f[1], HubMissionRecord{int(a), b}).second;
    if (k == "balance" && n == 3 && num(2, 0, a)) return s.balance.emplace(f[1], a).second;
    if (k == "earned" && n == 3 && num(2, 0, a)) return s.earned.emplace(f[1], a).second;
    if (k == "value" && n == 3 && whole(f[2], a)) return s.values.emplace(f[1], a).second;
    if (k == "choice" && n == 3) return s.choices.emplace(f[1], f[2]).second;
    if (k == "owned" && n == 2) return s.owned.insert(f[1]).second;
    if (k == "paid" && n == 2) return s.paid.insert(f[1]).second;
    if (k == "seen" && n == 2) return s.seen.insert(f[1]).second;
    return false;
}

enum class FileRead { None, Failed, Ok };

FileRead read_file(const std::string& path, std::string& out) {
    std::error_code ec;
    const fs::path p = platform::u8path(path);
    if (!fs::exists(p, ec)) return ec ? FileRead::Failed : FileRead::None;
    std::ifstream f(p, std::ios::binary);
    if (!f) return FileRead::Failed;
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return f.bad() ? FileRead::Failed : FileRead::Ok;
}

bool write_file(const std::string& path, const std::string& text) {
    const fs::path tmp = platform::u8path(path + ".tmp");
    std::error_code ec;
    bool good = false;
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (f) {
            f.write(text.data(), std::streamsize(text.size()));
            f.close();
            good = !f.fail();
        }
    }
    if (good) fs::rename(tmp, platform::u8path(path), ec);
    if (good && !ec) return true;
    fs::remove(tmp, ec);
    return false;
}

HubLoadStatus read_state(const std::string& path, const std::string& campaign, HubState& out) {
    std::string text;
    const FileRead r = read_file(path, text);
    if (r != FileRead::Ok) return r == FileRead::None ? HubLoadStatus::Fresh : HubLoadStatus::Damaged;
    const HubLoadStatus s = parse_hub_progress(text, out);
    return s == HubLoadStatus::Ok && out.campaign != campaign ? HubLoadStatus::Damaged : s;
}

}

std::string hub_progress_text(const HubState& s) {
    std::string body;
    const auto row = [&body](std::initializer_list<std::string> f) {
        bool first = true;
        for (const std::string& v : f) {
            if (!first) body += '\t';
            body += packed(v);
            first = false;
        }
        body += '\n';
    };
    row({"campaign", s.campaign});
    row({"room", s.room});
    row({"difficulty", std::to_string(s.difficulty)});
    row({"next_run", std::to_string(s.next_run)});
    if (s.run.active()) row({"run", std::to_string(s.run.id), s.run.mission, std::to_string(s.run.difficulty), s.run.replay ? "1" : "0"});
    for (const auto& [k, v] : s.missions) row({"mission", k, std::to_string(v.best_difficulty), std::to_string(v.wins)});
    for (const auto& [k, v] : s.balance) row({"balance", k, std::to_string(v)});
    for (const auto& [k, v] : s.earned) row({"earned", k, std::to_string(v)});
    for (const auto& [k, v] : s.values) row({"value", k, std::to_string(v)});
    for (const auto& [k, v] : s.choices) row({"choice", k, v});
    for (const std::string& k : s.owned) row({"owned", k});
    for (const std::string& k : s.paid) row({"paid", k});
    for (const std::string& k : s.seen) row({"seen", k});
    return kMagic + " " + std::to_string(kHubProgressVersion) + " " + digest(body) + "\n" + body;
}

HubLoadStatus parse_hub_progress(const std::string& text, HubState& out) {
    const std::size_t nl = text.find('\n');
    if (nl == std::string::npos) return HubLoadStatus::Damaged;
    const std::vector<std::string> head = cut(text.substr(0, nl), ' ');
    std::int64_t version = 0;
    if (head.size() < 2 || head[0] != kMagic || !whole(head[1], version)) return HubLoadStatus::Damaged;
    if (version > kHubProgressVersion) return HubLoadStatus::Newer;
    const std::string body = text.substr(nl + 1);
    if (version != kHubProgressVersion || head.size() != 3 || head[2] != digest(body)) return HubLoadStatus::Damaged;
    HubState s;
    std::size_t at = 0;
    while (at < body.size()) {
        const std::size_t end = body.find('\n', at);
        if (end == std::string::npos) return HubLoadStatus::Damaged;
        std::vector<std::string> fields = cut(body.substr(at, end - at), '\t');
        for (std::string& f : fields) {
            std::string v;
            if (!unpacked(f, v)) return HubLoadStatus::Damaged;
            f = std::move(v);
        }
        if (!read_row(fields, s)) return HubLoadStatus::Damaged;
        at = end + 1;
    }
    if (s.run.id >= s.next_run) return HubLoadStatus::Damaged;
    out = std::move(s);
    return HubLoadStatus::Ok;
}

bool import_mission_list(const std::string& text, const CampaignFlow& flow, HubState& out) {
    bool any = false;
    for (std::string line : cut(text, '\n')) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line.empty() || (!flow.mission(line) && !flow.find(line))) continue;
        any = out.missions.emplace(line, HubMissionRecord{0, 1}).second || any;
    }
    return any;
}

std::string hub_progress_file(const std::string& dir, const std::string& campaign) {
    if (dir.empty() || !bank_name_allowed(campaign)) return {};
    return dir + "/CampaignStory_" + campaign + ".txt";
}

HubLoaded load_hub_progress(const std::string& dir, const CampaignFlow& flow, const std::string& old_list) {
    HubLoaded out;
    out.state.campaign = flow.name;
    const std::string path = hub_progress_file(dir, flow.name);
    if (path.empty()) return out;
    const HubLoadStatus now = read_state(path, flow.name, out.state);
    if (now == HubLoadStatus::Ok || now == HubLoadStatus::Newer) {
        out.status = now;
        return out;
    }
    const HubLoadStatus before = read_state(path + ".prev", flow.name, out.state);
    if (before == HubLoadStatus::Ok || before == HubLoadStatus::Newer) {
        out.status = before == HubLoadStatus::Ok ? HubLoadStatus::Recovered : before;
        return out;
    }
    out.state = HubState{};
    out.state.campaign = flow.name;
    std::string list;
    const bool lost = now == HubLoadStatus::Damaged || before == HubLoadStatus::Damaged;
    const bool had = !old_list.empty() && read_file(old_list, list) == FileRead::Ok && import_mission_list(list, flow, out.state);
    out.status = lost ? HubLoadStatus::Damaged : had ? HubLoadStatus::Migrated : HubLoadStatus::Fresh;
    return out;
}

bool save_hub_progress(const std::string& dir, const HubState& state) {
    const std::string path = hub_progress_file(dir, state.campaign);
    if (path.empty()) return false;
    std::string old;
    HubState probe;
    const FileRead r = read_file(path, old);
    if (r == FileRead::Failed) return false;
    if (r == FileRead::Ok) {
        const HubLoadStatus s = parse_hub_progress(old, probe);
        if (s == HubLoadStatus::Newer) return false;
        if (s == HubLoadStatus::Ok) {
            if (!write_file(path + ".prev", old)) return false;
        } else {
            std::error_code ec;
            fs::rename(platform::u8path(path), platform::u8path(path + ".bad"), ec);
            if (ec) return false;
        }
    }
    return write_file(path, hub_progress_text(state));
}

}
