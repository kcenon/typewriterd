#include "platform/windows/win_audio_backend.hpp"

#include "platform/windows/win_l10n.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <initguid.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <avrt.h>
#include <devicetopology.h>
#include <propkeydef.h>
#include <functiondiscoverykeys_devpkey.h>
#include <ks.h>
#include <ksmedia.h>
#include <propvarutil.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <functional>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace typewriter::win {
namespace {

using Microsoft::WRL::ComPtr;

constexpr uint32_t kMinScratchFrames = 4096;

struct PropVariantGuard {
    PROPVARIANT pv{};
    PropVariantGuard() { PropVariantInit(&pv); }
    ~PropVariantGuard() { PropVariantClear(&pv); }
    PropVariantGuard(const PropVariantGuard&) = delete;
    PropVariantGuard& operator=(const PropVariantGuard&) = delete;
};

struct CoTaskMemWaveFormatGuard {
    WAVEFORMATEX* ptr = nullptr;
    ~CoTaskMemWaveFormatGuard() {
        if (ptr) {
            CoTaskMemFree(ptr);
            ptr = nullptr;
        }
    }
    CoTaskMemWaveFormatGuard() = default;
    CoTaskMemWaveFormatGuard(const CoTaskMemWaveFormatGuard&) = delete;
    CoTaskMemWaveFormatGuard& operator=(const CoTaskMemWaveFormatGuard&) = delete;
};

std::string query_device_friendly_name(IMMDevice* device) {
    if (!device) {
        return "Default Output";
    }
    ComPtr<IPropertyStore> store;
    if (FAILED(device->OpenPropertyStore(STGM_READ, &store)) || !store) {
        return "Default Output";
    }
    PropVariantGuard var;
    if (SUCCEEDED(store->GetValue(PKEY_Device_FriendlyName, &var.pv)) &&
        var.pv.vt == VT_LPWSTR && var.pv.pwszVal) {
        std::string s = wide_to_utf8(var.pv.pwszVal);
        if (!s.empty()) {
            return s;
        }
    }
    return "Default Output";
}

std::string query_device_uid(IMMDevice* device, const std::string& fallback_name) {
    if (!device) {
        return fallback_name;
    }
    LPWSTR id_w = nullptr;
    if (SUCCEEDED(device->GetId(&id_w)) && id_w) {
        std::string uid = wide_to_utf8(id_w);
        CoTaskMemFree(id_w);
        if (!uid.empty()) {
            return uid;
        }
    }
    return fallback_name;
}

bool query_is_internal_jack(IMMDevice* device, bool& known_out) {
    known_out = false;
    if (!device) {
        return false;
    }
    ComPtr<IDeviceTopology> topo;
    if (FAILED(device->Activate(__uuidof(IDeviceTopology), CLSCTX_ALL, nullptr,
                                reinterpret_cast<void**>(topo.GetAddressOf()))) || !topo) {
        return false;
    }
    ComPtr<IConnector> conn;
    if (FAILED(topo->GetConnector(0, &conn)) || !conn) {
        return false;
    }
    ComPtr<IConnector> peer;
    if (FAILED(conn->GetConnectedTo(&peer)) || !peer) {
        return false;
    }
    ComPtr<IPart> part;
    if (FAILED(peer.As(&part)) || !part) {
        return false;
    }
    ComPtr<IKsJackDescription> jack_desc;
    if (FAILED(part->Activate(CLSCTX_ALL, __uuidof(IKsJackDescription),
                              reinterpret_cast<void**>(jack_desc.GetAddressOf()))) || !jack_desc) {
        return false;
    }
    UINT count = 0;
    if (FAILED(jack_desc->GetJackCount(&count)) || count == 0) {
        return false;
    }
    bool saw_valid = false;
    for (UINT i = 0; i < count; ++i) {
        KSJACK_DESCRIPTION desc{};
        if (SUCCEEDED(jack_desc->GetJackDescription(i, &desc))) {
            saw_valid = true;
            if (desc.GeoLocation == eGeoLocInsideMobileLid ||
                desc.GeoLocation == eGeoLocATAPI ||
                desc.ConnectionType == eConnTypeAtapiInternal) {
                known_out = true;
                return true;
            }
            // External physical jacks (rear/front/side 3.5mm, HDMI, RCA, optical) are not built-in speakers.
            if (desc.GeoLocation == eGeoLocRear ||
                desc.GeoLocation == eGeoLocFront ||
                desc.GeoLocation == eGeoLocLeft ||
                desc.GeoLocation == eGeoLocRight ||
                desc.GeoLocation == eGeoLocRearPanel ||
                desc.GeoLocation == eGeoLocHDMI ||
                desc.ConnectionType == eConnType3Point5mm ||
                desc.ConnectionType == eConnTypeRCA ||
                desc.ConnectionType == eConnTypeOptical) {
                known_out = true;
                return false;
            }
        }
    }
    if (saw_valid) {
        known_out = true;
    }
    return false;
}

bool query_is_builtin_speaker(IMMDevice* device, const std::string& friendly_name) {
    if (!device) {
        return false;
    }
    ComPtr<IPropertyStore> store;
    DWORD form_factor = UnknownFormFactor;
    if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, &store)) && store) {
        PropVariantGuard ff;
        if (SUCCEEDED(store->GetValue(PKEY_AudioEndpoint_FormFactor, &ff.pv)) &&
            ff.pv.vt == VT_UI4) {
            form_factor = ff.pv.ulVal;
        }
    }

    if (form_factor == Headphones || form_factor == Headset ||
        form_factor == DigitalAudioDisplayDevice || form_factor == SPDIF ||
        form_factor == LineLevel) {
        return false;
    }

    bool jack_known = false;
    const bool jack_internal = query_is_internal_jack(device, jack_known);
    if (jack_known) {
        return jack_internal && (form_factor == Speakers || form_factor == UnknownFormFactor);
    }

    if (form_factor != Speakers) {
        return false;
    }

    std::string lower;
    lower.reserve(friendly_name.size());
    for (char c : friendly_name) {
        lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    if (lower.find("headphone") != std::string::npos ||
        lower.find("headset") != std::string::npos ||
        lower.find("airpods") != std::string::npos ||
        lower.find("bluetooth") != std::string::npos ||
        lower.find("usb") != std::string::npos ||
        lower.find("hdmi") != std::string::npos ||
        lower.find("displayport") != std::string::npos) {
        return false;
    }
    return lower.find("speaker") != std::string::npos ||
           lower.find("internal") != std::string::npos ||
           lower.find("built-in") != std::string::npos ||
           lower.find("realtek") != std::string::npos;
}

