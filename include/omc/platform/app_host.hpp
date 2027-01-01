#pragma once

#include <functional>
#include <string>
#include <vector>

#include "omc/platform/touch_gestures.hpp"

namespace omc::platform {

struct HostKey {
    int code = 0;
    bool down = false;
    bool repeat = false;
    bool shift = false, ctrl = false, alt = false;
};

void* host_window();
void host_window_size(int& w, int& h);
bool host_wait_for_surface();
void host_pump(int timeout_ms);
bool host_quit_requested();
bool host_paused();
void host_on_surface_lost(std::function<void()> fn);
void host_on_background(std::function<void()> fn);

TouchFrame host_touch_frame(double now_ms);
std::vector<HostKey> host_take_keys();

std::string host_internal_dir();
std::string host_external_dir();
std::string host_launch_args();

int host_dialog(const std::string& title, const std::string& message, const std::string& yes, const std::string& no);
std::string host_clipboard();
std::string host_data_folder();
bool host_open_importer(const std::string& reason);
void host_loading(int percent);
void host_loading_layer(int id, int x, int y, int w, int h, int view_w, int view_h, const unsigned char* rgba);
void host_detach_worker();
void host_detach_thread();

struct HostInsets {
    int left = 0, top = 0, right = 0, bottom = 0;
    int corner = 0;
};
HostInsets host_safe_insets();
float host_px_per_dp();
bool host_battery_celsius(double& celsius);
int host_thermal_status();
double host_native_heap_mb();
bool host_debuggable();
bool host_mobile();

void host_frame_work(double work_ms);
void host_multicast(bool on);

class MulticastHold {
public:
    MulticastHold() = default;
    ~MulticastHold() { set(false); }
    MulticastHold(const MulticastHold&) = delete;
    MulticastHold& operator=(const MulticastHold&) = delete;
    void set(bool on) {
        if (on == on_) return;
        on_ = on;
        host_multicast(on);
    }

private:
    bool on_ = false;
};

}
