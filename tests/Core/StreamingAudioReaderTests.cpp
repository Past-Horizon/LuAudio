#include <LuAudio/Audio/Contracts/IAudioDecoder.h>
#include <LuAudio/Audio/Playback/AudioMixer.h>
#include <LuAudio/Audio/Playback/AudioPlayer.h>
#include <LuAudio/Audio/Sources/StreamingAudioReader.h>
#include <LuAudio/Audio/Contracts/AudioStreamConfig.h>

#include <algorithm>
#include <functional>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace {

using namespace LuAudio::Audio;

class FailingDecoder final : public IAudioDecoder {
public:
    LuAudio::Core::Result Open(const AudioFile&, DecoderInfo& destination) override
    {
        destination.format = {48000, 1, SampleType::Float32, ChannelLayout::Interleaved};
        destination.frameCount = 4;
        return LuAudio::Core::Result::Success();
    }

    LuAudio::Core::Result Read(std::vector<float>& destination, std::size_t,
        std::size_t& framesRead) override
    {
        framesRead = 0;
        if (hasReturnedFrames_) {
            return LuAudio::Core::Result::Failure(LuAudio::Core::ResultCode::ProcessingFailed, "deliberate decoder failure");
        }

        hasReturnedFrames_ = true;
        destination = {0.25F, -0.5F};
        framesRead = destination.size();
        return LuAudio::Core::Result::Success();
    }

    LuAudio::Core::Result Seek(std::uint64_t) override
    {
        return LuAudio::Core::Result::Success();
    }

    bool EndOfFile() const noexcept override
    {
        return false;
    }

private:
    bool hasReturnedFrames_ = false;
};

class UnderflowThenEndDecoder final : public IAudioDecoder {
public:
    LuAudio::Core::Result Open(const AudioFile&, DecoderInfo& destination) override
    {
        destination.format = {48000, 1, SampleType::Float32, ChannelLayout::Interleaved};
        destination.frameCount = 2;
        return LuAudio::Core::Result::Success();
    }

    LuAudio::Core::Result Read(std::vector<float>& destination, std::size_t,
        std::size_t& framesRead) override
    {
        destination.clear();
        framesRead = 0;
        if (readCount_++ == 0) {
            return LuAudio::Core::Result::Success();
        }
        if (!returnedFrames_) {
            returnedFrames_ = true;
            destination = {0.75F, -0.25F};
            framesRead = destination.size();
            return LuAudio::Core::Result::Success();
        }

        endOfFile_ = true;
        return LuAudio::Core::Result::Success();
    }

    LuAudio::Core::Result Seek(std::uint64_t) override
    {
        return LuAudio::Core::Result::Success();
    }

    bool EndOfFile() const noexcept override
    {
        return endOfFile_;
    }

private:
    std::size_t readCount_ = 0;
    bool returnedFrames_ = false;
    bool endOfFile_ = false;
};

class TestReader final : public IAudioReader {
public:
    TestReader(std::size_t& readCount, bool fail, float value, std::string message)
        : readCount_(readCount), fail_(fail), value_(value), message_(std::move(message))
    {
    }

    LuAudio::Core::Result Read(AudioBuffer& destination) override
    {
        ++readCount_;
        if (fail_) {
            return LuAudio::Core::Result::Failure(LuAudio::Core::ResultCode::ProcessingFailed, message_);
        }
        std::fill_n(destination.Data(), destination.SampleCount(), value_);
        position_ += destination.FrameCount();
        return LuAudio::Core::Result::Success();
    }

    LuAudio::Core::Result Seek(std::uint64_t frame) override
    {
        position_ = frame;
        return LuAudio::Core::Result::Success();
    }

    LuAudio::Core::Result Rewind() override
    {
        return Seek(0);
    }

