// AudioInput (Phase 19) on a real input: needs one (a microphone, a line in
// or a virtual device); skipped where there's none. On macOS the test
// process needs microphone access (System Settings > Privacy & Security).

#include <gtest/gtest.h>
#include <campello_audio/audio_input.hpp>

#include <atomic>
#include <chrono>
#include <thread>

using namespace systems::leal::campello_audio;

namespace {

bool waitFor(const std::atomic<uint64_t>& frames, uint64_t atLeast, std::chrono::milliseconds limit) {
    const auto end = std::chrono::steady_clock::now() + limit;
    while (frames.load() < atLeast && std::chrono::steady_clock::now() < end) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return frames.load() >= atLeast;
}

} // namespace

TEST(AudioInput, ListsTheInputs) {
    const auto devices = AudioInput::devices();
    if (devices.empty()) GTEST_SKIP() << "no audio input here";
    int defaults = 0;
    for (const auto& d : devices) {
        EXPECT_GT(d.channels, 0u) << d.name;
        EXPECT_GT(d.sampleRate, 0u) << d.name;
        EXPECT_FALSE(d.name.empty());
        if (d.isDefault) ++defaults;
    }
    EXPECT_LE(defaults, 1);
}

TEST(AudioInput, CapturesUntilClosed) {
    if (AudioInput::devices().empty()) GTEST_SKIP() << "no audio input here";
    AudioInput input;
    std::atomic<uint64_t> frames{0};
    std::atomic<uint32_t> channelsSeen{0};
    ASSERT_TRUE(input.open({}, [&](const float*, uint32_t n, uint32_t channels) {
        frames += n;
        channelsSeen = channels;
    })) << input.error();
    EXPECT_TRUE(input.isOpen());
    EXPECT_GT(input.sampleRate(), 0u);
    EXPECT_GT(input.channels(), 0u);
    // Half a second of sound arrives, whatever it is (silence counts).
    EXPECT_TRUE(waitFor(frames, input.sampleRate() / 2, std::chrono::seconds(3)))
        << frames.load() << " frames in 3 s at " << input.sampleRate() << " Hz";
    EXPECT_EQ(channelsSeen.load(), input.channels());
    input.close();
    EXPECT_FALSE(input.isOpen());
    const uint64_t after = frames.load();
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    EXPECT_EQ(frames.load(), after) << "no callback after close()";
}

TEST(AudioInput, ASecondDeviceByItsId) {
    const auto devices = AudioInput::devices();
    if (devices.empty()) GTEST_SKIP() << "no audio input here";
    AudioInput input;
    std::atomic<uint64_t> frames{0};
    AudioInputDescriptor d;
    d.deviceId = devices.back().id;
    ASSERT_TRUE(input.open(d, [&](const float*, uint32_t n, uint32_t) { frames += n; })) << input.error();
    EXPECT_TRUE(waitFor(frames, 1, std::chrono::seconds(3)));
    input.close();
}

TEST(AudioInput, AnUnknownDeviceIsRefused) {
    AudioInput input;
    AudioInputDescriptor d;
    d.deviceId = "no-such-device";
    EXPECT_FALSE(input.open(d, [](const float*, uint32_t, uint32_t) {}));
    EXPECT_FALSE(input.error().empty());
    EXPECT_FALSE(input.isOpen());
}
