#include "omc/audio/wasapi.hpp"

#include "omc/audio/device_loop.hpp"

#include <atomic>
#include <cstdlib>
#include <string>
#include <vector>

#if defined(_WIN32) || defined(__ANDROID__)

namespace omc::audio {

namespace {

bool device_old() {
    const char* v = std::getenv("OMC_AUDIO_DEVICE_OLD");
    return v && *v && *v != '0';
}

}

}

#endif

#if defined(_WIN32)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <mmreg.h>

namespace omc::audio {

namespace {

const GUID kSubtypePcm = {0x00000001, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
const GUID kSubtypeFloat = {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};

bool is_float_format(const WAVEFORMATEX* wfx) {
    if (wfx->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) return true;
    if (wfx->wFormatTag == WAVE_FORMAT_EXTENSIBLE) {
        const WAVEFORMATEXTENSIBLE* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(wfx);
        return IsEqualGUID(ext->SubFormat, kSubtypeFloat);
    }
    return false;
}

bool is_pcm_format(const WAVEFORMATEX* wfx) {
    if (wfx->wFormatTag == WAVE_FORMAT_PCM) return true;
    if (wfx->wFormatTag == WAVE_FORMAT_EXTENSIBLE) {
        const WAVEFORMATEXTENSIBLE* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(wfx);
        return IsEqualGUID(ext->SubFormat, kSubtypePcm);
    }
    return false;
}

class DefaultWatch final : public IMMNotificationClient {
public:
    std::atomic<bool> changed{false};

    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        if (IsEqualIID(iid, __uuidof(IUnknown)) || IsEqualIID(iid, __uuidof(IMMNotificationClient))) {
            *out = static_cast<IMMNotificationClient*>(this);
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override {
        if (flow == eRender && role == eConsole) changed.store(true);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }
};

std::wstring device_id(IMMDevice* d) {
    LPWSTR id = nullptr;
    if (!d || FAILED(d->GetId(&id)) || !id) return {};
    std::wstring out(id);
    CoTaskMemFree(id);
    return out;
}

struct OutputDevice {
    IMMDeviceEnumerator* enumerator = nullptr;
    IMMDevice* device = nullptr;
    IAudioClient* client = nullptr;
    IAudioRenderClient* render = nullptr;
    IAudioClock* clock = nullptr;
    UINT64 clock_rate = 0;
    WAVEFORMATEX* mix = nullptr;
    bool fmt_float = false;
    int channels = 0;
    int bits = 0;
    std::uint32_t rate = 0;
    UINT32 buf_frames = 0;
    DefaultWatch watch;
    bool watching = false;

    bool open(std::uint32_t wanted_rate) {
        HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                      __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&enumerator));
        if (FAILED(hr) || !enumerator) return false;

        watch.changed.store(false);
        watching = !device_old() && SUCCEEDED(enumerator->RegisterEndpointNotificationCallback(&watch));

        hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
        if (FAILED(hr) || !device) return false;

        hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                              reinterpret_cast<void**>(&client));
        if (FAILED(hr) || !client) return false;

        hr = client->GetMixFormat(&mix);
        if (FAILED(hr) || !mix) return false;

        fmt_float = is_float_format(mix);
        const bool fmt_pcm = is_pcm_format(mix);
        channels = mix->nChannels;
        bits = mix->wBitsPerSample;
        if (channels < 1 || (!fmt_float && !fmt_pcm) || (fmt_pcm && bits != 16 && bits != 32)) return false;

        DWORD flags = 0;
        if (wanted_rate && mix->nSamplesPerSec != wanted_rate) {
            mix->nSamplesPerSec = wanted_rate;
            mix->nAvgBytesPerSec = wanted_rate * mix->nBlockAlign;
            flags = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        }
        rate = mix->nSamplesPerSec;

        const REFERENCE_TIME buf_dur = 2000000;
        hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, buf_dur, 0, mix, nullptr);
        if (FAILED(hr)) return false;

        hr = client->GetBufferSize(&buf_frames);
        if (FAILED(hr) || buf_frames == 0) return false;

        hr = client->GetService(__uuidof(IAudioRenderClient), reinterpret_cast<void**>(&render));
        if (FAILED(hr) || !render) return false;

        if (FAILED(client->GetService(__uuidof(IAudioClock), reinterpret_cast<void**>(&clock))) || !clock || FAILED(clock->GetFrequency(&clock_rate)))
            clock_rate = 0;

        return SUCCEEDED(client->Start());
    }

