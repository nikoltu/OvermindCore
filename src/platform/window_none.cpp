#include "omc/platform/app_window.hpp"
#include "omc/platform/window_surface.hpp"

namespace omc::platform {

bool host_wait_for_window() { return true; }

std::unique_ptr<AppWindow> host_open_window(WindowKind, int, int, std::string& error) {
    error = "this build has no window system";
    return nullptr;
}

void host_hide_cursor(bool) {}

const char* host_surface_extension() { return ""; }

VkSurfaceKHR host_create_surface(VkInstance, const NativeHandle&) { return VK_NULL_HANDLE; }

}
