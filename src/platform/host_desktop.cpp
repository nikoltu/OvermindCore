#include "omc/platform/app_host.hpp"
#include "omc/platform/touch_input.hpp"

namespace omc::platform {

const ControlMode kDefaultControlMode = ControlMode::KeyboardMouse;

bool host_mobile() { return false; }
bool host_debuggable() { return false; }

void host_window_size(int& w, int& h) { w = h = 0; }
HostInsets host_safe_insets() { return {}; }
float host_px_per_dp() { return 0.0f; }

std::string host_data_folder() { return {}; }
std::string host_external_dir() { return {}; }
bool host_open_importer(const std::string&) { return false; }

bool host_battery_celsius(double&) { return false; }
int host_thermal_status() { return -1; }
double host_native_heap_mb() { return 0.0; }

void host_frame_work(double) {}
void host_multicast(bool) {}
void host_on_background(std::function<void()>) {}

}