    double played() const {
        UINT64 at = 0, seen = 0;
        LARGE_INTEGER now, unit;
        if (!clock || !clock_rate || clock->GetPosition(&at, &seen) != S_OK) return -1.0;
        double seconds = double(at) / double(clock_rate);
        if (at > 0 && QueryPerformanceCounter(&now) && QueryPerformanceFrequency(&unit)) {
            const double late = double(now.QuadPart) / double(unit.QuadPart) - double(seen) * 1.0e-7;
            if (late > 0.0 && late < 0.1) seconds += late;
        }
        return seconds * double(rate);
    }

    bool default_moved() {
        if (!watch.changed.exchange(false)) return false;
        IMMDevice* now = nullptr;
        if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &now)) || !now) return false;
        const std::wstring now_id = device_id(now);
        now->Release();
        return !now_id.empty() && now_id != device_id(device);
    }

    void close() {
        if (client) client->Stop();
        if (watching) enumerator->UnregisterEndpointNotificationCallback(&watch);
        watching = false;
        if (mix) { CoTaskMemFree(mix); mix = nullptr; }
        if (clock) { clock->Release(); clock = nullptr; }
        clock_rate = 0;
        if (render) { render->Release(); render = nullptr; }
        if (client) { client->Release(); client = nullptr; }
        if (device) { device->Release(); device = nullptr; }
        if (enumerator) { enumerator->Release(); enumerator = nullptr; }
    }
};

class WasapiBackend final : public OutputBackend {
public:
    WasapiBackend() : com_(SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) {}
    ~WasapiBackend() override {
        dev_.close();
        if (com_) CoUninitialize();
    }

    bool open(std::uint32_t wanted_rate, const PullFn& pull) override {
        pull_ = pull;
        return dev_.open(wanted_rate);
    }
    std::uint32_t rate() const override { return dev_.rate; }
    void close() override { dev_.close(); }
    std::uint32_t pump_interval_ms() const override { return 10; }
    double played_frames() override { return dev_.played(); }

    PumpResult pump() override {
        if (dev_.default_moved()) return PumpResult::Moved;
        UINT32 padding = 0;
        if (FAILED(dev_.client->GetCurrentPadding(&padding))) return PumpResult::Lost;
        const UINT32 avail = (dev_.buf_frames > padding) ? (dev_.buf_frames - padding) : 0;
        if (avail == 0) return PumpResult::Ok;

        BYTE* out = nullptr;
        if (FAILED(dev_.render->GetBuffer(avail, &out)) || !out) return PumpResult::Lost;

        scratch_.assign(std::size_t(avail) * 2, std::int16_t(0));
        pull_(scratch_.data(), avail);

        for (UINT32 f = 0; f < avail; ++f) {
            const std::int16_t l = scratch_[std::size_t(f) * 2 + 0];
            const std::int16_t r = scratch_[std::size_t(f) * 2 + 1];
            for (int c = 0; c < dev_.channels; ++c) {
                double s;
                if (dev_.channels == 1)
                    s = (double(l) + double(r)) * 0.5;
                else
                    s = (c == 0) ? double(l) : (c == 1 ? double(r) : 0.0);

                const std::size_t idx = std::size_t(f) * std::size_t(dev_.channels) + std::size_t(c);
                if (dev_.fmt_float) {
                    reinterpret_cast<float*>(out)[idx] = float(s / 32768.0);
                } else if (dev_.bits == 16) {
                    reinterpret_cast<std::int16_t*>(out)[idx] =
                        std::int16_t(s < -32768.0 ? -32768.0 : (s > 32767.0 ? 32767.0 : s));
                } else {
                    double v = s * 65536.0;
                    if (v > 2147483647.0) v = 2147483647.0;
                    if (v < -2147483648.0) v = -2147483648.0;
                    reinterpret_cast<std::int32_t*>(out)[idx] = std::int32_t(v);
                }
            }
        }
        if (FAILED(dev_.render->ReleaseBuffer(avail, 0))) return PumpResult::Lost;
        return PumpResult::Played;
    }

private:
    bool com_;
    OutputDevice dev_;
    PullFn pull_;
    std::vector<std::int16_t> scratch_;
};

std::unique_ptr<OutputBackend> make_backend() { return std::make_unique<WasapiBackend>(); }

bool output_paused() { return false; }

}

}

#elif defined(__ANDROID__)

#include <aaudio/AAudio.h>
#include <time.h>

#include <algorithm>
#include <chrono>
#include <thread>

#include "omc/platform/app_host.hpp"

namespace omc::audio {

namespace {

class AAudioBackend final : public OutputBackend {
public:
    ~AAudioBackend() override { close(); }

