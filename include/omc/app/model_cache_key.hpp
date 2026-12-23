#pragma once

#include <cstdint>
#include <cstdlib>

#include "omc/formats/m3.hpp"

namespace omc::app {

inline std::uint64_t model_cache_key(const formats::Model* m) {
    static const bool old = std::getenv("OMC_MODEL_KEY_OLD") != nullptr;
    if (!m) return 0;
    return old ? std::uint64_t(reinterpret_cast<std::uintptr_t>(m)) : m->identity.value();
}

}
