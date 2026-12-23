#include "omc/app/frame_monitor.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <thread>

#include "omc/platform/file.hpp"
#include "omc/render/frame_prof.hpp"

namespace omc::app {

namespace {

constexpr int kWriteEveryFrames = 1800;

float median(std::vector<float>& v) {
    if (v.empty()) return 0.0f;
    std::nth_element(v.begin(), v.begin() + std::ptrdiff_t(v.size() / 2), v.end());
    return v[v.size() / 2];
}

float at_share(const std::vector<float>& sorted, double share) {
    if (sorted.empty()) return 0.0f;
    const std::size_t i = std::size_t(double(sorted.size() - 1) * share + 0.5);
    return sorted[std::min(i, sorted.size() - 1)];
}

template <typename... A>
void put(std::string& out, const char* format, A... args) {
    char line[256];
    std::snprintf(line, sizeof line, format, args...);
    out += line;
}

}

std::uint32_t FrameMonitor::Names::id(const char* name) {
    const auto it = known.find(name);
    if (it != known.end() && list[it->second] == name) return it->second;
    std::uint32_t i = 0;
    while (i < list.size() && list[i] != name) ++i;
    if (i == list.size()) list.emplace_back(name);
    known[name] = i;
    return i;
}

FrameMonitor::FrameMonitor(const Options& options) : opt_(options) {
    opt_.keep = std::max<std::size_t>(opt_.keep, 1);
}

void FrameMonitor::add(std::vector<std::pair<std::uint32_t, float>>& to, std::uint32_t id, double value) {
    for (auto& e : to)
        if (e.first == id) {
            e.second += float(value);
            return;
        }
    to.emplace_back(id, float(value));
}

void FrameMonitor::stage(const char* name, double ms, double now_ms) {
    const bool gpu = std::strncmp(name, "gpu.", 4) == 0;
    const bool began_before = ticked_ && now_ms - ms < boundary_ms_;
    if (gpu || began_before) {
        if (!prev_open_) return;
        if (!gpu) ms = std::max(0.0, ms - (resumed_ms_ - boundary_ms_));
        add(prev_.stages, stage_names_.id(name), ms);
        return;
    }
    if (std::strcmp(name, "loop_iter") == 0) {
        cur_.skipped = true;
        return;
    }
    add(cur_.stages, stage_names_.id(name), ms);
}

void FrameMonitor::count(const char* name, double value) { add(cur_.counts, count_names_.id(name), value); }

void FrameMonitor::selection(const std::vector<std::uint32_t>& ids) {
    std::uint64_t h = 1469598103934665603ull;
    for (const std::uint32_t id : ids) h = (h ^ id) * 1099511628211ull;
    if (selection_size_ >= 0 && (h != selection_hash_ || int(ids.size()) != selection_size_)) {
        since_selection_ = 0;
        cur_.selected_before = selection_size_;
    } else {
        cur_.selected_before = int(ids.size());
    }
    selection_hash_ = h;
    selection_size_ = int(ids.size());
    cur_.selected = selection_size_;
}

void FrameMonitor::no_selection() {
    selection_size_ = -1;
    since_selection_ = -1;
    cur_.selected = cur_.selected_before = 0;
}

bool FrameMonitor::keep_worst(std::vector<Frame>& list, const Frame& frame) const {
    if (opt_.worst == 0) return false;
    if (list.size() >= opt_.worst && !(frame.wall_ms > list.back().wall_ms)) return false;
    if (list.size() >= opt_.worst) list.pop_back();
    const auto at = std::upper_bound(list.begin(), list.end(), frame, [](const Frame& a, const Frame& b) { return a.wall_ms > b.wall_ms; });
    list.insert(at, frame);
    return true;
}

void FrameMonitor::close(Frame& frame) {
    if (frame.skipped) return;
    ++closed_;
    if (keep_worst(worst_, frame)) changed_ = true;
    if (frame.since_selection >= 0 && keep_worst(worst_selection_, frame)) changed_ = true;
    if (ring_.size() < opt_.keep) {
        ring_.push_back(frame);
    } else {
        std::swap(ring_[next_], frame);
        next_ = (next_ + 1) % opt_.keep;
    }
}

void FrameMonitor::tick(double now_ms) {
    if (prev_open_) close(prev_);
    prev_open_ = false;
    cur_.number = ++number_;
    if (ticked_) {
        cur_.start_ms = resumed_ms_ - first_ms_;
        cur_.wall_ms = now_ms - resumed_ms_;
        cur_.since_selection = since_selection_;
        std::swap(prev_, cur_);
        prev_open_ = true;
    } else {
        first_ms_ = now_ms;
    }
    if (since_selection_ >= 0 && ++since_selection_ > opt_.after_selection) since_selection_ = -1;
    cur_.stages.clear();
    cur_.counts.clear();
    cur_.skipped = false;
    cur_.selected = cur_.selected_before = std::max(0, selection_size_);
    ticked_ = true;
    boundary_ms_ = resumed_ms_ = now_ms;
}

void FrameMonitor::resume(double now_ms) { resumed_ms_ = now_ms; }

void FrameMonitor::finish() {
    if (prev_open_) close(prev_);
    prev_open_ = false;
}

bool FrameMonitor::take_changed() {
    const bool c = changed_;
    changed_ = false;
    return c;
}

float FrameMonitor::stage_ms(const Frame& frame, const std::string& name) const {
    for (const auto& e : frame.stages)
        if (stage_names_.list[e.first] == name) return e.second;
    return 0.0f;
}

std::string FrameMonitor::report() const {
    std::string out = "FRAME MONITOR\n";
    out += "Times in milliseconds. A stage includes the stages inside it. \"usual\" is the middle value over the kept frames.\n\n";
    std::vector<float> all, selecting, other;
    for (const Frame& f : ring_) {
        all.push_back(float(f.wall_ms));
        (f.since_selection >= 0 ? selecting : other).push_back(float(f.wall_ms));
    }
    put(out, "frames measured %llu, kept %u\n", static_cast<unsigned long long>(closed_), unsigned(ring_.size()));
    const auto group = [&out](const char* title, std::vector<float>& v) {
        std::sort(v.begin(), v.end());
        if (v.empty()) put(out, "%-34s none\n", title);
        else
            put(out, "%-34s %6u frames  middle %8.2f  95%% %8.2f  99%% %8.2f  worst %8.2f\n", title, unsigned(v.size()), double(at_share(v, 0.5)),
                double(at_share(v, 0.95)), double(at_share(v, 0.99)), double(v.back()));
    };
    group("kept frames", all);
    group("  just after a selection change", selecting);
    group("  other frames", other);

    std::vector<float> usual(stage_names_.list.size(), 0.0f);
    std::vector<std::vector<float>> per_stage(usual.size());
    for (const Frame& f : ring_)
        for (const auto& e : f.stages) per_stage[e.first].push_back(e.second);
    for (std::size_t s = 0; s < usual.size(); ++s) {
        per_stage[s].resize(ring_.size(), 0.0f);
        usual[s] = median(per_stage[s]);
    }

    const auto list = [&](const char* title, const std::vector<Frame>& frames) {
        put(out, "\n%s\n", title);
        if (frames.empty()) out += "  none\n";
        for (const Frame& f : frames) {
            put(out, "\nframe %llu  at %.2f s  took %.2f", static_cast<unsigned long long>(f.number), f.start_ms / 1000.0, f.wall_ms);
            if (f.since_selection == 0) put(out, "  selection changed: %d -> %d units", f.selected_before, f.selected);
            else if (f.since_selection > 0) put(out, "  %d frame(s) after a selection change, %d units selected", f.since_selection, f.selected);
            else put(out, "  %d units selected", f.selected);
            out += '\n';
            std::vector<std::pair<std::uint32_t, float>> stages = f.stages;
            std::sort(stages.begin(), stages.end(), [](const auto& a, const auto& b) { return a.second != b.second ? a.second > b.second : a.first < b.first; });
            if (stages.size() > opt_.stages) stages.resize(opt_.stages);
            for (const auto& e : stages)
                put(out, "    %-30.60s %9.3f   usual %9.3f\n", stage_names_.list[e.first].c_str(), double(e.second), double(usual[e.first]));
            for (const auto& e : f.counts) put(out, "    count %-24.60s %.1f\n", count_names_.list[e.first].c_str(), double(e.second));
        }
    };
    list("WORST FRAMES JUST AFTER A SELECTION CHANGE", worst_selection_);
    list("WORST FRAMES OF THE SESSION", worst_);
    return out;
}

namespace {

double clock_ms() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

struct Running {
    FrameMonitor monitor;
    std::string path;
    bool was_on = false;
    int since_write = 0;

