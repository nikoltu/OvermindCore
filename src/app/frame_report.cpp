#include "omc/app/frame_report.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <thread>

#include "omc/app/front_end.hpp"
#include "omc/app/mission_overlay.hpp"
#include "omc/core/frame_prof.hpp"
#include "omc/platform/app_host.hpp"
#include "omc/platform/file.hpp"
#include "omc/render/menu_layers.hpp"

namespace omc::app {

namespace {

constexpr int kWriteEveryFrames = 1800;
constexpr double kMb = 1048576.0;

float at_rank(std::vector<float> v, std::size_t percent) {
    if (v.empty()) return 0.0f;
    const std::size_t rank = (v.size() * percent + 99) / 100;
    const auto at = v.begin() + std::ptrdiff_t(std::max<std::size_t>(rank, 1) - 1);
    std::nth_element(v.begin(), at, v.end());
    return *at;
}

bool waits(const char* name) {
    return std::strcmp(name, "fence_wait") == 0 || std::strcmp(name, "acquire") == 0 || std::strcmp(name, "present") == 0;
}

bool is_total(const char* name) { return std::strcmp(name, "gpu.frame") == 0; }

template <typename... A>
std::string text(const char* format, A... args) {
    char line[256];
    std::snprintf(line, sizeof line, format, args...);
    return line;
}

std::string list(const std::vector<FrameReport::Part>& parts) {
    std::string out;
    for (const FrameReport::Part& p : parts) out += (out.empty() ? "" : ", ") + p.name + text(" %.2f", p.ms);
    return out.empty() ? "-" : out;
}

void lay_out(std::string& out, const std::vector<std::vector<std::string>>& cells) {
    std::vector<std::size_t> wide;
    for (const auto& row : cells)
        for (std::size_t c = 0; c < row.size(); ++c) {
            if (wide.size() <= c) wide.push_back(3);
            wide[c] = std::max(wide[c], row[c].size());
        }
    for (std::size_t r = 0; r < cells.size(); ++r) {
        for (std::size_t c = 0; c < cells[r].size(); ++c) out += "| " + cells[r][c] + std::string(wide[c] - cells[r][c].size() + 1, ' ');
        out += "|\n";
        if (r) continue;
        for (const std::size_t w : wide) out += "|" + std::string(w + 2, '-');
        out += "|\n";
    }
}

}

FrameReport::FrameReport(const Options& options) : opt_(options) { opt_.gpu_behind = std::max<std::size_t>(opt_.gpu_behind, 1); }

void FrameReport::add(Sums& to, const std::string& name, double ms) {
    for (auto& e : to)
        if (e.first == name) {
            e.second += ms;
            return;
        }
    to.emplace_back(name, ms);
}

std::size_t FrameReport::window_id(const std::string& name) {
    for (std::size_t i = 0; i < windows_.size(); ++i)
        if (windows_[i].name == name) return i;
    windows_.emplace_back();
    windows_.back().name = name;
    return windows_.size() - 1;
}

void FrameReport::window(const std::string& name) {
    if (!name.empty()) base_ = name;
}

void FrameReport::stage(const char* name, double ms, double now_ms) {
    if (std::strncmp(name, "gpu.", 4) == 0) {
        if (pending_.size() < opt_.gpu_behind) return;
        Frame& f = pending_[pending_.size() - opt_.gpu_behind];
        if (is_total(name)) {
            f.gpu_ms += ms;
            f.gpu = true;
        } else {
            add(f.passes, name + 4, ms);
        }
        return;
    }
    const double start = now_ms - ms;
    double inside = 0.0;
    while (!spans_.empty() && (spans_.back().start + spans_.back().end) * 0.5 > start) {
        inside += spans_.back().end - spans_.back().start;
        spans_.pop_back();
    }
    spans_.push_back({start, now_ms});
    const bool began_before = ticked_ && start < boundary_ms_;
    if (!began_before && std::strcmp(name, "loop_iter") == 0) {
        cur_.skipped = true;
        idle_ = true;
        return;
    }
    if (began_before && pending_.empty()) return;
    Frame& f = began_before ? pending_.back() : cur_;
    const double own = std::max(0.0, ms - inside);
    if (waits(name)) f.wait_ms += own;
    else add(f.stages, name, own);
}

void FrameReport::count(const char* name, double value) {
    const auto is = [name](const char* other) { return std::strcmp(name, other) == 0; };
    if (is("storage.bytes")) cur_.storage_bytes += value;
    else if (is("files.opened")) cur_.files += value;
    else if (is("pictures.uploaded")) cur_.pictures += value;
    else if (is("pictures.bytes")) cur_.picture_bytes += value;
    else if (is("pictures.ready")) cur_.decoded += value;
    else if (is("panel.bytes")) cur_.panel_bytes += value;
    else if (is("world.models_waiting")) cur_.waiting += value;
}

void FrameReport::place(Frame& frame, double start_ms, double now_ms) {
    const std::string name = part_.empty() ? base_ : base_ + " > " + part_;
    if (name != asked_) {
        asked_ = name;
        asked_ms_ = start_ms;
        before_shown_ = Frame{};
    }
    if (name != shown_ && (!frame.held || shown_.empty())) {
        Opening o;
        o.window = name;
        o.from = shown_;
        o.at_ms = asked_ms_ - first_ms_;
        o.first_ms = o.last_picture_ms = now_ms - asked_ms_;
        o.slowest_ms = before_shown_.wall_ms;
        o.storage_bytes = before_shown_.storage_bytes;
        o.files = before_shown_.files;
        o.pictures = before_shown_.pictures;
        openings_.push_back(std::move(o));
        opened_ms_ = asked_ms_;
        quiet_ms_ = now_ms;
        shown_ = name;
    }
    if (name != shown_) {
        before_shown_.wall_ms = std::max(before_shown_.wall_ms, frame.wall_ms);
        before_shown_.storage_bytes += frame.storage_bytes;
        before_shown_.files += frame.files;
        before_shown_.pictures += frame.pictures + frame.decoded;
    }
    frame.window = window_id(shown_);
    frame.opening = openings_.size() - 1;
    Opening& o = openings_.back();
    if (o.settled) return;
    frame.settling = true;
    o.slowest_ms = std::max(o.slowest_ms, frame.wall_ms);
    o.storage_bytes += frame.storage_bytes;
    o.files += frame.files;
    o.pictures += frame.pictures + frame.decoded;
    if (frame.pictures > 0.0 || frame.decoded > 0.0 || frame.waiting > 0.0) {
        o.last_picture_ms = now_ms - opened_ms_;
        quiet_ms_ = now_ms;
    } else if (now_ms - quiet_ms_ >= opt_.settle_ms) {
        o.settled = true;
    }
}

void FrameReport::close(const Frame& frame) {
    if (frame.skipped) return;
    Window& w = windows_[frame.window];
    const double work = std::max(0.0, frame.wall_ms - frame.wait_ms);
    w.wall.push_back(float(frame.wall_ms));
    w.work.push_back(float(work));
    w.over_steady += frame.wall_ms > kSteadyMs ? 1 : 0;
    w.over_late += frame.wall_ms > kLateMs ? 1 : 0;
    if (!frame.settling) w.settled_max_ms = std::max(w.settled_max_ms, frame.wall_ms);
    Frame& s = w.sum;
    s.wall_ms += frame.wall_ms;
    s.wait_ms += frame.wait_ms;
    s.storage_bytes += frame.storage_bytes;
    s.files += frame.files;
    s.pictures += frame.pictures;
    s.picture_bytes += frame.picture_bytes;
    s.decoded += frame.decoded;
    s.panel_bytes += frame.panel_bytes;
    for (const auto& e : frame.stages) add(s.stages, e.first, e.second);
    if (frame.gpu) {
        ++w.gpu_frames;
        s.gpu_ms += frame.gpu_ms;
        for (const auto& e : frame.passes) add(s.passes, e.first, e.second);
    }
    if (closed_any_ && closed_window_ != frame.window) left_ = true;
    closed_any_ = true;
    closed_window_ = frame.window;
}

void FrameReport::tick(double now_ms) {
    if (ticked_) {
        if (!cur_.skipped) {
            cur_.wall_ms = now_ms - resumed_ms_;
            place(cur_, resumed_ms_, now_ms);
        }
        pending_.push_back(std::move(cur_));
        while (pending_.size() > opt_.gpu_behind) {
            close(pending_.front());
            pending_.pop_front();
        }
    } else {
        first_ms_ = now_ms;
    }
    cur_ = Frame{};
    ticked_ = true;
    before_ms_ = boundary_ms_;
    boundary_ms_ = resumed_ms_ = now_ms;
    spans_.erase(std::remove_if(spans_.begin(), spans_.end(), [this](const Span& s) { return s.end <= before_ms_; }), spans_.end());
}

void FrameReport::resume(double now_ms) {
    spans_.push_back({resumed_ms_, now_ms});
    resumed_ms_ = now_ms;
}

void FrameReport::finish() {
    for (const Frame& f : pending_) close(f);
    pending_.clear();
}

bool FrameReport::take_left() { return std::exchange(left_, false); }

bool FrameReport::take_idle() { return std::exchange(idle_, false); }

std::vector<FrameReport::Row> FrameReport::rows() const {
    const auto parts = [](const Sums& sums, std::size_t frames) {
        std::vector<Part> out;
        for (const auto& e : sums) {
            const std::string inner = e.first + ".";
            const bool holds = std::any_of(sums.begin(), sums.end(), [&inner](const auto& o) { return o.first.compare(0, inner.size(), inner) == 0; });
            if (!holds) out.push_back({e.first, e.second / double(std::max<std::size_t>(frames, 1))});
        }
        std::stable_sort(out.begin(), out.end(), [](const Part& a, const Part& b) { return a.ms > b.ms; });
        return out;
    };
    std::vector<Row> out;
    for (const Window& w : windows_) {
        if (w.wall.empty()) continue;
        Row r;
        const double n = double(w.wall.size());
        r.window = w.name;
        r.frames = w.wall.size();
        r.mean_ms = w.sum.wall_ms / n;
        r.p99_ms = double(at_rank(w.wall, 99));
        r.max_ms = double(*std::max_element(w.wall.begin(), w.wall.end()));
        r.settled_max_ms = w.settled_max_ms;
        r.over_steady_pct = 100.0 * double(w.over_steady) / n;
        r.over_late_pct = 100.0 * double(w.over_late) / n;
        r.work_p99_ms = double(at_rank(w.work, 99));
        r.wait_ms = w.sum.wait_ms / n;
        std::vector<Part> stages;
        for (const auto& e : w.sum.stages) stages.push_back({e.first, e.second / n});
        std::stable_sort(stages.begin(), stages.end(), [](const Part& a, const Part& b) { return a.ms > b.ms; });
        if (stages.size() > opt_.stages) stages.resize(opt_.stages);
        r.stages = std::move(stages);
        r.gpu_frames = w.gpu_frames;
        r.gpu_ms = w.sum.gpu_ms / double(std::max<std::size_t>(w.gpu_frames, 1));
        r.passes = parts(w.sum.passes, w.gpu_frames);
        r.storage_bytes = w.sum.storage_bytes;
        r.files = w.sum.files;
        r.pictures = w.sum.pictures;
        r.picture_bytes = w.sum.picture_bytes;
        r.decoded = w.sum.decoded;
        r.panel_bytes = w.sum.panel_bytes;
        for (const Opening& o : openings_)
            if (o.window == w.name) {
                ++r.openings;
                r.first_ms = std::max(r.first_ms, o.first_ms);
                r.last_picture_ms = std::max(r.last_picture_ms, o.last_picture_ms);
            }
        out.push_back(std::move(r));
    }
    return out;
}

std::string FrameReport::table() const {
    std::string out = "FRAME REPORT\n";
    out += "Times in ms. \"later max\" leaves out the frames of an opening. \"work\" is a frame without its waits for the screen and the graphics chip.\n"
           "Stages: own time a frame, without the stages inside. Reads, files and pictures: sums of the frame thread. Opening times: the slowest opening.\n\n";
    std::vector<std::vector<std::string>> cells;
    cells.push_back({"window", "frames", "mean", "99%", "max", "later max", ">16.7", ">33", "work 99%", "wait", "graphics", "read MB", "files", "uploaded", "upload MB", "decoded",
                     "panel MB", "opened", "first frame", "last picture", "largest stages", "graphics by pass"});
    for (const Row& r : rows())
        cells.push_back({r.window, text("%zu", r.frames), text("%.2f", r.mean_ms), text("%.2f", r.p99_ms), text("%.2f", r.max_ms), text("%.2f", r.settled_max_ms),
                         text("%.1f%%", r.over_steady_pct), text("%.1f%%", r.over_late_pct), text("%.2f", r.work_p99_ms), text("%.2f", r.wait_ms),
                         r.gpu_frames ? text("%.2f", r.gpu_ms) : std::string("-"), text("%.2f", r.storage_bytes / kMb), text("%.0f", r.files), text("%.0f", r.pictures),
                         text("%.1f", r.picture_bytes / kMb), text("%.0f", r.decoded), text("%.1f", r.panel_bytes / kMb), text("%zu", r.openings), text("%.1f", r.first_ms),
                         text("%.1f", r.last_picture_ms), list(r.stages), list(r.passes)});
    lay_out(out, cells);
    out += "\nOPENINGS\n\"settled\" is no when the window was left while pictures still came.\n\n";
    cells.assign(1, {"at s", "window", "from", "first frame", "last picture", "slowest", "read MB", "files", "pictures", "settled"});
    for (const Opening& o : openings_)
        cells.push_back({text("%.1f", o.at_ms / 1000.0), o.window, o.from.empty() ? "-" : o.from, text("%.1f", o.first_ms), text("%.1f", o.last_picture_ms),
                         text("%.1f", o.slowest_ms), text("%.2f", o.storage_bytes / kMb), text("%.0f", o.files), text("%.0f", o.pictures), o.settled ? "yes" : "no"});
    lay_out(out, cells);
    return out;
}

namespace {

double clock_ms() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

struct Running {
    FrameReport report;
    std::string path;
    render::FrameProfSink before;
    std::thread::id thread;
    bool open = false, back = false, changed = false;
    int since_write = 0;
    std::uint64_t holds = 0, panel_px = 0;

