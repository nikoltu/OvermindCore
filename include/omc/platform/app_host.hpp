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

TouchFrame host_touch_frame(double now_ms);
std::vector<HostKey> host_take_keys();

std::string host_internal_dir();
std::string host_external_dir();
std::string host_launch_args();

int host_dialog(const std::string& title, const std::string& message, const std::string& yes, const std::string& no);
std::string host_clipboard();

}
