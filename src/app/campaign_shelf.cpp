#include "omc/app/campaign_shelf.hpp"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>

#include "omc/app/front_end/campaign_flow.hpp"
#include "omc/app/mission_overlay.hpp"
#include "omc/campaign/bank_files.hpp"
#include "omc/campaign/good_banks.hpp"
#include "omc/campaign/mission_script.hpp"
#include "omc/platform/disk_room.hpp"
#include "omc/platform/file.hpp"

namespace fs = std::filesystem;

namespace omc::app {

namespace {

constexpr const char* kIdBank = "CampaignId";
constexpr const char* kIdSection = "Campaign";
constexpr const char* kIdKey = "id";
constexpr const char* kUnnamed = "unnamed";
constexpr const char* kLeftFile = "CampaignLeft.txt";
constexpr const char* kProgressFile = "CampaignProgress.txt";
constexpr const char* kShownFile = "CampaignShown.txt";
constexpr const char* kRoomFile = "CampaignRoom.txt";
constexpr const char* kLeftSave = "left.omcorders";

std::string id_file() { return campaign::bank_file_name(kIdBank, 0); }

std::string shelf_of(const std::string& id) { return campaign_bank_dir() + "/campaigns/" + (id.empty() ? kUnnamed : id); }

fs::path at(const std::string& dir, const std::string& name) { return omc::platform::u8path(dir + "/" + name); }

bool travels(const std::string& name) {
    return name.find(".bank") != std::string::npos || name == kLeftFile || name == kRoomFile || name == "CampaignReward.txt";
}

bool there(const std::string& path) {
    std::error_code ec;
    return fs::exists(omc::platform::u8path(path), ec);
}

bool rename_to(const std::string& from, const std::string& to) {
    std::error_code ec;
    fs::rename(omc::platform::u8path(from), omc::platform::u8path(to), ec);
    return !ec;
}

void drop(const std::string& path) {
    std::error_code ec;
    fs::remove_all(omc::platform::u8path(path), ec);
}

std::vector<std::string> files_of(const std::string& dir, bool all) {
    std::error_code ec, type;
    std::vector<std::string> names;
    for (fs::directory_iterator it(omc::platform::u8path(dir), ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = omc::platform::u8string(it->path().filename());
        if (it->is_regular_file(type) && (all || travels(name))) names.push_back(name);
    }
    std::sort(names.begin(), names.end());
    return names;
}

bool make_dir(const std::string& dir) {
    std::error_code ec;
    fs::create_directories(omc::platform::u8path(dir), ec);
    return !ec;
}

bool move_files(const std::string& from, const std::string& to, bool all) {
    const std::vector<std::string> names = files_of(from, all);
    return names.empty() || (make_dir(to) && std::all_of(names.begin(), names.end(), [&](const std::string& n) { return rename_to(from + "/" + n, to + "/" + n); }));
}

bool read_all(const std::string& path, std::string& out) {
    std::ifstream in(omc::platform::u8path(path), std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return !in.bad();
}

bool write_all(const std::string& path, const std::string& text) {
    std::string back;
    return omc::platform::replace_file(omc::platform::u8path(path), text) && read_all(path, back) && back == text;
}

bool copy_whole(const std::string& from, const std::string& to) {
    std::string text;
    return read_all(from, text) && write_all(to, text);
}

bool copy_files(const std::string& from, const std::string& to) {
    const std::vector<std::string> names = files_of(from, false);
    return std::all_of(names.begin(), names.end(), [&](const std::string& n) { return copy_whole(from + "/" + n, to + "/" + n); });
}

std::string free_name(const std::string& path) {
    int n = 1;
    while (there(path + "-kept-" + std::to_string(n))) ++n;
    return path + "-kept-" + std::to_string(n);
}

std::string folder_of(const std::string& id) { return id.empty() ? kUnnamed : id; }

using Shown = std::map<std::string, campaign::CampaignShown>;

bool write_state(const std::string& dir, const campaign::CompletedSet& done, const Shown& shown) {
    std::string body;
    for (const std::string& id : done) body += id + "\n";
    save_campaign_shown(shown, dir + "/" + kShownFile);
    return there(dir + "/" + kShownFile) && write_all(dir + "/" + kProgressFile, body);
}

campaign::CompletedSet won_of(const campaign::CompletedSet& done, const campaign::CampaignFlow& flow) {
    campaign::CompletedSet out;
    for (const campaign::MissionInfo& m : flow.missions)
        if (done.count(m.id)) out.insert(m.id);
    return out;
}

struct Change {
    std::string dir, top, own, want;

    explicit Change(const std::string& banks) : dir(banks), top(banks + "/campaigns") {}
    std::string leaving() const { return top + "/leaving"; }
    std::string coming() const { return top + "/coming"; }
    std::string shelf() const { return top + "/" + own; }
    std::string half() const { return shelf() + ".new"; }
    std::string before() const { return shelf() + ".old"; }
    std::string note(bool in) const { return top + (in ? "/change.in" : "/change.out"); }

    bool read(bool in) {
        std::ifstream f(omc::platform::u8path(note(in)));
        return std::getline(f, own) && std::getline(f, want) && !own.empty();
    }

    bool copied(const campaign::CompletedSet& won, const Shown& shown) const {
        if (!make_dir(half()) || !copy_files(dir, half()) || !write_state(half(), won, shown)) return false;
        const LeftGame left = load_left_game();
        return left.save.empty() || (copy_whole(left.save, half() + "/" + kLeftSave) && write_all(half() + "/" + kLeftFile, shelf() + "/" + kLeftSave + "\n" + left.map_path + "\n"));
    }

    bool back() const {
        if (!there(shelf()) && there(before())) rename_to(before(), shelf());
        if (!move_files(leaving(), dir, true)) return false;
        drop(note(false));
        return false;
    }

    bool leave() const {
        if (!there(half()) && !there(shelf())) return back();
        if (!move_files(dir, leaving(), false)) return back();
        if (there(half())) {
            const bool full = !campaign::read_bank_files(shelf()).empty();
            if (there(shelf()) && !rename_to(shelf(), full ? free_name(shelf()) : before())) return back();
            if (!rename_to(half(), shelf())) return back();
        }
        return rename_to(note(false), note(true)) || back();
    }

    bool arrive() const {
        if (!move_files(coming(), dir, true)) return false;
        campaign::drop_good_banks(dir);
        if (!want.empty() && want != own) {
            std::error_code ec;
            const std::string old = top + "/" + want;
            for (const std::string& n : files_of(old, true))
                if (travels(n) || n == kProgressFile || n == kShownFile) fs::remove(at(old, n), ec);
            if (files_of(old, true).empty()) fs::remove(omc::platform::u8path(old), ec);
        }
        for (const std::string& d : {leaving(), coming(), before(), note(true)}) drop(d);
        return true;
    }

    bool finish() {
        if (there(note(false)) && read(false) && !leave()) return false;
        return !there(note(true)) || (read(true) && arrive());
    }
};

void mend_half_moved(const std::string& dir) {
    std::error_code ec, type;
    std::vector<std::string> shelves;
    for (fs::directory_iterator it(omc::platform::u8path(dir + "/campaigns"), ec), end; !ec && it != end; it.increment(ec))
        if (it->is_directory(type)) shelves.push_back(omc::platform::u8string(it->path().filename()));
    const std::string now = folder_of(campaign_id_now());
    for (const std::string& name : shelves) {
        const std::string shelf = dir + "/campaigns/" + name;
        if (name == "coming" || (name.size() > 4 && name.compare(name.size() - 4, 4, ".new") == 0)) {
            drop(shelf);
            continue;
        }
        const bool whole = there(shelf + "/" + kProgressFile);
        if (files_of(shelf, false).empty() || (now != name && (whole || now != kUnnamed))) continue;
        if (whole && now == kUnnamed) continue;
        for (const std::string& n : files_of(shelf, false))
            if (!there(dir + "/" + n)) rename_to(shelf + "/" + n, dir + "/" + n);
        if (!whole || !files_of(shelf, false).empty()) continue;
        campaign::CompletedSet done = load_campaign_progress();
        for (const std::string& id : load_campaign_progress(shelf + "/" + kProgressFile)) done.insert(id);
        save_campaign_progress(done);
    }
}

using Fill = std::function<bool(const std::string&, campaign::CompletedSet&, Shown&)>;

bool change_campaign(CampaignFlow& now, const campaign::CampaignFlow& flow, const std::string& want, const Fill& fill) {
    Change c(campaign_bank_dir());
    if (!c.finish()) return false;
    c.own = folder_of(campaign_id_now());
    c.want = want;
    for (const std::string& d : {c.half(), c.coming()}) drop(d);
    if (!files_of(c.leaving(), true).empty() && !rename_to(c.leaving(), free_name(c.leaving()))) return false;
    campaign::CompletedSet done = now.camp_done;
    Shown own, shown = now.camp_shown;
    for (const campaign::MissionInfo& m : flow.missions) done.erase(m.id);
    if (const auto it = shown.find(flow.name); it != shown.end()) {
        own.insert(*it);
        shown.erase(it);
    }
    const bool ready = c.copied(won_of(now.camp_done, flow), own) && make_dir(c.coming()) && fill(c.coming(), done, shown) && write_state(c.coming(), done, shown) &&
                       write_all(c.note(false), c.own + "\n" + c.want + "\n");
    if (!ready) {
        for (const std::string& d : {c.note(false), c.half(), c.coming()}) drop(d);
        return false;
    }
    if (!c.finish()) return false;
    now.camp_done = std::move(done);
    now.camp_shown = std::move(shown);
    now.lost_try.clear();
    return true;
}

std::string new_id() {
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char stamp[32];
    const std::string base(stamp, std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tm)), now = campaign_id_now();
    std::string id = base;
    for (int n = 2; id == now || there(shelf_of(id)); ++n) id = base + "-" + std::to_string(n);
    return id;
}

}

bool campaign_shelf_old() { return campaign::native_switch("OMC_CAMPAIGN_SHELF_OLD"); }

std::string campaign_id(const BankTexts& banks) {
    const std::string file = id_file();
    for (const auto& [name, text] : banks) {
        campaign::BankStore bank;
        if (name != file || !bank.from_xml(text)) continue;
        const campaign::BankStoreValue* v = bank.value(kIdSection, kIdKey, false);
        if (v && v->s.size() <= 32 && v->s.find_first_not_of("0123456789-") == std::string::npos) return v->s;
    }
    return {};
}

std::string campaign_id_now() {
    BankTexts banks;
    for (campaign::BankFile& b : campaign::read_bank_files(campaign_bank_dir()))
        if (b.file == id_file()) banks.emplace_back(std::move(b.file), std::move(b.text));
    return campaign_id(banks);
}

std::string campaign_words(const std::string& id) {
    if (id.size() < 13) return "begun earlier";
    return "begun " + id.substr(0, 4) + "-" + id.substr(4, 2) + "-" + id.substr(6, 2) + " " + id.substr(9, 2) + ":" + id.substr(11, 2);
}

std::string campaign_trouble(const std::string& words) {
    const std::string dir = campaign_bank_dir();
    std::error_code ec;
    const std::uintmax_t left = fs::file_size(omc::platform::u8path(load_left_game().save), ec);
    const std::uintmax_t needed = 2 * omc::platform::folder_bytes(dir) + (ec ? 0 : left);
    const std::string why = omc::platform::why_not_written(dir, needed, {});
    return why.empty() ? words : words + " " + why;
}

bool put_campaign_aside(CampaignFlow& now, const campaign::CampaignFlow& flow) {
    if (campaign_bank_dir().empty()) return true;
    return change_campaign(now, flow, "", [](const std::string& to, campaign::CompletedSet&, Shown&) {
        campaign::BankStore bank;
        bank.name = kIdBank;
        campaign::BankStoreValue* v = bank.value(kIdSection, kIdKey, true);
        v->type = campaign::BankStoreValue::Type::String;
        v->s = new_id();
        return write_all(to + "/" + id_file(), bank.to_xml());
    });
}

bool bring_campaign(CampaignFlow& now, const campaign::CampaignFlow& flow, const BankTexts& banks) {
    const std::string want = campaign_id(banks);
    if (campaign_bank_dir().empty() || want == campaign_id_now()) return true;
    return change_campaign(now, flow, folder_of(want), [&](const std::string& to, campaign::CompletedSet& done, Shown& shown) {
        const std::string shelf = shelf_of(want);
        if (!there(shelf + "/" + kProgressFile) || campaign::read_bank_files(shelf).empty()) {
            for (const auto& [file, text] : banks)
                if (campaign::bank_name_allowed(file) && !write_all(to + "/" + file, text)) return false;
            if (const std::string room = load_campaign_room(); !room.empty() && !write_all(to + "/" + kRoomFile, room + "\n")) return false;
        }
        if (!copy_files(shelf, to)) return false;
        for (const std::string& id : won_of(load_campaign_progress(shelf + "/" + kProgressFile), flow)) done.insert(id);
        for (const auto& [name, words] : load_campaign_shown(shelf + "/" + kShownFile))
            if (name == flow.name) shown[name] = words;
        return true;
    });
}

void mend_campaign_change() {
    const std::string dir = campaign_bank_dir();
    if (dir.empty() || campaign_shelf_old() || !there(dir + "/campaigns")) return;
    Change c(dir);
    if (!there(c.note(false)) && !there(c.note(true))) return mend_half_moved(dir);
    if (!c.finish()) std::fprintf(stderr, "[campaign] the change of the campaign could not be finished\n");
}

}