bool is_float_format(const WAVEFORMATEX* wf) noexcept {
    if (!wf) {
        return false;
    }
    if (wf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT && wf->wBitsPerSample == 32) {
        return true;
    }
    if (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
        wf->cbSize >= (sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX))) {
        const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(wf);
        return ext->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT && wf->wBitsPerSample == 32;
    }
    return false;
}

bool is_pcm16_format(const WAVEFORMATEX* wf) noexcept {
    if (!wf) {
        return false;
    }
    if (wf->wFormatTag == WAVE_FORMAT_PCM && wf->wBitsPerSample == 16) {
        return true;
    }
    if (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
        wf->cbSize >= (sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX))) {
        const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(wf);
        return ext->SubFormat == KSDATAFORMAT_SUBTYPE_PCM && wf->wBitsPerSample == 16;
    }
    return false;
}

class DeviceNotificationClient final : public IMMNotificationClient {
public:
    using Callback = std::function<void()>;

    explicit DeviceNotificationClient(Callback cb) : cb_(std::move(cb)) {}

    ULONG STDMETHODCALLTYPE AddRef() override {
        return static_cast<ULONG>(ref_count_.fetch_add(1, std::memory_order_relaxed) + 1);
    }

    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG next =
            static_cast<ULONG>(ref_count_.fetch_sub(1, std::memory_order_acq_rel) - 1);
        if (next == 0) {
            delete this;
        }
        return next;
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IMMNotificationClient)) {
            *ppv = static_cast<IMMNotificationClient*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override {
        notify();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override {
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override {
        notify();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow,
                                                     ERole role,
                                                     LPCWSTR) override {
        if (flow == eRender && (role == eConsole || role == eMultimedia)) {
            notify();
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY key) override {
        if (key == PKEY_AudioEngine_DeviceFormat ||
            key == PKEY_AudioEndpoint_FormFactor ||
            key == PKEY_Device_FriendlyName) {
            notify();
        }
        return S_OK;
    }

private:
    void notify() {
        if (cb_) {
            cb_();
        }
    }

    std::atomic<long> ref_count_{1};
    Callback cb_;
};

}  // namespace

struct WindowsAudioBackend::Impl {
    AudioRenderHooks hooks{};
    std::vector<float> scratch_l;
    std::vector<float> scratch_r;

    HANDLE wake_event = nullptr;
    HANDLE buffer_ready_event = nullptr;
    std::thread audio_thread;

    std::mutex init_mutex;
    std::condition_variable init_cv;
    bool init_done = false;
    bool init_ok = false;
    std::string init_err;

    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<DeviceNotificationClient> notif_client;
    ComPtr<IMMDevice> device;
    ComPtr<IAudioClient> audio_client;
    ComPtr<IAudioRenderClient> render_client;

    uint32_t buffer_frame_count = 0;
    uint32_t mix_channels = 2;
    double mix_sample_rate = 48000.0;
    bool mix_is_float = true;
    bool mix_is_pcm16 = false;

    std::atomic<bool> initialized{false};
    std::atomic<bool> running{false};
    std::atomic<bool> wake_requested{false};
    std::atomic<bool> sleep_requested{false};
    std::atomic<bool> reconfig_requested{false};
    std::atomic<bool> stop_thread{false};

    std::atomic<uint32_t> idle_timeout_ms{15000};
    std::atomic<uint32_t> preferred_buffer_frames{128};
    std::chrono::steady_clock::time_point last_wake_time{};

    bool retry_reconfig_pending = false;
    bool start_after_retry = false;
    uint32_t retry_attempts = 0;
    uint32_t retry_backoff_ms = 250;
    std::chrono::steady_clock::time_point next_retry_time{};

    mutable std::mutex info_mutex;
    AudioDeviceInfo device_info{};

    void signal_wake() noexcept {
        if (wake_event) {
            SetEvent(wake_event);
        }
    }

    void release_stream() {
        if (audio_client && running.load(std::memory_order_relaxed)) {
            (void)audio_client->Stop();
        }
        running.store(false, std::memory_order_release);
        render_client.Reset();
        audio_client.Reset();
        device.Reset();
        buffer_frame_count = 0;
        {
            std::lock_guard<std::mutex> lock(info_mutex);
            device_info.active = false;
        }
    }

    void schedule_retry() noexcept {
        if (retry_attempts >= 6) {
            retry_reconfig_pending = false;
            return;
        }
        retry_reconfig_pending = true;
        next_retry_time = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(retry_backoff_ms);
        retry_backoff_ms = std::min(retry_backoff_ms * 2u, 2000u);
        ++retry_attempts;
    }

    bool configure_stream(std::string& err) {
        release_stream();

        if (!enumerator) {
            err = "IMMDeviceEnumerator not initialized";
            return false;
        }

        ComPtr<IMMDevice> dev;
        HRESULT hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &dev);
        if (FAILED(hr) || !dev) {
            hr = enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &dev);
        }
        if (FAILED(hr) || !dev) {
            err = "no active Windows audio output endpoint available";
            return false;
        }

        const std::string dev_name = query_device_friendly_name(dev.Get());
        const std::string dev_uid = query_device_uid(dev.Get(), dev_name);
        const bool is_speaker = query_is_builtin_speaker(dev.Get(), dev_name);

        ComPtr<IAudioClient3> client3;
        ComPtr<IAudioClient> client;
        hr = dev->Activate(__uuidof(IAudioClient3), CLSCTX_ALL, nullptr,
                           reinterpret_cast<void**>(client3.GetAddressOf()));
        if (SUCCEEDED(hr) && client3) {
            client = client3;
        } else {
            hr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                               reinterpret_cast<void**>(client.GetAddressOf()));
            if (FAILED(hr) || !client) {
                err = "IMMDevice::Activate(IAudioClient) failed";
                return false;
            }
        }

        CoTaskMemWaveFormatGuard mix_fmt;
        hr = client->GetMixFormat(&mix_fmt.ptr);
        if (FAILED(hr) || !mix_fmt.ptr) {
            err = "IAudioClient::GetMixFormat failed";
            return false;
        }

        const bool fmt_float = is_float_format(mix_fmt.ptr);
        const bool fmt_pcm16 = !fmt_float && is_pcm16_format(mix_fmt.ptr);
        if (!fmt_float && !fmt_pcm16) {
            err = "unsupported WASAPI mix format (expected Float32 or PCM16)";
            return false;
        }

        uint32_t negotiated_period = 0;
        bool stream_inited = false;
        bool hogged = false;

        if (client3) {
            UINT32 default_p = 0;
            UINT32 fundamental_p = 0;
            UINT32 min_p = 0;
            UINT32 max_p = 0;
            if (SUCCEEDED(client3->GetSharedModeEnginePeriod(
                    mix_fmt.ptr, &default_p, &fundamental_p, &min_p, &max_p)) &&
                min_p > 0 && max_p >= min_p) {
                const uint32_t pref = preferred_buffer_frames.load(std::memory_order_relaxed);
                uint32_t target = std::clamp(pref, min_p, max_p);
                if (fundamental_p > 0) {
                    const uint32_t rem = (target - min_p) % fundamental_p;
                    if (rem != 0) {
                        target = std::min(max_p, target + (fundamental_p - rem));
                    }
                }
                hr = client3->InitializeSharedAudioStream(
                    AUDCLNT_STREAMFLAGS_EVENTCALLBACK, target, mix_fmt.ptr, nullptr);
                if (SUCCEEDED(hr)) {
                    stream_inited = true;
                    negotiated_period = target;
                } else if (hr == AUDCLNT_E_DEVICE_IN_USE ||
                           hr == AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED) {
                    hogged = true;
                }
            }
        }

        if (!stream_inited && !hogged) {
            // Re-activate fresh client for standard Shared Mode fallback if IAudioClient3 failed.
            client.Reset();
            hr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                               reinterpret_cast<void**>(client.GetAddressOf()));
            if (FAILED(hr) || !client) {
                err = "IMMDevice::Activate fallback failed";
                return false;
            }
            hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                    AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                                    0,
                                    0,
                                    mix_fmt.ptr,
                                    nullptr);
            if (SUCCEEDED(hr)) {
                stream_inited = true;
            } else if (hr == AUDCLNT_E_DEVICE_IN_USE ||
                       hr == AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED) {
                hogged = true;
            }
        }

        if (hogged) {
            AudioDeviceInfo snap{};
            {
                std::lock_guard<std::mutex> lock(info_mutex);
                device_info.name = dev_name;
                device_info.uid = dev_uid;
                device_info.sample_rate = static_cast<double>(mix_fmt.ptr->nSamplesPerSec);
                device_info.buffer_frames = 0;
                device_info.active = false;
                device_info.is_builtin_speaker = is_speaker;
                device_info.hogged = true;
                snap = device_info;
            }
            if (hooks.on_device_changed) {
                hooks.on_device_changed(hooks.context, snap);
            }
            err = "audio output device is locked in exclusive mode";
            return false;
        }

        if (!stream_inited) {
            err = "IAudioClient::Initialize failed";
            return false;
        }

        hr = client->SetEventHandle(buffer_ready_event);
        if (FAILED(hr)) {
            err = "IAudioClient::SetEventHandle failed";
            return false;
        }

        UINT32 buf_frames = 0;
        hr = client->GetBufferSize(&buf_frames);
        if (FAILED(hr) || buf_frames == 0) {
            err = "IAudioClient::GetBufferSize failed";
            return false;
        }

        ComPtr<IAudioRenderClient> rclient;
        hr = client->GetService(__uuidof(IAudioRenderClient),
                                reinterpret_cast<void**>(rclient.GetAddressOf()));
        if (FAILED(hr) || !rclient) {
            err = "IAudioClient::GetService(IAudioRenderClient) failed";
            return false;
        }

        const size_t scratch_needed = std::max<size_t>(kMinScratchFrames, buf_frames);
        if (scratch_l.size() < scratch_needed) {
            scratch_l.assign(scratch_needed, 0.0f);
            scratch_r.assign(scratch_needed, 0.0f);
        }

        device = std::move(dev);
        audio_client = std::move(client);
        render_client = std::move(rclient);
        buffer_frame_count = buf_frames;
        mix_channels = std::max<uint32_t>(1u, mix_fmt.ptr->nChannels);
        mix_sample_rate = static_cast<double>(mix_fmt.ptr->nSamplesPerSec);
        mix_is_float = fmt_float;
        mix_is_pcm16 = fmt_pcm16;

        if (hooks.on_sample_rate) {
            hooks.on_sample_rate(hooks.context, mix_sample_rate);
        }

        AudioDeviceInfo snap{};
        {
            std::lock_guard<std::mutex> lock(info_mutex);
            device_info.name = dev_name;
            device_info.uid = dev_uid;
            device_info.sample_rate = mix_sample_rate;
            device_info.buffer_frames = negotiated_period > 0 ? negotiated_period : buf_frames;
            device_info.active = false;
            device_info.is_builtin_speaker = is_speaker;
            device_info.hogged = false;
            snap = device_info;
        }
        if (hooks.on_device_changed) {
            hooks.on_device_changed(hooks.context, snap);
        }
        return true;
    }

    bool render_available_frames() noexcept {
        if (!audio_client || !render_client || buffer_frame_count == 0) {
            return false;
        }
        UINT32 padding = 0;
        HRESULT hr = audio_client->GetCurrentPadding(&padding);
        if (FAILED(hr)) {
            if (hr == AUDCLNT_E_DEVICE_INVALIDATED || hr == AUDCLNT_E_RESOURCES_INVALIDATED) {
                reconfig_requested.store(true, std::memory_order_release);
            }
            return false;
        }
        if (padding >= buffer_frame_count) {
            return true;
        }
        const uint32_t avail = buffer_frame_count - padding;
        BYTE* out_bytes = nullptr;
        hr = render_client->GetBuffer(avail, &out_bytes);
        if (FAILED(hr) || !out_bytes) {
            if (hr == AUDCLNT_E_DEVICE_INVALIDATED || hr == AUDCLNT_E_RESOURCES_INVALIDATED) {
                reconfig_requested.store(true, std::memory_order_release);
            }
            return false;
        }

        const uint32_t ch = mix_channels;
        if (!hooks.render) {
            (void)render_client->ReleaseBuffer(avail, AUDCLNT_BUFFERFLAGS_SILENT);
            return true;
        }

        const uint32_t scratch_cap = static_cast<uint32_t>(scratch_l.size());
        uint32_t offset = 0;
        while (offset < avail) {
            const uint32_t chunk = std::min(scratch_cap, avail - offset);
            hooks.render(hooks.context, scratch_l.data(), scratch_r.data(), chunk);

            if (mix_is_float) {
                auto* dst = reinterpret_cast<float*>(out_bytes) +
                            static_cast<size_t>(offset) * ch;
                if (ch == 1) {
                    for (uint32_t i = 0; i < chunk; ++i) {
                        dst[i] = 0.5f * (scratch_l[i] + scratch_r[i]);
                    }
                } else {
                    for (uint32_t i = 0; i < chunk; ++i) {
                        dst[i * ch] = scratch_l[i];
                        dst[i * ch + 1] = scratch_r[i];
                        for (uint32_t c = 2; c < ch; ++c) {
                            dst[i * ch + c] = 0.0f;
                        }
                    }
                }
            } else if (mix_is_pcm16) {
                auto* dst = reinterpret_cast<int16_t*>(out_bytes) +
                            static_cast<size_t>(offset) * ch;
                auto to_i16 = [](float v) noexcept -> int16_t {
                    const float clamped = std::clamp(v, -1.0f, 1.0f);
                    return static_cast<int16_t>(std::lround(clamped * 32767.0f));
                };
                if (ch == 1) {
                    for (uint32_t i = 0; i < chunk; ++i) {
                        dst[i] = to_i16(0.5f * (scratch_l[i] + scratch_r[i]));
                    }
                } else {
                    for (uint32_t i = 0; i < chunk; ++i) {
                        dst[i * ch] = to_i16(scratch_l[i]);
                        dst[i * ch + 1] = to_i16(scratch_r[i]);
                        for (uint32_t c = 2; c < ch; ++c) {
                            dst[i * ch + c] = 0;
                        }
                    }
                }
            }
            offset += chunk;
        }

        const bool is_silent =
            hooks.silent_frames &&
            hooks.silent_frames(hooks.context) >= static_cast<uint64_t>(buffer_frame_count) * 2u;
        (void)render_client->ReleaseBuffer(avail, is_silent ? AUDCLNT_BUFFERFLAGS_SILENT : 0);
        return true;
    }

    bool start_stream() {
        if (running.load(std::memory_order_relaxed)) {
            return true;
        }
        if (!audio_client) {
            std::string cfg_err;
            if (!configure_stream(cfg_err)) {
                start_after_retry = true;
                schedule_retry();
                return false;
            }
        }
        if (hooks.reset_silent_frames) {
            hooks.reset_silent_frames(hooks.context);
        }
        (void)audio_client->Reset();
        // Prime initial buffer before starting so first keystroke hits audio hardware immediately.
        (void)render_available_frames();

        HRESULT hr = audio_client->Start();
        if (FAILED(hr)) {
            std::string rec_err;
            if (configure_stream(rec_err) && audio_client) {
                if (hooks.reset_silent_frames) {
                    hooks.reset_silent_frames(hooks.context);
                }
                (void)render_available_frames();
                hr = audio_client->Start();
            }
        }
        if (SUCCEEDED(hr)) {
            retry_reconfig_pending = false;
            start_after_retry = false;
            retry_attempts = 0;
            retry_backoff_ms = 250;
            last_wake_time = std::chrono::steady_clock::now();
            running.store(true, std::memory_order_release);
            std::lock_guard<std::mutex> lock(info_mutex);
            device_info.active = true;
            return true;
        }
        start_after_retry = true;
        schedule_retry();
        return false;
    }

    void stop_stream() {
        if (!audio_client || !running.load(std::memory_order_relaxed)) {
            return;
        }
        (void)audio_client->Stop();
        running.store(false, std::memory_order_release);
        std::lock_guard<std::mutex> lock(info_mutex);
        device_info.active = false;
    }

    void reconfigure_stream(bool force_start = false) {
        const bool want_start =
            force_start || start_after_retry || running.load(std::memory_order_relaxed);
        stop_stream();
        std::string err;
        if (!configure_stream(err)) {
            start_after_retry = want_start;
            schedule_retry();
            return;
        }
        retry_reconfig_pending = false;
        retry_attempts = 0;
        retry_backoff_ms = 250;
        start_after_retry = false;
        if (want_start) {
            (void)start_stream();
        }
    }

    void thread_main() {
        const HRESULT hr_com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        const bool com_ok = (hr_com == S_OK || hr_com == S_FALSE);

        DWORD mmcss_task_idx = 0;
        HANDLE mmcss_handle = AvSetMmThreadCharacteristicsW(L"Pro Audio", &mmcss_task_idx);

        HRESULT hr = CoCreateInstance(
            __uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
            __uuidof(IMMDeviceEnumerator),
            reinterpret_cast<void**>(enumerator.GetAddressOf()));

        std::string err;
        bool ok = false;
        if (SUCCEEDED(hr) && enumerator) {
            Impl* raw = this;
            notif_client.Attach(new DeviceNotificationClient([raw]() {
                raw->reconfig_requested.store(true, std::memory_order_release);
                raw->signal_wake();
            }));
            (void)enumerator->RegisterEndpointNotificationCallback(notif_client.Get());
            ok = configure_stream(err);
        } else {
            err = "CoCreateInstance(MMDeviceEnumerator) failed";
        }

        {
            std::lock_guard<std::mutex> lock(init_mutex);
            init_ok = ok;
            init_err = err;
            init_done = true;
            init_cv.notify_one();
        }

        if (ok) {
            while (!stop_thread.load(std::memory_order_acquire)) {
                if (reconfig_requested.exchange(false, std::memory_order_acq_rel)) {
                    retry_reconfig_pending = false;
                    retry_attempts = 0;
                    retry_backoff_ms = 250;
                    reconfigure_stream(false);
                } else if (retry_reconfig_pending &&
                           std::chrono::steady_clock::now() >= next_retry_time) {
                    retry_reconfig_pending = false;
                    reconfigure_stream(start_after_retry);
                }

                if (sleep_requested.exchange(false, std::memory_order_acq_rel)) {
                    wake_requested.store(false, std::memory_order_release);
                    retry_reconfig_pending = false;
                    start_after_retry = false;
                    stop_stream();
                }

                bool woke_this_pass = false;
                if (wake_requested.exchange(false, std::memory_order_acq_rel)) {
                    last_wake_time = std::chrono::steady_clock::now();
                    woke_this_pass = true;
                    if (!running.load(std::memory_order_relaxed)) {
                        (void)start_stream();
                    }
                }

                if (!woke_this_pass && running.load(std::memory_order_relaxed)) {
                    const uint32_t idle_ms = idle_timeout_ms.load(std::memory_order_relaxed);
                    const auto elapsed = std::chrono::steady_clock::now() - last_wake_time;
                    if (idle_ms > 0 && hooks.silent_frames &&
                        elapsed >= std::chrono::milliseconds(idle_ms)) {
                        const uint64_t threshold_frames = static_cast<uint64_t>(
                            (mix_sample_rate * static_cast<double>(idle_ms)) / 1000.0);
                        const uint64_t silent = hooks.silent_frames(hooks.context);
                        if (silent >= threshold_frames &&
                            !wake_requested.load(std::memory_order_acquire)) {
                            stop_stream();
                            if (wake_requested.exchange(false, std::memory_order_acq_rel)) {
                                (void)start_stream();
                            }
                        }
                    }
                }

                if (running.load(std::memory_order_relaxed)) {
                    HANDLE waits[2] = {wake_event, buffer_ready_event};
                    const DWORD w = WaitForMultipleObjects(2, waits, FALSE, 200);
                    if (w == WAIT_OBJECT_0 + 1) {
                        (void)render_available_frames();
                    }
                } else {
                    const DWORD timeout = retry_reconfig_pending ? 100 : 1000;
                    (void)WaitForSingleObject(wake_event, timeout);
                }
            }
        }

        release_stream();
        if (enumerator && notif_client) {
            (void)enumerator->UnregisterEndpointNotificationCallback(notif_client.Get());
        }
        notif_client.Reset();
        enumerator.Reset();
        if (mmcss_handle) {
            AvRevertMmThreadCharacteristics(mmcss_handle);
        }
        if (com_ok) {
            CoUninitialize();
        }
    }
};

