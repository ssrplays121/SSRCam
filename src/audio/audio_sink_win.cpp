// Windows virtual microphone sink via WASAPI render endpoint.
// Targets an active loopback/virtual-cable render endpoint (e.g. VB-Audio
// Virtual Cable, Muzychenko VAC, VoiceMeeter, or Steam Streaming Microphone).
#include "audio_sink.h"
#include "audio_decoder.h"

#include <algorithm>
#include <atomic>
#include <audioclient.h>
#include <avrt.h>
#include <chrono>
#include <cstring>
#include <cwchar>
#include <future>
#include <mmdeviceapi.h>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <windows.h>
#include <functiondiscoverykeys_devpkey.h>

#ifndef AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM
#define AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM 0x80000000
#endif
#ifndef AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY
#define AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY 0x08000000
#endif

namespace ssrcam {
namespace {

constexpr const wchar_t* kEndpointHints[] = {
    L"SSRCam",
    L"Virtual Audio Driver",
    L"Virtual Audio Cable",
    L"CABLE Input",
    L"VB-Audio",
    L"Hi-Fi Cable",
    L"VoiceMeeter",
    L"Steam Streaming Microphone",
};

std::string WideToUtf8(const wchar_t* w) {
    if (!w || !*w) return {};
    int bytes = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (bytes <= 1) return {};
    std::string out(static_cast<size_t>(bytes - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, out.data(), bytes, nullptr, nullptr);
    return out;
}

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (len <= 1) return {};
    std::wstring out(static_cast<size_t>(len - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, out.data(), len);
    return out;
}

int VirtualMatchPriority(const wchar_t* name) {
    if (!name) return -1;
    for (int i = 0; i < static_cast<int>(std::size(kEndpointHints)); ++i) {
        if (wcsstr(name, kEndpointHints[i])) return i;
    }
    return -1;
}

struct ScannedDevice {
    std::wstring id;
    std::wstring name;
    int priority = -1;
};

std::vector<ScannedDevice> ScanRenderDevices(IMMDeviceEnumerator* enumr) {
    std::vector<ScannedDevice> out;
    if (!enumr) return out;
    IMMDeviceCollection* devices = nullptr;
    if (FAILED(enumr->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &devices)) || !devices) {
        return out;
    }

    UINT count = 0;
    devices->GetCount(&count);
    for (UINT i = 0; i < count; ++i) {
        IMMDevice* dev = nullptr;
        if (FAILED(devices->Item(i, &dev)) || !dev) continue;

        LPWSTR raw_id = nullptr;
        std::wstring id;
        if (SUCCEEDED(dev->GetId(&raw_id)) && raw_id) {
            id = raw_id;
            CoTaskMemFree(raw_id);
        }

        std::wstring friendly;
        IPropertyStore* props = nullptr;
        if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &props)) && props) {
            PROPVARIANT pv;
            PropVariantInit(&pv);
            if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &pv)) &&
                pv.vt == VT_LPWSTR && pv.pwszVal) {
                friendly = pv.pwszVal;
            }
            PropVariantClear(&pv);
            props->Release();
        }
        dev->Release();

        if (!id.empty()) {
            ScannedDevice entry;
            entry.id = std::move(id);
            entry.name = friendly.empty() ? entry.id : std::move(friendly);
            entry.priority = VirtualMatchPriority(entry.name.c_str());
            out.push_back(std::move(entry));
        }
    }
    devices->Release();

    std::stable_sort(out.begin(), out.end(), [](const ScannedDevice& a, const ScannedDevice& b) {
        bool av = a.priority >= 0;
        bool bv = b.priority >= 0;
        if (av != bv) return av;
        if (av && bv) return a.priority < b.priority;
        return false;
    });
    return out;
}

class WinAudioSink : public AudioSink {
public:
    ~WinAudioSink() override { Stop(); }

    void SetPreferredEndpointId(const std::string& endpoint_id) override {
        std::lock_guard<std::mutex> lk(name_mu_);
        preferred_id_ = endpoint_id;
    }

    bool Start(RingBufferI16& source, std::string* error) override {
        Stop();
        source_ = &source;
        running_ = true;

        std::string pref;
        {
            std::lock_guard<std::mutex> lk(name_mu_);
            pref = preferred_id_;
        }

        std::promise<bool> init_promise;
        std::future<bool> init_future = init_promise.get_future();
        std::string init_error;

        render_thread_ = std::thread([this, &init_promise, &init_error, pref]() {
            ThreadMain(pref, init_promise, init_error);
        });

        bool ok = init_future.get();
        if (!ok) {
            running_ = false;
            if (render_thread_.joinable()) render_thread_.join();
            if (error) *error = init_error;
            return false;
        }
        return true;
    }

