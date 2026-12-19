// AudioInput on CoreAudio (Phase 19): an AudioQueue input, float32
// interleaved, its buffers handed to the callback on the queue's own thread.
// Devices are listed and chosen through the HAL on macOS; iOS opens the
// default input (its audio session must allow recording).

#include <campello_audio/audio_input.hpp>

#include <AudioToolbox/AudioToolbox.h>
#include <CoreAudio/CoreAudioTypes.h>
#include <TargetConditionals.h>
#if TARGET_OS_OSX
#include <CoreAudio/AudioHardware.h>
#endif

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace systems::leal::campello_audio {

namespace {

constexpr int kBuffers = 3;

struct InputData {
    AudioQueueRef      queue = nullptr;
    AudioInputCallback callback;
    uint32_t           channels = 0;
    std::atomic<bool>  running{false};
};

void onInput(void* user, AudioQueueRef queue, AudioQueueBufferRef buffer, const AudioTimeStamp*, UInt32 packets,
             const AudioStreamPacketDescription*) {
    auto* d = static_cast<InputData*>(user);
    if (!d->running.load(std::memory_order_acquire)) return;  // stopping: don't re-enqueue
    if (packets > 0 && d->callback) {
        d->callback(static_cast<const float*>(buffer->mAudioData), packets, d->channels);
    }
    AudioQueueEnqueueBuffer(queue, buffer, 0, nullptr);
}

#if TARGET_OS_OSX
std::string toString(CFStringRef s) {
    if (s == nullptr) return {};
    char buffer[512];
    if (CFStringGetCString(s, buffer, sizeof buffer, kCFStringEncodingUTF8)) return buffer;
    return {};
}

template <typename T>
bool property(AudioObjectID object, AudioObjectPropertySelector selector, AudioObjectPropertyScope scope, T& out) {
    AudioObjectPropertyAddress address{selector, scope, kAudioObjectPropertyElementMain};
    UInt32 size = sizeof(T);
    return AudioObjectGetPropertyData(object, &address, 0, nullptr, &size, &out) == noErr;
}

uint32_t inputChannels(AudioDeviceID device) {
    AudioObjectPropertyAddress address{kAudioDevicePropertyStreamConfiguration, kAudioObjectPropertyScopeInput,
                                       kAudioObjectPropertyElementMain};
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(device, &address, 0, nullptr, &size) != noErr || size == 0) return 0;
    std::vector<std::uint8_t> bytes(size);
    auto* list = reinterpret_cast<AudioBufferList*>(bytes.data());
    if (AudioObjectGetPropertyData(device, &address, 0, nullptr, &size, list) != noErr) return 0;
    uint32_t channels = 0;
    for (UInt32 i = 0; i < list->mNumberBuffers; ++i) channels += list->mBuffers[i].mNumberChannels;
    return channels;
}
#endif

} // namespace

AudioInput::AudioInput() = default;
AudioInput::~AudioInput() { close(); }

std::vector<AudioInputDevice> AudioInput::devices() {
    std::vector<AudioInputDevice> out;
#if TARGET_OS_OSX
    AudioDeviceID fallback = kAudioObjectUnknown;
    property(kAudioObjectSystemObject, kAudioHardwarePropertyDefaultInputDevice, kAudioObjectPropertyScopeGlobal,
             fallback);
    AudioObjectPropertyAddress address{kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal,
                                       kAudioObjectPropertyElementMain};
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &address, 0, nullptr, &size) != noErr) return out;
    std::vector<AudioDeviceID> ids(size / sizeof(AudioDeviceID));
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &address, 0, nullptr, &size, ids.data()) != noErr) return out;
    for (AudioDeviceID id : ids) {
        const uint32_t channels = inputChannels(id);
        if (channels == 0) continue;  // output only
        AudioInputDevice d;
        CFStringRef uid = nullptr;
        if (property(id, kAudioDevicePropertyDeviceUID, kAudioObjectPropertyScopeGlobal, uid) && uid != nullptr) {
            d.id = toString(uid);
            CFRelease(uid);
        }
        CFStringRef name = nullptr;
        if (property(id, kAudioObjectPropertyName, kAudioObjectPropertyScopeGlobal, name) && name != nullptr) {
            d.name = toString(name);
            CFRelease(name);
        }
        Float64 rate = 0.0;
        property(id, kAudioDevicePropertyNominalSampleRate, kAudioObjectPropertyScopeGlobal, rate);
        d.sampleRate = static_cast<uint32_t>(rate);
        d.channels = channels;
        d.isDefault = id == fallback;
        out.push_back(std::move(d));
    }
