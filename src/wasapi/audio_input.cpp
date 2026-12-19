// AudioInput on WASAPI (Phase 19): a shared-mode, event-driven capture
// client on its own thread, at the device's mix format, converted to float32
// interleaved for the callback.

#include <campello_audio/audio_input.hpp>

#include <windows.h>
#include <initguid.h>  // defines the property keys below in this file
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <propkeydef.h>
#include <functiondiscoverykeys_devpkey.h>

#include <atomic>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace systems::leal::campello_audio {

namespace {

constexpr REFERENCE_TIME kHundredNsPerSecond = 10'000'000;

template <typename T>
struct Com {
    T* p = nullptr;
    ~Com() { if (p) p->Release(); }
    T** operator&() { return &p; }
    T* operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};

std::string narrow(const wchar_t* w) {
    if (w == nullptr) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n > 0 ? n - 1 : 0), '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring widen(const std::string& s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(static_cast<size_t>(n > 0 ? n - 1 : 0), L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    return w;
}

/// COM for the calling thread, for as long as it lives.
struct ComScope {
    bool owns = false;
    ComScope() { owns = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)); }
    ~ComScope() { if (owns) CoUninitialize(); }
};

bool isFloat(const WAVEFORMATEX* f) {
    if (f->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) return true;
    if (f->wFormatTag == WAVE_FORMAT_EXTENSIBLE) {
        const auto* x = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(f);
        return x->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
    }
    return false;
}

struct InputData {
    std::thread        thread;
    std::atomic<bool>  running{false};
    AudioInputCallback callback;
    std::wstring       deviceId;
    uint32_t           bufferFrames = 512;
    // Filled by the thread before it signals `ready`.
    std::atomic<int>   ready{0};  // 0 waiting, 1 started, -1 failed
    std::string        error;
    uint32_t           rate = 0;
    uint32_t           channels = 0;
};

void run(InputData* d) {
    ComScope com;
    auto fail = [d](std::string why) {
        d->error = std::move(why);
        d->ready.store(-1, std::memory_order_release);
    };
    Com<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                                reinterpret_cast<void**>(&enumerator)))) {
        return fail("couldn't reach the audio system (WASAPI)");
    }
    Com<IMMDevice> device;
    const HRESULT found = d->deviceId.empty() ? enumerator->GetDefaultAudioEndpoint(eCapture, eConsole, &device)
                                              : enumerator->GetDevice(d->deviceId.c_str(), &device);
    if (FAILED(found)) return fail(d->deviceId.empty() ? "there's no audio input" : "no such audio input");
    Com<IAudioClient> client;
    if (FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client)))) {
        return fail("couldn't open the audio input (WASAPI)");
    }
    WAVEFORMATEX* format = nullptr;
    if (FAILED(client->GetMixFormat(&format))) return fail("couldn't read the audio input's format");
    const bool floats = isFloat(format);
    const uint32_t channels = format->nChannels;
    const uint32_t bits = format->wBitsPerSample;
    const uint32_t rate = format->nSamplesPerSec;
    const REFERENCE_TIME duration = static_cast<REFERENCE_TIME>(d->bufferFrames) * kHundredNsPerSecond / rate * 2;
    const HRESULT init = client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK, duration, 0,
                                           format, nullptr);
    CoTaskMemFree(format);
    if (FAILED(init)) return fail("couldn't start the audio input (WASAPI " + std::to_string(init) + ")");
    HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    Com<IAudioCaptureClient> capture;
    if (event == nullptr || FAILED(client->SetEventHandle(event)) ||
        FAILED(client->GetService(__uuidof(IAudioCaptureClient), reinterpret_cast<void**>(&capture))) ||
        FAILED(client->Start())) {
        if (event) CloseHandle(event);
        return fail("couldn't start the audio input (WASAPI)");
    }
    d->rate = rate;
    d->channels = channels;
    d->ready.store(1, std::memory_order_release);

    std::vector<float> converted;
    while (d->running.load(std::memory_order_acquire)) {
        if (WaitForSingleObject(event, 200) != WAIT_OBJECT_0) continue;
        UINT32 packet = 0;
        while (SUCCEEDED(capture->GetNextPacketSize(&packet)) && packet > 0) {
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            if (FAILED(capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) break;
            const size_t count = static_cast<size_t>(frames) * channels;
            converted.assign(count, 0.0f);
            if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) == 0 && data != nullptr) {
                if (floats && bits == 32) {
                    std::memcpy(converted.data(), data, count * sizeof(float));
                } else if (bits == 16) {
                    const auto* s = reinterpret_cast<const int16_t*>(data);
                    for (size_t i = 0; i < count; ++i) converted[i] = static_cast<float>(s[i]) / 32768.0f;
                } else if (bits == 32) {
                    const auto* s = reinterpret_cast<const int32_t*>(data);
                    for (size_t i = 0; i < count; ++i) converted[i] = static_cast<float>(s[i]) / 2147483648.0f;
                }
            }
            if (d->callback && frames > 0) d->callback(converted.data(), frames, channels);
            capture->ReleaseBuffer(frames);
        }
    }
    client->Stop();
    CloseHandle(event);
}

} // namespace

