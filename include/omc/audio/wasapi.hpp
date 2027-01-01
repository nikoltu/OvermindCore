#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>

#include "omc/audio/device_loop.hpp"

namespace omc::audio {

class WasapiSink {
public:
    using FillFn = std::function<void(std::int16_t* out, std::size_t frames)>;

    explicit WasapiSink(DeviceLoop::MakeFn make = {});
    ~WasapiSink();
    WasapiSink(const WasapiSink&) = delete;
    WasapiSink& operator=(const WasapiSink&) = delete;

    bool start(FillFn fill);

    void stop();

    bool active() const;
    std::uint32_t rate() const;
    std::uint64_t heard_frames() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
