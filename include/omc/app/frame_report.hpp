#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <utility>
#include <vector>

namespace omc::app {

class FrontEnd;

class FrameReport {
public:
    static constexpr double kSteadyMs = 16.7;
    static constexpr double kLateMs = 33.0;

    struct Options {
        std::size_t gpu_behind = 1;
        double settle_ms = 1000.0;
        std::size_t stages = 3;
    };
    struct Part {
        std::string name;
        double ms = 0.0;
    };
    struct Row {
        std::string window;
        std::size_t frames = 0;
        double mean_ms = 0.0, p99_ms = 0.0, max_ms = 0.0, settled_max_ms = 0.0;
        double over_steady_pct = 0.0, over_late_pct = 0.0;
        double work_p99_ms = 0.0, wait_ms = 0.0;
        std::vector<Part> stages;
        std::size_t gpu_frames = 0;
        double gpu_ms = 0.0;
        std::vector<Part> passes;
        double storage_bytes = 0.0, files = 0.0;
        double pictures = 0.0, picture_bytes = 0.0, decoded = 0.0, panel_bytes = 0.0;
        std::size_t openings = 0;
        double first_ms = 0.0, last_picture_ms = 0.0;
    };
    struct Opening {
        std::string window, from;
        double at_ms = 0.0;
        double first_ms = 0.0, last_picture_ms = 0.0, slowest_ms = 0.0;
        double storage_bytes = 0.0, files = 0.0, pictures = 0.0;
        bool settled = false;
    };

    FrameReport() : FrameReport(Options{}) {}
    explicit FrameReport(const Options& options);

    void window(const std::string& name);
    void part(const std::string& name) { part_ = name; }
    void hold() { cur_.held = true; }
    void stage(const char* name, double ms, double now_ms);
    void count(const char* name, double value);
    void tick(double now_ms);
    void resume(double now_ms);
    void finish();
    bool take_left();
    bool take_idle();

    std::vector<Row> rows() const;
    const std::vector<Opening>& openings() const { return openings_; }
    std::string table() const;

private:
    using Sums = std::vector<std::pair<std::string, double>>;
    struct Frame {
        std::size_t window = 0;
        std::size_t opening = 0;
        double wall_ms = 0.0, wait_ms = 0.0, gpu_ms = 0.0;
        double storage_bytes = 0.0, files = 0.0;
        double pictures = 0.0, picture_bytes = 0.0, decoded = 0.0, panel_bytes = 0.0;
        double waiting = 0.0;
        Sums stages, passes;
        bool gpu = false, held = false, skipped = false, settling = false;
    };
    struct Window {
        std::string name;
        std::vector<float> wall, work;
        std::size_t over_steady = 0, over_late = 0, gpu_frames = 0;
        double settled_max_ms = 0.0;
        Frame sum;
    };
    struct Span {
        double start = 0.0, end = 0.0;
    };

    static void add(Sums& to, const std::string& name, double ms);
    std::size_t window_id(const std::string& name);
    void place(Frame& frame, double start_ms, double now_ms);
    void close(const Frame& frame);

    Options opt_;
    std::vector<Window> windows_;
    std::vector<Opening> openings_;
    std::deque<Frame> pending_;
    std::vector<Span> spans_;
    Frame cur_, before_shown_;
    std::string base_ = "Starting", part_, asked_, shown_;
    double asked_ms_ = 0.0, opened_ms_ = 0.0, quiet_ms_ = 0.0;
    double first_ms_ = 0.0, boundary_ms_ = 0.0, before_ms_ = 0.0, resumed_ms_ = 0.0;
    std::size_t closed_window_ = 0;
    bool closed_any_ = false, ticked_ = false, left_ = false, idle_ = false;
};

std::string frame_report_path(const std::string& setting, const std::string& config_file, bool beside);
bool start_frame_report(const std::string& config_file, std::size_t gpu_behind);
void stop_frame_report();
void frame_report_window(FrontEnd& fe);

}