    std::uint64_t Position() const noexcept override { return position_; }
    bool EndOfFile() const noexcept override { return position_ >= frameCount_; }
    bool IsOpen() const noexcept override { return true; }
    const AudioFormat& Format() const noexcept override { return format_; }
    std::uint64_t FrameCount() const noexcept override { return frameCount_; }
    std::uint64_t FramesRemaining() const noexcept override
    {
        return frameCount_ > position_ ? frameCount_ - position_ : 0;
    }
    bool CanSeek() const noexcept override { return true; }

private:
    std::size_t& readCount_;
    bool fail_;
    float value_;
    std::string message_;
    AudioFormat format_{48000, 1, SampleType::Float32, ChannelLayout::Interleaved};
    std::uint64_t position_ = 0;
    std::uint64_t frameCount_ = 128;
};

class TestBackend final : public IAudioBackend {
public:
    LuAudio::Core::Result Open(const AudioStreamConfig& requestedConfig) override
    {
        config_ = requestedConfig;
        return LuAudio::Core::Result::Success();
    }
    LuAudio::Core::Result Start() override { return LuAudio::Core::Result::Success(); }
    LuAudio::Core::Result Recover() override { return LuAudio::Core::Result::Success(); }
    LuAudio::Core::Result Stop() override { return LuAudio::Core::Result::Success(); }
    void Close() noexcept override {}
    void SetCallback(AudioCallback callback) override { callback_ = std::move(callback); }
    const AudioStreamConfig& ActualConfig() const noexcept override { return config_; }

    void Render(AudioBuffer& buffer)
    {
        if (callback_) {
            callback_(buffer);
        }
    }

private:
    AudioStreamConfig config_;
    AudioCallback callback_;
};

bool Check(bool condition, const char* message)
{
    if (condition) {
        return true;
    }
    std::cerr << message << '\n';
    return false;
}

}

