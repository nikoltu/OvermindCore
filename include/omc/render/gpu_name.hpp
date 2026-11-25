#pragma once

#include <mutex>
#include <string>

namespace omc::render {

// The description of the graphics device the renderer picked. Empty until a device is chosen (a headless run never
// chooses one). The Options screen shows it next to the Display heading.
inline std::string& gpu_name_storage() {
    static std::string name;
    return name;
}

inline std::mutex& gpu_name_mutex() {
    static std::mutex m;
    return m;
}

inline void set_gpu_name(const std::string& name) {
    std::lock_guard<std::mutex> lock(gpu_name_mutex());
    gpu_name_storage() = name;
}

inline std::string gpu_name() {
    std::lock_guard<std::mutex> lock(gpu_name_mutex());
    return gpu_name_storage();
}

}  // namespace omc::render
