#pragma once

#include <vulkan/vulkan_core.h>

#include "omc/platform/app_window.hpp"

namespace omc::platform {

const char* host_surface_extension();
VkSurfaceKHR host_create_surface(VkInstance instance, const NativeHandle& handle);

}
