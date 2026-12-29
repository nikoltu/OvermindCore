#include "omc/app/perf_overlay.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "omc/app/overlay_draw.hpp"
#include "omc/app/ui_settings.hpp"

namespace omc::app {

namespace {

#if defined(__ANDROID__)
constexpr bool kHasTemperature = true;
#else
constexpr bool kHasTemperature = false;
#endif

template <class... A>
std::string fmt(const char* f, A... a) {
    char buf[128];
    std::snprintf(buf, sizeof buf, f, a...);
    return buf;
}

double megabytes(std::uint64_t bytes) { return double(bytes) / 1048576.0; }

const char* thermal_name(int status) {
    static const char* const kNames[] = {"normal", "light", "moderate", "severe", "critical", "emergency", "shutdown"};
    return status >= 0 && status < int(std::size(kNames)) ? kNames[status] : nullptr;
}

struct Mean {
    double sum = 0.0;
    int n = 0;
    void add(double v) {
        sum += v;
        ++n;
    }
    double value() const { return sum / double(n); }
};

}

const std::array<PerfMetricInfo, kPerfMetricCount>& perf_metrics() {
    static const std::array<PerfMetricInfo, kPerfMetricCount> kAll = {{
        {PerfMetric::Fps, "fps", "perf.overlay.fps", "Frames per second", "Frames shown each second.", true, true},
        {PerfMetric::Frame, "frame", "perf.overlay.frame", "Frame time", "Time from one frame to the next: the average, and the worst of the last second.", true, true},
        {PerfMetric::Native, "native", "perf.overlay.native", "Native time", "Processor time of our own work in a frame, without the waits for the display and the graphics chip.", true, true},
        {PerfMetric::Gpu, "gpu", "perf.overlay.gpu", "GPU time", "Time the graphics chip spends on the 3D scene.", false, true},
        {PerfMetric::Input, "input", "perf.overlay.input", "Input latency", "Time from taking the input to handing the frame to the display.", false, true},
        {PerfMetric::Sim, "sim", "perf.overlay.sim", "Simulation time", "Processor time of one game step in a match.", false, true},
        {PerfMetric::Loading, "loading", "perf.overlay.loading", "Loading speed", "How fast game data is read from storage, and the total of the last loading.", false, true},
        {PerfMetric::Memory, "memory", "perf.overlay.memory", "Memory", "Memory held by the client.", true, true},
        {PerfMetric::Temperature, "temperature", "perf.overlay.temperature", "Temperature", "Battery temperature and the heat state the device reports.", true, kHasTemperature},
        {PerfMetric::Units, "units", "perf.overlay.units", "Units and drawn models", "Units in the match and models drawn in the 3D scene.", false, true},
        {PerfMetric::Resolution, "resolution", "perf.overlay.resolution", "Resolution", "Size of the picture, and the share of it the 3D scene is drawn at.", false, true},
    }};
    return kAll;
}

bool perf_metric_on(const PerfOverlayOptions::Get& get, const PerfMetricInfo& m) {
    return m.available && parse_bool(get(m.key), m.on_by_default);
}

PerfOverlayOptions perf_overlay_options(const PerfOverlayOptions::Get& get) {
    PerfOverlayOptions o;
    o.on = parse_bool(get(kPerfOverlayKey), false);
    if (!o.on) return o;
    for (const PerfMetricInfo& m : perf_metrics()) o.show[std::size_t(m.metric)] = perf_metric_on(get, m);
    return o;
}

std::vector<std::string> perf_overlay_keys() {
    std::vector<std::string> keys{kPerfOverlayKey};
    for (const PerfMetricInfo& m : perf_metrics()) keys.push_back(m.key);
    return keys;
}

void PerfOverlay::configure(const PerfOverlayOptions& options) {
    if (options.on == options_.on && options.show == options_.show) return;
    if (!options.on) {
        frames_.clear();
        bytes_.clear();
        lines_.clear();
    }
    options_ = options;
    text_ready_ = false;
}

void PerfOverlay::frame(double now_ms, const PerfFrame& f) {
    if (!options_.on) return;
    frames_.push_back({now_ms, f});
    while (frames_.size() > 1 && frames_.front().at <= now_ms - kWorstMs) frames_.pop_front();
}

void PerfOverlay::storage(double now_ms, bool loading, std::uint64_t bytes_total) {
    if (loading && !loading_) {
        load_start_ms_ = now_ms;
        load_start_bytes_ = bytes_total;
    } else if (!loading && loading_ && bytes_total > load_start_bytes_) {
        last_load_bytes_ = bytes_total - load_start_bytes_;
        last_load_ms_ = now_ms - load_start_ms_;
    }
    loading_ = loading;
    if (!options_.shows(PerfMetric::Loading)) {
        bytes_.clear();
        return;
    }
    bytes_.push_back({now_ms, bytes_total});
    while (bytes_.size() > 2 && bytes_[1].at <= now_ms - kSmoothMs) bytes_.pop_front();
}

const std::vector<std::string>& PerfOverlay::lines(double now_ms) {
    if (!options_.on) return lines_;
    if (!text_ready_ || now_ms - text_at_ >= kTextMs) {
        rebuild(now_ms);
        text_at_ = now_ms;
        text_ready_ = true;
    }
    return lines_;
}

void PerfOverlay::rebuild(double now_ms) {
    lines_.clear();
    Mean frame, native, gpu, input;
    double worst = 0.0, sim_ms = 0.0;
    int sim_ticks = 0;
    for (std::size_t i = 0; i < frames_.size(); ++i) {
        const Timed& t = frames_[i];
        if (t.at > now_ms - kWorstMs) worst = std::max(worst, t.f.frame_ms);
        if (t.at > now_ms - kWorstMs) {
            sim_ms += t.f.sim_ms;
            sim_ticks += t.f.sim_ticks;
        }
        if (t.at <= now_ms - kSmoothMs && i + 1 < frames_.size()) continue;
        frame.add(t.f.frame_ms);
        native.add(std::max(0.0, t.f.frame_ms - t.f.wait_ms));
        if (t.f.gpu_ms) gpu.add(*t.f.gpu_ms);
        if (t.f.input_ms) input.add(*t.f.input_ms);
    }
    if (options_.shows(PerfMetric::Fps) && frame.n && frame.sum > 0.0) lines_.push_back(fmt(frame.value() > 100.0 ? "FPS %.1f" : "FPS %.0f", 1000.0 / frame.value()));
    if (options_.shows(PerfMetric::Frame) && frame.n)
        lines_.push_back(worst > 0.0 ? fmt("Frame %.1f ms  worst %.1f", frame.value(), worst) : fmt("Frame %.1f ms", frame.value()));
    if (options_.shows(PerfMetric::Native) && native.n) lines_.push_back(fmt("Native %.1f ms", native.value()));
    if (options_.shows(PerfMetric::Gpu) && gpu.n) lines_.push_back(fmt("GPU %.1f ms", gpu.value()));
    if (options_.shows(PerfMetric::Input) && input.n) lines_.push_back(fmt("Input latency %.1f ms", input.value()));
    if (options_.shows(PerfMetric::Sim) && sim_ticks > 0) lines_.push_back(fmt("Simulation %.2f ms per tick", sim_ms / double(sim_ticks)));
    if (options_.shows(PerfMetric::Loading)) {
        std::string s;
        if (bytes_.size() > 1 && bytes_.back().at > bytes_.front().at && bytes_.back().total > bytes_.front().total)
            s = fmt("  %.1f MB/s", megabytes(bytes_.back().total - bytes_.front().total) * 1000.0 / (bytes_.back().at - bytes_.front().at));
        if (loading_) {
            if (!bytes_.empty() && bytes_.back().total > load_start_bytes_) s += fmt("  %.1f MB", megabytes(bytes_.back().total - load_start_bytes_));
        } else if (last_load_bytes_) {
            s += fmt("  last %.1f MB", megabytes(last_load_bytes_));
            if (last_load_ms_ > 0.0) s += fmt(" in %.1f s, %.1f MB/s", last_load_ms_ / 1000.0, megabytes(last_load_bytes_) * 1000.0 / last_load_ms_);
        }
        if (!s.empty()) lines_.push_back("Loading" + s);
    }
    if (options_.shows(PerfMetric::Memory)) {
        std::string s;
        if (system_.process_mb) s += fmt("  %.0f MB", *system_.process_mb);
        if (system_.private_mb) s += fmt("  private %.0f", *system_.private_mb);
        if (system_.heap_mb) s += fmt("  native heap %.0f", *system_.heap_mb);
        if (!s.empty()) lines_.push_back("Memory" + s);
    }
    if (options_.shows(PerfMetric::Temperature)) {
        std::string s;
        if (system_.battery_c) s += fmt("  battery %.1f C", *system_.battery_c);
        if (const char* heat = system_.thermal_status ? thermal_name(*system_.thermal_status) : nullptr) s += std::string("  heat ") + heat;
        if (!s.empty()) lines_.push_back("Temperature" + s);
    }
    if (options_.shows(PerfMetric::Units)) {
        std::string s;
        if (system_.units) s += fmt("Units %zu", *system_.units);
        if (system_.drawn) s += fmt("%sModels drawn %zu", s.empty() ? "" : "  ", *system_.drawn);
        if (!s.empty()) lines_.push_back(s);
    }
    if (options_.shows(PerfMetric::Resolution) && system_.width && system_.height)
        lines_.push_back(system_.scene_pct == 100 ? fmt("Resolution %ux%u", system_.width, system_.height)
                                                  : fmt("Resolution %ux%u  scene %d %%", system_.width, system_.height, system_.scene_pct));
}

PerfOverlayPlace perf_overlay_place(std::uint32_t view_h, float ui_scale, float px_per_dp, int safe_left, int safe_top, int below) {
    const float px = px_per_dp > 0.0f ? 11.0f * px_per_dp : 15.0f * float(view_h) / 1080.0f;
    PerfOverlayPlace p;
    p.em_px = std::max(11, int(std::lround(px * ui_scale)));
    const int gap = p.em_px / 2;
    p.x = std::max(0, safe_left) + gap;
    p.y = std::max(std::max(0, safe_top), below) + gap;
    return p;
}

static int overlay_pad(const PerfOverlayPlace& at) { return std::max(3, at.em_px / 3); }
static int overlay_step(const PerfOverlayPlace& at) { return draw::text_h_em(at.em_px) + std::max(2, at.em_px / 5); }

std::vector<std::string> perf_overlay_strip(const std::vector<std::string>& lines) {
    static const bool old = std::getenv("OMC_PERF_OVERLAY_BLOCK_OLD") != nullptr;
    if (old || lines.size() < 2) return lines;
    std::string all;
    for (const std::string& l : lines) all += (all.empty() ? "" : "   ") + l.substr(0, l.find("  private"));
    return {all};
}

void perf_overlay_fit(PerfOverlayPlace& at, const std::string& line, int room) {
    while (at.em_px > 11 && draw::text_w_em(line, at.em_px, 0.0f) + overlay_pad(at) * 2 > room) --at.em_px;
}

PerfOverlayPlace perf_overlay_at_foot(PerfOverlayPlace at, std::uint32_t view_h, std::size_t lines) {
    static const bool old = std::getenv("OMC_PERF_OVERLAY_TOP_OLD") != nullptr;
    if (!old) at.y = std::max(at.y, int(view_h) - overlay_step(at) * int(lines) - overlay_pad(at) * 2 - at.em_px / 2);
    return at;
}

void perf_overlay_draw(std::vector<std::uint8_t>& out, std::uint32_t view_w, std::uint32_t view_h, const std::vector<std::string>& lines,
                       const PerfOverlayPlace& at) {
    if (lines.empty() || !view_w || !view_h) return;
    if (out.size() != std::size_t(view_w) * view_h * 4) out.assign(std::size_t(view_w) * view_h * 4, 0);
    const int pad = overlay_pad(at);
    const int step = overlay_step(at);
    int wide = 0;
    for (const std::string& l : lines) wide = std::max(wide, draw::text_w_em(l, at.em_px, 0.0f));
    draw::fill_a_c(out, view_w, view_h, at.x, at.y, at.x + wide + pad * 2, at.y + step * int(lines.size()) + pad * 2, 6, 10, 16, 165);
    int y = at.y + pad;
    for (const std::string& l : lines) {
        draw::text_em(out, view_w, view_h, at.x + pad, y, l, at.em_px, 0.0f, 190, 245, 205);
        y += step;
    }
}

}