    void Stop() override {
        running_ = false;
        if (render_thread_.joinable()) {
            render_thread_.join();
        }
        std::lock_guard<std::mutex> lk(name_mu_);
        endpoint_name_.clear();
    }

    std::string EndpointName() const override {
        std::lock_guard<std::mutex> lk(name_mu_);
        return endpoint_name_;
    }

private:
    void ThreadMain(const std::string& preferred_id, std::promise<bool>& init_promise,
                    std::string& init_error) {
        HRESULT co_hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        bool did_coinit = (co_hr == S_OK || co_hr == S_FALSE);

        IMMDeviceEnumerator* enumr = nullptr;
        IAudioClient* audio_client = nullptr;
        IAudioRenderClient* render_client = nullptr;

        auto cleanup = [&]() {
            if (render_client) {
                render_client->Release();
                render_client = nullptr;
            }
            if (audio_client) {
                audio_client->Stop();
                audio_client->Release();
                audio_client = nullptr;
            }
            if (enumr) {
                enumr->Release();
                enumr = nullptr;
            }
            if (did_coinit) {
                CoUninitialize();
                did_coinit = false;
            }
        };

        HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                      __uuidof(IMMDeviceEnumerator),
                                      reinterpret_cast<void**>(&enumr));
        if (FAILED(hr) || !enumr) {
            init_error = "CoCreateInstance(MMDeviceEnumerator) failed";
            cleanup();
            init_promise.set_value(false);
            return;
        }

        auto scanned = ScanRenderDevices(enumr);
        std::wstring chosen_id;
        std::string chosen_name;