#else
    out.push_back({"", "Default input", 1, 48000, true});
#endif
    return out;
}

bool AudioInput::open(const AudioInputDescriptor& descriptor, AudioInputCallback onSamples) {
    close();
    error_.clear();
    uint32_t rate = descriptor.sampleRate;
    uint32_t channels = descriptor.channels;
#if TARGET_OS_OSX
    // The device's own rate and channels unless asked otherwise.
    AudioInputDevice chosen;
    bool found = false;
    for (const auto& d : devices()) {
        if (descriptor.deviceId.empty() ? d.isDefault : d.id == descriptor.deviceId) {
            chosen = d;
            found = true;
            break;
        }
    }
    if (!found) {
        error_ = descriptor.deviceId.empty() ? "there's no audio input" : "no audio input \"" + descriptor.deviceId + "\"";
        return false;
    }
    if (rate == 0) rate = chosen.sampleRate;
    if (channels == 0) channels = chosen.channels;
#endif
    if (rate == 0) rate = 48000;
    if (channels == 0) channels = 1;

    AudioStreamBasicDescription format{};
    format.mSampleRate = rate;
    format.mFormatID = kAudioFormatLinearPCM;
    format.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
    format.mChannelsPerFrame = channels;
    format.mBitsPerChannel = 32;
    format.mBytesPerFrame = 4 * channels;
    format.mFramesPerPacket = 1;
    format.mBytesPerPacket = format.mBytesPerFrame;

    auto* d = new InputData();
    d->callback = std::move(onSamples);
    d->channels = channels;
    OSStatus status = AudioQueueNewInput(&format, onInput, d, nullptr, kCFRunLoopCommonModes, 0, &d->queue);
    if (status != noErr) {
        delete d;
        error_ = "couldn't open the audio input (CoreAudio " + std::to_string(status) + ")";
        return false;
    }
#if TARGET_OS_OSX
    if (!descriptor.deviceId.empty()) {
        CFStringRef uid = CFStringCreateWithCString(nullptr, descriptor.deviceId.c_str(), kCFStringEncodingUTF8);
        status = AudioQueueSetProperty(d->queue, kAudioQueueProperty_CurrentDevice, &uid, sizeof(uid));
        CFRelease(uid);
        if (status != noErr) {
            AudioQueueDispose(d->queue, true);
            delete d;
            error_ = "couldn't use the audio input \"" + descriptor.deviceId + "\" (CoreAudio " + std::to_string(status) + ")";
            return false;
        }
    }
#endif
    const UInt32 bytes = std::max<uint32_t>(descriptor.bufferFrames, 64) * format.mBytesPerFrame;
    for (int i = 0; i < kBuffers; ++i) {
        AudioQueueBufferRef buffer = nullptr;
        if (AudioQueueAllocateBuffer(d->queue, bytes, &buffer) == noErr) AudioQueueEnqueueBuffer(d->queue, buffer, 0, nullptr);
    }
    d->running.store(true, std::memory_order_release);
    status = AudioQueueStart(d->queue, nullptr);
    if (status != noErr) {
        d->running.store(false);
        AudioQueueDispose(d->queue, true);
        delete d;
        // -66681 and the like when the user hasn't allowed the microphone.
        error_ = "couldn't start the audio input (CoreAudio " + std::to_string(status) +
                 "; is microphone access allowed for this app?)";
        return false;
    }
    native = d;
    rate_ = rate;
    channels_ = channels;
    return true;
}

void AudioInput::close() {
    auto* d = static_cast<InputData*>(native);
    if (d == nullptr) return;
    d->running.store(false, std::memory_order_release);
    AudioQueueStop(d->queue, true);      // synchronous: no callback after it
    AudioQueueDispose(d->queue, true);
    delete d;
    native = nullptr;
}

bool AudioInput::isOpen() const noexcept { return native != nullptr; }
uint32_t AudioInput::sampleRate() const noexcept { return rate_; }
uint32_t AudioInput::channels() const noexcept { return channels_; }
const std::string& AudioInput::error() const noexcept { return error_; }

} // namespace systems::leal::campello_audio