AudioInput::AudioInput() = default;
AudioInput::~AudioInput() { close(); }

std::vector<AudioInputDevice> AudioInput::devices() {
    std::vector<AudioInputDevice> out;
    ComScope com;
    Com<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                                reinterpret_cast<void**>(&enumerator)))) {
        return out;
    }
    std::wstring fallbackId;
    {
        Com<IMMDevice> fallback;
        if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eCapture, eConsole, &fallback))) {
            LPWSTR id = nullptr;
            if (SUCCEEDED(fallback->GetId(&id))) {
                fallbackId = id;
                CoTaskMemFree(id);
            }
        }
    }
    Com<IMMDeviceCollection> collection;
    if (FAILED(enumerator->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &collection))) return out;
    UINT count = 0;
    collection->GetCount(&count);
    for (UINT i = 0; i < count; ++i) {
        Com<IMMDevice> device;
        if (FAILED(collection->Item(i, &device))) continue;
        AudioInputDevice d;
        LPWSTR id = nullptr;
        if (SUCCEEDED(device->GetId(&id))) {
            d.id = narrow(id);
            d.isDefault = fallbackId == id;
            CoTaskMemFree(id);
        }
        Com<IPropertyStore> props;
        if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, &props))) {
            PROPVARIANT name;
            PropVariantInit(&name);
            if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &name)) && name.vt == VT_LPWSTR) d.name = narrow(name.pwszVal);
            PropVariantClear(&name);
        }
        Com<IAudioClient> client;
        if (SUCCEEDED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client)))) {
            WAVEFORMATEX* format = nullptr;
            if (SUCCEEDED(client->GetMixFormat(&format))) {
                d.channels = format->nChannels;
                d.sampleRate = format->nSamplesPerSec;
                CoTaskMemFree(format);
            }
        }
        out.push_back(std::move(d));
    }
    return out;
}

bool AudioInput::open(const AudioInputDescriptor& descriptor, AudioInputCallback onSamples) {
    close();
    error_.clear();
    auto* d = new InputData();
    d->callback = std::move(onSamples);
    d->deviceId = widen(descriptor.deviceId);
    d->bufferFrames = descriptor.bufferFrames > 0 ? descriptor.bufferFrames : 512;
    d->running.store(true, std::memory_order_release);
    d->thread = std::thread(run, d);
    while (d->ready.load(std::memory_order_acquire) == 0) std::this_thread::yield();
    if (d->ready.load() < 0) {
        d->running.store(false);
        d->thread.join();
        error_ = d->error;
        delete d;
        return false;
    }
    // Shared mode keeps the device's rate; channels are all it has.
    rate_ = d->rate;
    channels_ = d->channels;
    native = d;
    return true;
}

void AudioInput::close() {
    auto* d = static_cast<InputData*>(native);
    if (d == nullptr) return;
    d->running.store(false, std::memory_order_release);
    if (d->thread.joinable()) d->thread.join();
    delete d;
    native = nullptr;
}

bool AudioInput::isOpen() const noexcept { return native != nullptr; }
uint32_t AudioInput::sampleRate() const noexcept { return rate_; }
uint32_t AudioInput::channels() const noexcept { return channels_; }
const std::string& AudioInput::error() const noexcept { return error_; }

} // namespace systems::leal::campello_audio
