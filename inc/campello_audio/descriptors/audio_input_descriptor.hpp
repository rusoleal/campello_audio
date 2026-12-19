#pragma once

#include <cstdint>
#include <string>

namespace systems::leal::campello_audio {

/// @brief Configuration passed to AudioInput::open().
struct AudioInputDescriptor {
    /// The device to capture from: an AudioInputDevice::id from
    /// AudioInput::devices(). Empty: the system's default input.
    std::string deviceId;

    /// Sample rate in Hz. 0: the device's own rate (no conversion). On
    /// Windows the device's rate is always used (shared mode): read
    /// AudioInput::sampleRate() after opening.
    uint32_t sampleRate = 0;

    /// Channels to capture. 0: all the device has (always, on Windows).
    uint32_t channels = 0;

    /// Frames per callback, roughly: lower is sooner, higher is cheaper.
    uint32_t bufferFrames = 512;
};

} // namespace systems::leal::campello_audio