    bool mine() const { return open && std::this_thread::get_id() == thread; }

    void write() {
        since_write = 0;
        changed = false;
        std::ofstream f(omc::platform::u8path(path), std::ios::binary | std::ios::trunc);
        if (f) f << report.table();
    }

    void read_layers() {
        const render::MenuLayers& l = render::menu_layers();
        const std::uint64_t now = l.holds + l.shares;
        if (now != holds) report.hold();
        holds = now;
        if (l.upload_px != panel_px) report.count("panel.bytes", double(l.upload_px - panel_px) * 4.0);
        panel_px = l.upload_px;
        const bool has = l.on && l.back != nullptr;
        if (has && !back) report.count("pictures.ready", 1.0);
        back = has;
    }
};

Running* g_running = nullptr;

void on_stage(const char* name, double ms) {
    Running& r = *g_running;
    if (r.before.stage) r.before.stage(name, ms);
    if (!r.mine()) return;
    r.report.stage(name, ms, clock_ms());
    if (r.report.take_idle() && r.changed) r.write();
}

void on_count(const char* name, double value) {
    Running& r = *g_running;
    if (r.before.count) r.before.count(name, value);
    if (r.mine()) r.report.count(name, value);
}

void on_part(const std::string& name) {
    if (g_running->mine()) g_running->report.part(name);
}

void on_tick() {
    Running& r = *g_running;
    if (r.before.tick) r.before.tick();
    if (!r.mine()) return;
    r.read_layers();
    r.report.tick(clock_ms());
    r.changed = true;
    if (!r.report.take_left() && ++r.since_write < kWriteEveryFrames) return;
    r.write();
    r.report.resume(clock_ms());
}

std::string stem(const std::string& path) {
    std::size_t end = path.size();
    while (end && (path[end - 1] == '/' || path[end - 1] == '\\')) --end;
    const std::string whole = path.substr(0, end);
    const std::size_t cut = whole.find_last_of("/\\");
    const std::string file = cut == std::string::npos ? whole : whole.substr(cut + 1);
    const std::size_t dot = file.find_last_of('.');
    return dot == std::string::npos || dot == 0 ? file : file.substr(0, dot);
}

std::string match_name(FrontEnd& fe) {
    const MeleeGame* game = fe.active_match();
    const MissionMatch* mission = fe.mission_match();
    const std::string map = stem(fe.match_map_path());
    if (!mission) return "Match " + (map.empty() ? std::string("own ground") : map);
    const campaign::MissionScript& script = mission->script();
    std::string name = game && game->story_view() ? "Room " + (script.story_lighting().empty() ? map : script.story_lighting()) : "Mission " + map;
    static const char* const kPanels[] = {"mission selection", "purchases", "research", "mercenaries", "report", "archive"};
    static_assert(sizeof(kPanels) / sizeof(kPanels[0]) == std::size_t(campaign::StoryPanel::Count), "every story panel needs a name");
    const campaign::StoryPanel panel = script.planet_panel_shown() ? campaign::StoryPanel::Missions : script.story_panel_shown();
    if (panel != campaign::StoryPanel::Count) name += std::string(" > ") + kPanels[std::size_t(panel)];
    if (script.victory_panel().shown) name += " > victory";
    if (script.question_open()) name += " > question";
    return name;
}

}

std::string frame_report_path(const std::string& setting, const std::string& config_file, bool beside) {
    if (setting.empty() || setting == "0") return std::string();
    const std::string file = setting == "1" ? std::string("frame_report.txt") : setting;
    if (setting != "1" && (!beside || file.find_first_of("/\\") != std::string::npos)) return file;
    const std::size_t cut = config_file.find_last_of("/\\");
    return (cut == std::string::npos ? std::string() : config_file.substr(0, cut + 1)) + file;
}

bool start_frame_report(const std::string& config_file, std::size_t gpu_behind) {
    const char* setting = std::getenv("OMC_FRAME_REPORT");
    if (!setting || g_running) return false;
    const std::string shared = omc::platform::host_external_dir();
    const std::string path = frame_report_path(setting, shared.empty() ? config_file : shared + "/", !shared.empty());
    if (path.empty()) return false;
    FrameReport::Options options;
    options.gpu_behind = gpu_behind;
    render::FrameProfState& s = render::frame_prof();
    g_running = new Running{FrameReport(options), path, s.sink, std::this_thread::get_id()};
    g_running->open = true;
    if (!std::getenv("OMC_GPU_PROF")) render::gpu_prof_switch() = true;
    if (!s.on) s.sink.only = true;
    s.sink.stage = on_stage;
    s.sink.count = on_count;
    s.sink.part = on_part;
    s.sink.tick = on_tick;
    s.on = true;
    std::printf("overmindcore: frame report goes to %s\n", path.c_str());
    std::fflush(stdout);
    return true;
}

void stop_frame_report() {
    if (!g_running || !g_running->mine()) return;
    g_running->report.finish();
    g_running->write();
    g_running->open = false;
}

void frame_report_window(FrontEnd& fe) {
    if (!g_running || !g_running->mine()) return;
    const ScreenId top = fe.router().top();
    const bool played = fe.active_match() && (top == ScreenId::InGame || top == ScreenId::PauseMenu || fe.router().contains(ScreenId::PauseMenu));
    std::string name = played ? match_name(fe) : std::string(screen_name(top));
    if (played && top != ScreenId::InGame) name += std::string(" > ") + screen_name(top);
    g_running->report.window(name);
}

}
