// AudioInput where there's no capture backend yet: everything but CoreAudio
// and WASAPI (Phase 19).

#if !defined(CAMPELLO_AUDIO_BACKEND_COREAUDIO) && !defined(CAMPELLO_AUDIO_BACKEND_WASAPI)

#include <campello_audio/audio_input.hpp>

namespace systems::leal::campello_audio {

AudioInput::AudioInput() = default;
AudioInput::~AudioInput() { close(); }

std::vector<AudioInputDevice> AudioInput::devices() { return {}; }

bool AudioInput::open(const AudioInputDescriptor&, AudioInputCallback) {
    error_ = "audio input isn't supported on this platform yet";
    return false;
}

void AudioInput::close() {}
bool AudioInput::isOpen() const noexcept { return false; }
uint32_t AudioInput::sampleRate() const noexcept { return rate_; }
uint32_t AudioInput::channels() const noexcept { return channels_; }
const std::string& AudioInput::error() const noexcept { return error_; }

} // namespace systems::leal::campello_audio

#endif
