#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace omc::app {

class FrameMonitor {
public:
    struct Options {
        std::size_t keep = 3600;
        std::size_t worst = 20;
        std::size_t stages = 16;
        int after_selection = 3;
    };
    struct Frame {
        std::uint64_t number = 0;
        double start_ms = 0.0;
        double wall_ms = 0.0;
        std::vector<std::pair<std::uint32_t, float>> stages;
        std::vector<std::pair<std::uint32_t, float>> counts;
        int selected_before = 0;
        int selected = 0;
        int since_selection = -1;
        bool skipped = false;
    };

    FrameMonitor() : FrameMonitor(Options{}) {}
    explicit FrameMonitor(const Options& options);

    void stage(const char* name, double ms, double now_ms);
    void count(const char* name, double value);
    void selection(const std::vector<std::uint32_t>& ids);
    void no_selection();
    void tick(double now_ms);
    void resume(double now_ms);
    void finish();

    const std::vector<Frame>& worst() const { return worst_; }
    const std::vector<Frame>& worst_selection() const { return worst_selection_; }
    std::size_t kept() const { return ring_.size(); }
    std::uint64_t frames() const { return closed_; }
    bool take_changed();
    float stage_ms(const Frame& frame, const std::string& name) const;
    std::string report() const;

private:
    struct Names {
        std::vector<std::string> list;
        std::unordered_map<const char*, std::uint32_t> known;
        std::uint32_t id(const char* name);
    };
    static void add(std::vector<std::pair<std::uint32_t, float>>& to, std::uint32_t id, double value);
    void close(Frame& frame);
    bool keep_worst(std::vector<Frame>& list, const Frame& frame) const;

    Options opt_;
    Names stage_names_, count_names_;
    std::vector<Frame> ring_;
    std::size_t next_ = 0;
    std::vector<Frame> worst_, worst_selection_;
    Frame cur_, prev_;
    bool prev_open_ = false;
    bool ticked_ = false;
    bool changed_ = false;
    double first_ms_ = 0.0;
    double boundary_ms_ = 0.0;
    double resumed_ms_ = 0.0;
    std::uint64_t number_ = 0;
    std::uint64_t closed_ = 0;
    std::uint64_t selection_hash_ = 0;
    int selection_size_ = -1;
    int since_selection_ = -1;
};

std::string frame_monitor_path(const std::string& setting, const std::string& config_file);
bool start_frame_monitor(const std::string& setting, const std::string& config_file);
void stop_frame_monitor();
FrameMonitor* frame_monitor();

}