WindowsAudioBackend::WindowsAudioBackend() : impl_(std::make_unique<Impl>()) {
    impl_->scratch_l.assign(kMinScratchFrames, 0.0f);
    impl_->scratch_r.assign(kMinScratchFrames, 0.0f);
}

WindowsAudioBackend::~WindowsAudioBackend() {
    shutdown();
}

bool WindowsAudioBackend::initialize(const AudioRenderHooks& hooks,
                                     uint32_t preferred_buffer_frames,
                                     uint32_t idle_timeout_ms,
                                     std::string& err) {
    if (impl_->initialized.load(std::memory_order_acquire)) {
        return true;
    }
    impl_->hooks = hooks;
    impl_->preferred_buffer_frames.store(preferred_buffer_frames, std::memory_order_relaxed);
    impl_->idle_timeout_ms.store(idle_timeout_ms, std::memory_order_relaxed);

    impl_->wake_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    impl_->buffer_ready_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!impl_->wake_event || !impl_->buffer_ready_event) {
        err = "CreateEventW failed in WindowsAudioBackend";
        shutdown();
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(impl_->init_mutex);
        impl_->init_done = false;
        impl_->init_ok = false;
        impl_->init_err.clear();
    }

    impl_->stop_thread.store(false, std::memory_order_release);
    Impl* raw = impl_.get();
    impl_->audio_thread = std::thread([raw]() { raw->thread_main(); });

    std::unique_lock<std::mutex> lock(impl_->init_mutex);
    impl_->init_cv.wait(lock, [raw]() { return raw->init_done; });
    if (!impl_->init_ok) {
        err = impl_->init_err;
        lock.unlock();
        shutdown();
        return false;
    }
    impl_->initialized.store(true, std::memory_order_release);
    return true;
}