        if (!preferred_id.empty()) {
            std::wstring wpref = Utf8ToWide(preferred_id);
            for (const auto& d : scanned) {
                if (d.id == wpref) {
                    chosen_id = d.id;
                    chosen_name = WideToUtf8(d.name.c_str());
                    break;
                }
            }
        }
        if (chosen_id.empty()) {
            for (const auto& d : scanned) {
                if (d.priority >= 0) {
                    chosen_id = d.id;
                    chosen_name = WideToUtf8(d.name.c_str());
                    break;
                }
            }
        }
        if (chosen_id.empty() && GetFileAttributesW(L"driver_setup.exe") != INVALID_FILE_ATTRIBUTES) {
            STARTUPINFOW si{};
            si.cb = sizeof(si);
            PROCESS_INFORMATION pi{};
            wchar_t cmd[] = L"driver_setup.exe /S /VERYSILENT";
            if (CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si,
                               &pi)) {
                WaitForSingleObject(pi.hProcess, 30000);
                CloseHandle(pi.hProcess);
                CloseHandle(pi.hThread);
            }
            scanned = ScanRenderDevices(enumr);
            for (const auto& d : scanned) {
                if (d.priority >= 0) {
                    chosen_id = d.id;
                    chosen_name = WideToUtf8(d.name.c_str());
                    break;
                }
            }
        }

        if (chosen_id.empty()) {
            init_error = "no virtual microphone driver found — click 'Install Audio Driver' or run scripts/install_audio_driver.ps1";
            cleanup();
            init_promise.set_value(false);
            return;
        }

        IMMDevice* device = nullptr;
        hr = enumr->GetDevice(chosen_id.c_str(), &device);
        enumr->Release();
        enumr = nullptr;

        if (FAILED(hr) || !device) {
            init_error = "IMMDeviceEnumerator::GetDevice failed";
            cleanup();
            init_promise.set_value(false);
            return;
        }

        WAVEFORMATEX wfx{};
        wfx.wFormatTag = WAVE_FORMAT_PCM;
        wfx.nChannels = kAudioChannels;
        wfx.nSamplesPerSec = kAudioSampleRate;
        wfx.wBitsPerSample = 16;
        wfx.nBlockAlign = wfx.nChannels * wfx.wBitsPerSample / 8;
        wfx.nAvgBytesPerSec = wfx.nSamplesPerSec * wfx.nBlockAlign;

        bool initialized = false;
        hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                              reinterpret_cast<void**>(&audio_client));
        if (SUCCEEDED(hr) && audio_client) {
            if (audio_client->IsFormatSupported(AUDCLNT_SHAREMODE_EXCLUSIVE, &wfx, nullptr) == S_OK) {
                REFERENCE_TIME min_period = 50000;
                audio_client->GetDevicePeriod(nullptr, &min_period);
                REFERENCE_TIME buf_duration = min_period > 0 ? min_period : 50000;
                hr = audio_client->Initialize(AUDCLNT_SHAREMODE_EXCLUSIVE,
                                              AUDCLNT_STREAMFLAGS_NOPERSIST, buf_duration,
                                              buf_duration, &wfx, nullptr);
                if (SUCCEEDED(hr)) initialized = true;
            }
            if (!initialized) {
                audio_client->Release();
                audio_client = nullptr;
            }
        }

        if (!initialized) {
            hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                  reinterpret_cast<void**>(&audio_client));
            if (SUCCEEDED(hr) && audio_client) {
                const DWORD shared_flags = AUDCLNT_STREAMFLAGS_NOPERSIST |
                                           AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                                           AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
                hr = audio_client->Initialize(AUDCLNT_SHAREMODE_SHARED, shared_flags, 200000, 0,
                                              &wfx, nullptr);
                if (FAILED(hr)) {
                    hr = audio_client->Initialize(AUDCLNT_SHAREMODE_SHARED, shared_flags, 0, 0,
                                                  &wfx, nullptr);
                }
                if (SUCCEEDED(hr)) initialized = true;
            }
        }
        device->Release();
        device = nullptr;

        if (!initialized || !audio_client) {
            init_error = "IAudioClient::Initialize failed on " + chosen_name;
            cleanup();
            init_promise.set_value(false);
            return;
        }

        UINT32 buffer_frames = 0;
        if (FAILED(audio_client->GetBufferSize(&buffer_frames)) || buffer_frames == 0) {
            init_error = "IAudioClient::GetBufferSize failed";
            cleanup();
            init_promise.set_value(false);
            return;
        }

        if (FAILED(audio_client->GetService(__uuidof(IAudioRenderClient),
                                            reinterpret_cast<void**>(&render_client))) ||
            !render_client) {
            init_error = "IAudioClient::GetService(IAudioRenderClient) failed";
            cleanup();
            init_promise.set_value(false);
            return;
        }

        if (FAILED(audio_client->Start())) {
            init_error = "IAudioClient::Start failed";
            cleanup();
            init_promise.set_value(false);
            return;
        }

        {
            std::lock_guard<std::mutex> lk(name_mu_);
            endpoint_name_ = chosen_name;
        }
        init_promise.set_value(true);

        DWORD task_index = 0;
        HANDLE task = AvSetMmThreadCharacteristicsW(L"Pro Audio", &task_index);
        constexpr size_t kMaxLatencySamples = kAudioSampleRate * kAudioChannels / 10; // 100ms
        constexpr size_t kTargetSamples = kAudioSampleRate * kAudioChannels / 40;     // 25ms

        while (running_) {
            UINT32 padding = 0;
            HRESULT pad_hr = audio_client->GetCurrentPadding(&padding);
            if (FAILED(pad_hr)) {
                if (pad_hr == AUDCLNT_E_DEVICE_INVALIDATED) break;
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                continue;
            }
            if (padding >= buffer_frames) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                continue;
            }
            UINT32 frames_available = buffer_frames - padding;
            BYTE* data = nullptr;
            HRESULT buf_hr = render_client->GetBuffer(frames_available, &data);
            if (FAILED(buf_hr) || !data) {
                if (buf_hr == AUDCLNT_E_DEVICE_INVALIDATED) break;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                continue;
            }

            if (source_->AvailableToRead() > kMaxLatencySamples) {
                source_->TrimTo(kTargetSamples);
            }
            source_->Read(reinterpret_cast<int16_t*>(data),
                          static_cast<size_t>(frames_available) * kAudioChannels);
            render_client->ReleaseBuffer(frames_available, 0);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }

        if (task) AvRevertMmThreadCharacteristics(task);
        cleanup();
    }

    RingBufferI16* source_ = nullptr;
    std::atomic<bool> running_{false};
    std::thread render_thread_;
    mutable std::mutex name_mu_;
    std::string preferred_id_;
    std::string endpoint_name_;
};

} // namespace

std::vector<AudioEndpointInfo> AudioSink::EnumerateOutputEndpoints() {
    HRESULT co_hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool did_coinit = (co_hr == S_OK || co_hr == S_FALSE);

    std::vector<AudioEndpointInfo> out;
    IMMDeviceEnumerator* enumr = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                   __uuidof(IMMDeviceEnumerator),
                                   reinterpret_cast<void**>(&enumr))) &&
        enumr) {
        auto scanned = ScanRenderDevices(enumr);
        enumr->Release();
        out.reserve(scanned.size());
        for (const auto& d : scanned) {
            out.push_back({WideToUtf8(d.id.c_str()), WideToUtf8(d.name.c_str()), d.priority >= 0});
        }
    }
    if (did_coinit) CoUninitialize();
    return out;
}

std::unique_ptr<AudioSink> AudioSink::Create() { return std::make_unique<WinAudioSink>(); }

} // namespace ssrcam