    void write() {
        std::ofstream f(omc::platform::u8path(path), std::ios::binary | std::ios::trunc);
        if (f) f << monitor.report();
    }
    ~Running();
};

std::unique_ptr<Running>& running() {
    static std::unique_ptr<Running> r;
    return r;
}

std::thread::id& frame_thread() {
    static std::thread::id id;
    return id;
}

bool own_thread() { return std::this_thread::get_id() == frame_thread(); }

void on_stage(const char* name, double ms) {
    if (own_thread()) running()->monitor.stage(name, ms, clock_ms());
}

void on_count(const char* name, double value) {
    if (own_thread()) running()->monitor.count(name, value);
}

void on_tick() {
    if (!own_thread()) return;
    Running& r = *running();
    r.monitor.tick(clock_ms());
    if (++r.since_write < kWriteEveryFrames) return;
    r.since_write = 0;
    if (!r.monitor.take_changed()) return;
    r.write();
    r.monitor.resume(clock_ms());
}

Running::~Running() {
    render::FrameProfState& s = render::frame_prof();
    s.sink = render::FrameProfSink{};
    s.on = was_on;
    monitor.finish();
    if (monitor.frames()) write();
}

}

std::string frame_monitor_path(const std::string& setting, const std::string& config_file) {
    if (setting.empty() || setting == "0") return std::string();
    if (setting != "1") return setting;
    const std::size_t cut = config_file.find_last_of("/\\");
    return (cut == std::string::npos ? std::string() : config_file.substr(0, cut + 1)) + "frame_monitor.txt";
}

bool start_frame_monitor(const std::string& setting, const std::string& config_file) {
    const char* env = std::getenv("OMC_FRAME_MONITOR");
    const std::string path = frame_monitor_path(env ? std::string(env) : setting, config_file);
    if (path.empty() || running()) return false;
    render::FrameProfState& s = render::frame_prof();
    auto r = std::make_unique<Running>();
    r->path = path;
    r->was_on = s.on;
    running() = std::move(r);
    frame_thread() = std::this_thread::get_id();
    s.sink.stage = on_stage;
    s.sink.count = on_count;
    s.sink.tick = on_tick;
    s.sink.only = !s.on;
    s.on = true;
    return true;
}

void stop_frame_monitor() { running().reset(); }

FrameMonitor* frame_monitor() { return running() ? &running()->monitor : nullptr; }

}