    bool open(std::uint32_t wanted_rate, const PullFn& pull) override {
        pull_ = pull;
        lost_.store(false);
        played_.store(false);
        AAudioStreamBuilder* b = nullptr;
        if (AAudio_createStreamBuilder(&b) != AAUDIO_OK) return false;
        AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_I16);
        AAudioStreamBuilder_setChannelCount(b, 2);
        if (wanted_rate) AAudioStreamBuilder_setSampleRate(b, int32_t(wanted_rate));
        AAudioStreamBuilder_setPerformanceMode(b, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
        AAudioStreamBuilder_setDataCallback(b, &AAudioBackend::on_data, this);
        if (!device_old()) AAudioStreamBuilder_setErrorCallback(b, &AAudioBackend::on_error, this);
        const aaudio_result_t r = AAudioStreamBuilder_openStream(b, &stream_);
        AAudioStreamBuilder_delete(b);
        if (r != AAUDIO_OK || !stream_) {
            stream_ = nullptr;
            return false;
        }
        rate_ = std::uint32_t(AAudioStream_getSampleRate(stream_));
        if (AAudioStream_requestStart(stream_) != AAUDIO_OK) {
            close();
            return false;
        }
        return true;
    }
    std::uint32_t rate() const override { return rate_; }
    PumpResult pump() override {
        if (lost_.load()) return PumpResult::Lost;
        return played_.exchange(false) ? PumpResult::Played : PumpResult::Ok;
    }
    void close() override {
        if (!stream_) return;
        AAudioStream_requestStop(stream_);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        AAudioStream_close(stream_);
        stream_ = nullptr;
    }
    std::uint32_t pump_interval_ms() const override { return 100; }
    double played_frames() override {
        int64_t frame = 0, at = 0;
        if (!stream_) return -1.0;
        if (AAudioStream_getTimestamp(stream_, CLOCK_MONOTONIC, &frame, &at) != AAUDIO_OK) return double(AAudioStream_getFramesRead(stream_));
        timespec now{};
        clock_gettime(CLOCK_MONOTONIC, &now);
        const double late = double(now.tv_sec) + double(now.tv_nsec) * 1.0e-9 - double(at) * 1.0e-9;
        return double(frame) + std::max(0.0, late) * double(rate_);
    }

private:
    static aaudio_data_callback_result_t on_data(AAudioStream*, void* user, void* audio, int32_t frames) {
        auto* self = static_cast<AAudioBackend*>(user);
        self->pull_(static_cast<std::int16_t*>(audio), std::size_t(frames));
        self->played_.store(true);
        return AAUDIO_CALLBACK_RESULT_CONTINUE;
    }
    static void on_error(AAudioStream*, void* user, aaudio_result_t) { static_cast<AAudioBackend*>(user)->lost_.store(true); }

    AAudioStream* stream_ = nullptr;
    std::uint32_t rate_ = 0;
    PullFn pull_;
    std::atomic<bool> lost_{false};
    std::atomic<bool> played_{false};
};

std::unique_ptr<OutputBackend> make_backend() { return std::make_unique<AAudioBackend>(); }

bool output_paused() { return platform::host_paused(); }

}

}

#endif

namespace omc::audio {

namespace {

DeviceLoop::Options output_options() {
    DeviceLoop::Options o;
#if defined(_WIN32) || defined(__ANDROID__)
    o.wait_for_first_device = !device_old();
    if (device_old()) o.edge_ms = 0;
    o.paused = &output_paused;
#endif
    return o;
}

DeviceLoop::MakeFn output_backend() {
#if defined(_WIN32) || defined(__ANDROID__)
    return &make_backend;
#else
    return {};
#endif
}

}

struct WasapiSink::Impl {
    explicit Impl(DeviceLoop::MakeFn make) : loop(std::move(make), output_options()) {}
    DeviceLoop loop;
};

WasapiSink::WasapiSink(DeviceLoop::MakeFn make) {
    if (!make) make = output_backend();
    if (make) impl_.reset(new Impl(std::move(make)));
}
WasapiSink::~WasapiSink() { stop(); }
bool WasapiSink::start(FillFn fill) { return impl_ && impl_->loop.start(std::move(fill)); }
void WasapiSink::stop() {
    if (impl_) impl_->loop.stop();
}
bool WasapiSink::active() const { return impl_ && impl_->loop.active(); }
std::uint32_t WasapiSink::rate() const { return impl_ ? impl_->loop.rate() : 0; }
std::uint64_t WasapiSink::heard_frames() const { return impl_ ? impl_->loop.heard_frames() : 0; }

}