int main()
{
    using namespace LuAudio::Audio;

    StreamingAudioReader reader(std::make_unique<FailingDecoder>());
    const LuAudio::Core::Result openResult = reader.Open(AudioFile("decoder-test.wav", AudioFileType::Wav),
        AudioFileType::Wav);
    if (!Check(openResult.Succeeded(), "reader should open")) {
        return 1;
    }

    AudioBuffer buffer(reader.Format(), 4);
    const LuAudio::Core::Result readResult = reader.ReadFully(buffer);
    if (!Check(!readResult.Succeeded(), "decoder failure should reach ReadFully") ||
        !Check(readResult.Message() == "deliberate decoder failure",
            "reader should preserve the decoder's error") ||
        !Check(buffer.FrameCount() == 2, "ReadFully should retain frames read before failure") ||
        !Check(buffer.Data()[0] == 0.25F && buffer.Data()[1] == -0.5F,
            "buffered samples should be preserved") ||
        !Check(reader.Position() == 2, "reader position should include delivered frames") ||
        !Check(!reader.EndOfFile(), "decoder failure must not be reported as clean EOF")) {
        return 1;
    }

    AudioBuffer nextBlock(reader.Format(), 1);
    const LuAudio::Core::Result repeatedResult = reader.Read(nextBlock);
    if (!Check(!repeatedResult.Succeeded(), "latched decoder failure should remain observable") ||
        !Check(repeatedResult.Message() == readResult.Message(),
            "repeated reads should return the latched failure")) {
        return 1;
    }

    StreamingAudioReader cleanReader(std::make_unique<UnderflowThenEndDecoder>());
    const LuAudio::Core::Result cleanOpenResult = cleanReader.Open(
        AudioFile("underflow-test.wav", AudioFileType::Wav), AudioFileType::Wav);
    if (!Check(cleanOpenResult.Succeeded(), "reader with temporary underflow should open")) {
        return 1;
    }

    AudioBuffer cleanBuffer(cleanReader.Format(), 4);
    const LuAudio::Core::Result cleanReadResult = cleanReader.ReadFully(cleanBuffer);
    if (!Check(cleanReadResult.Succeeded(), "temporary underflow should not become an error") ||
        !Check(cleanBuffer.FrameCount() == 2, "clean EOF should return the available frames") ||
        !Check(cleanBuffer.Data()[0] == 0.75F && cleanBuffer.Data()[1] == -0.25F,
            "clean EOF should preserve decoded samples") ||
        !Check(cleanReader.EndOfFile(), "decoder-reported end should remain clean EOF")) {
        return 1;
    }

    AudioStreamConfig config;
    config.format = {48000, 1, SampleType::Float32, ChannelLayout::Interleaved};
    config.framesPerBuffer = 4;

    std::size_t playerReads = 0;
    TestBackend playerBackend;
    AudioPlayer player(playerBackend);
    const LuAudio::Core::Result playerOpenResult = player.Open(
        std::make_unique<TestReader>(playerReads, true, 0.0F, "player source failed"), config);
    if (!Check(playerOpenResult.Succeeded(), "player should open with a seekable reader")) {
        return 1;
    }
    AudioBuffer playerBuffer(config.format, config.framesPerBuffer);
    std::fill_n(playerBuffer.Data(), playerBuffer.SampleCount(), 1.0F);
    playerBackend.Render(playerBuffer);
    const LuAudio::Core::Result playerError = player.LastError();
    if (!Check(!playerError.Succeeded(), "player should expose reader failures") ||
        !Check(playerError.Message() == "player source failed",
            "player should preserve the reader error message") ||
        !Check(std::all_of(playerBuffer.Data(),
                playerBuffer.Data() + playerBuffer.SampleCount(),
                [](float sample) { return sample == 0.0F; }),
            "player should render silence after a reader failure")) {
        return 1;
    }
    playerBackend.Render(playerBuffer);
    if (!Check(playerReads == 1, "player should not repeatedly read a failed source") ||
        !Check(!player.Start().Succeeded(), "player should not restart after a latched failure") ||
        !Check(!player.Seek(0).Succeeded(), "player should reject seeks after a latched failure")) {
        return 1;
    }
    player.Close();

    std::size_t failedMixerReads = 0;
    std::size_t healthyMixerReads = 0;
    TestBackend mixerBackend;
    AudioMixer mixer(mixerBackend, 2);
    if (!Check(mixer.Open(config).Succeeded(), "mixer should open")) {
        return 1;
    }
    AudioMixer::SourceId failedSource = 0;
    AudioMixer::SourceId healthySource = 0;
    if (!Check(mixer.AddSource(std::make_unique<TestReader>(
                failedMixerReads, true, 0.0F, "mixer source failed"), failedSource).Succeeded(),
            "mixer should accept a failing test source") ||
        !Check(mixer.AddSource(std::make_unique<TestReader>(
                healthyMixerReads, false, 0.5F, ""), healthySource).Succeeded(),
            "mixer should accept a healthy test source")) {
        return 1;
    }

    AudioBuffer mixerBuffer(config.format, config.framesPerBuffer);
    mixerBackend.Render(mixerBuffer);
    const LuAudio::Core::Result sourceError = mixer.SourceError(failedSource);
    if (!Check(!sourceError.Succeeded(), "mixer should expose a source read failure") ||
        !Check(sourceError.Message() == "mixer source failed",
            "mixer should preserve the source error message") ||
        !Check(mixer.SourceError(healthySource).Succeeded(),
            "healthy mixer sources should have no error") ||
        !Check(!mixer.SeekSource(failedSource, 0).Succeeded(),
            "mixer should reject seeks for a latched failed source") ||
        !Check(mixerBuffer.Data()[0] == 0.5F,
            "a failed source should not mute healthy mixer sources")) {
        return 1;
    }

    mixerBackend.Render(mixerBuffer);
    if (!Check(failedMixerReads == 1, "mixer should mute a failed source after its first error") ||
        !Check(healthyMixerReads == 2, "mixer should continue rendering healthy sources") ||
        !Check(mixerBuffer.Data()[0] == 0.5F,
            "healthy mixer output should continue after another source fails")) {
        return 1;
    }
    mixer.Close();

    return 0;
}
