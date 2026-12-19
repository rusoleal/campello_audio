#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include <campello_audio/descriptors/audio_input_descriptor.hpp>

namespace systems::leal::campello_audio {

/// @brief An audio input the system offers: a microphone, a line in, an
///        audio interface's inputs, a virtual device.
struct AudioInputDevice {
    std::string id;           ///< Stable while the device is connected; pass to AudioInputDescriptor::deviceId.
    std::string name;         ///< As the system names it.
    uint32_t    channels   = 0;
    uint32_t    sampleRate = 0;  ///< Its current rate, Hz.
    bool        isDefault  = false;
};

/// @brief Called on the audio thread with captured samples: `frames` frames
///        of `channels` interleaved 32-bit float samples (-1..1). Keep it
///        short: copy them out (a ring buffer) and return; never block.
using AudioInputCallback = std::function<void(const float* samples, uint32_t frames, uint32_t channels)>;

/// @brief Captures sound from an audio input (Phase 19).
///
/// Independent of AudioEngine: an app can capture without playing, and the
/// other way round.
///
/// @code
///   AudioInput input;
///   input.open({}, [](const float* s, uint32_t frames, uint32_t channels) {
///       ring.write(s, frames * channels);
///   });
///   ...
///   input.close();
/// @endcode
///
/// Backends: CoreAudio (macOS; iOS opens the default input, with the app's
/// audio session set up for recording) and WASAPI (Windows). Elsewhere
/// open() fails and error() says so. macOS and iOS ask the user for
/// microphone access the first time: an app needs NSMicrophoneUsageDescription.
class AudioInput {
public:
    AudioInput();
    ~AudioInput();

    AudioInput(const AudioInput&)            = delete;
    AudioInput& operator=(const AudioInput&) = delete;

    /// @brief The inputs connected now. Empty where capture isn't supported.
    static std::vector<AudioInputDevice> devices();

    /// @brief Opens and starts capturing; `onSamples` is called on the audio
    ///        thread until close(). False (see error()) if it can't.
    bool open(const AudioInputDescriptor& descriptor, AudioInputCallback onSamples);

    /// @brief Stops capturing. No callback runs once it returns. Safe to
    ///        call when not open.
    void close();

    [[nodiscard]] bool isOpen() const noexcept;
    /// @brief The rate and channels actually captured (after open()).
    [[nodiscard]] uint32_t sampleRate() const noexcept;
    [[nodiscard]] uint32_t channels() const noexcept;
    /// @brief Why the last open() failed, or "".
    [[nodiscard]] const std::string& error() const noexcept;

private:
    void*       native = nullptr;
    std::string error_;
    uint32_t    rate_     = 0;
    uint32_t    channels_ = 0;
};

} // namespace systems::leal::campello_audio
