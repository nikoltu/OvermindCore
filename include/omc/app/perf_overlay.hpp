#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace omc::app {

enum class PerfMetric { Fps, Frame, Native, Gpu, Input, Sim, Loading, Memory, Temperature, Units, Resolution, Count };
inline constexpr std::size_t kPerfMetricCount = std::size_t(PerfMetric::Count);
inline constexpr char kPerfOverlayKey[] = "perf.overlay";

struct PerfMetricInfo {
    PerfMetric metric;
    const char* id;
    const char* key;
    const char* name;
    const char* hint;
    bool on_by_default;
    bool available;
};

const std::array<PerfMetricInfo, kPerfMetricCount>& perf_metrics();

struct PerfOverlayOptions {
    using Get = std::function<std::string(const std::string&)>;
    bool on = false;
    std::array<bool, kPerfMetricCount> show{};
    bool shows(PerfMetric m) const { return on && show[std::size_t(m)]; }
};

bool perf_metric_on(const PerfOverlayOptions::Get& get, const PerfMetricInfo& m);
PerfOverlayOptions perf_overlay_options(const PerfOverlayOptions::Get& get);
std::vector<std::string> perf_overlay_keys();

struct PerfFrame {
    double frame_ms = 0.0;
    double wait_ms = 0.0;
    std::optional<double> gpu_ms;
    std::optional<double> input_ms;
    double sim_ms = 0.0;
    int sim_ticks = 0;
};

struct PerfSystem {
    std::optional<double> process_mb;
    std::optional<double> private_mb;
    std::optional<double> heap_mb;
    std::optional<double> battery_c;
    std::optional<int> thermal_status;
    std::optional<std::size_t> units;
    std::optional<std::size_t> drawn;
    std::uint32_t width = 0, height = 0;
    int scene_pct = 100;
};

class PerfOverlay {
public:
    static constexpr double kSmoothMs = 500.0;
    static constexpr double kWorstMs = 1000.0;
    static constexpr double kTextMs = 250.0;

    void configure(const PerfOverlayOptions& options);
    const PerfOverlayOptions& options() const { return options_; }
    void frame(double now_ms, const PerfFrame& f);
    void storage(double now_ms, bool loading, std::uint64_t bytes_total);
    void system(const PerfSystem& s) { system_ = s; }
    const std::vector<std::string>& lines(double now_ms);

private:
    struct Timed {
        double at = 0.0;
        PerfFrame f;
    };
    struct Bytes {
        double at = 0.0;
        std::uint64_t total = 0;
    };
    void rebuild(double now_ms);

    PerfOverlayOptions options_;
    std::deque<Timed> frames_;
    std::deque<Bytes> bytes_;
    PerfSystem system_;
    bool loading_ = false;
    double load_start_ms_ = 0.0;
    std::uint64_t load_start_bytes_ = 0;
    double last_load_ms_ = 0.0;
    std::uint64_t last_load_bytes_ = 0;
    std::vector<std::string> lines_;
    double text_at_ = 0.0;
    bool text_ready_ = false;
};

struct PerfOverlayPlace {
    int x = 0, y = 0;
    int em_px = 12;
};

PerfOverlayPlace perf_overlay_place(std::uint32_t view_h, float ui_scale, float px_per_dp, int safe_left, int safe_top, int below);
std::vector<std::string> perf_overlay_strip(const std::vector<std::string>& lines);
void perf_overlay_fit(PerfOverlayPlace& at, const std::string& line, int room);
PerfOverlayPlace perf_overlay_at_foot(PerfOverlayPlace at, std::uint32_t view_h, std::size_t lines);
void perf_overlay_draw(std::vector<std::uint8_t>& out, std::uint32_t view_w, std::uint32_t view_h, const std::vector<std::string>& lines,
                       const PerfOverlayPlace& at);

}