void WindowsAudioBackend::request_wake() noexcept {
    if (!impl_) {
        return;
    }
    impl_->wake_requested.store(true, std::memory_order_release);
    if (!impl_->running.load(std::memory_order_acquire)) {
        impl_->signal_wake();
    }
}

void WindowsAudioBackend::sleep_now() {
    if (!impl_ || !impl_->initialized.load(std::memory_order_acquire)) {
        return;
    }
    impl_->sleep_requested.store(true, std::memory_order_release);
    impl_->signal_wake();
}

void WindowsAudioBackend::shutdown() {
    if (!impl_) {
        return;
    }
    impl_->stop_thread.store(true, std::memory_order_release);
    impl_->signal_wake();
    if (impl_->audio_thread.joinable()) {
        impl_->audio_thread.join();
    }
    if (impl_->wake_event) {
        CloseHandle(impl_->wake_event);
        impl_->wake_event = nullptr;
    }
    if (impl_->buffer_ready_event) {
        CloseHandle(impl_->buffer_ready_event);
        impl_->buffer_ready_event = nullptr;
    }
    impl_->initialized.store(false, std::memory_order_release);
    impl_->running.store(false, std::memory_order_release);
}

bool WindowsAudioBackend::is_running() const noexcept {
    return impl_ && impl_->running.load(std::memory_order_acquire);
}

AudioDeviceInfo WindowsAudioBackend::current_device() const {
    if (!impl_) {
        return {};
    }
    std::lock_guard<std::mutex> lock(impl_->info_mutex);
    AudioDeviceInfo copy = impl_->device_info;
    copy.active = impl_->running.load(std::memory_order_relaxed);
    return copy;
}

void WindowsAudioBackend::set_idle_timeout_ms(uint32_t idle_timeout_ms) noexcept {
    if (impl_) {
        impl_->idle_timeout_ms.store(idle_timeout_ms, std::memory_order_relaxed);
    }
}

void WindowsAudioBackend::set_preferred_buffer_frames(uint32_t frames) noexcept {
    if (impl_) {
        impl_->preferred_buffer_frames.store(frames, std::memory_order_relaxed);
        impl_->reconfig_requested.store(true, std::memory_order_release);
        impl_->signal_wake();
    }
}

}  // namespace typewriter::win
