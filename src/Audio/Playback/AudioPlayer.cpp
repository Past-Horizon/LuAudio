#include <LuAudio/Common.h>

#include <LuAudio/Audio/Playback/AudioPlayer.h>

namespace LuAudio::Audio {

namespace {

bool FormatsMatch(const AudioFormat& left, const AudioFormat& right)
{
    return left.sampleRate == right.sampleRate &&
        left.channelCount == right.channelCount &&
        left.sampleType == right.sampleType &&
        left.channelLayout == right.channelLayout;
}

const Core::Result kEffectProcessingFailure =
    Core::Result::Failure(Core::ResultCode::ProcessingFailed, "Audio player effect processing failed");

}

AudioPlayer::AudioPlayer(IAudioBackend& backend)
    : backend_(backend), renderError_(std::make_shared<Diagnostics::ErrorLatch>())
{
}

AudioPlayer::~AudioPlayer()
{
    Close();
}

Core::Result AudioPlayer::Open(std::unique_ptr<IAudioReader> reader, const AudioStreamConfig& requestedConfig)
{
    if (open_) {
        return Core::Result::Failure(Core::ResultCode::InvalidState, "Audio player is already open");
    }
    if (!reader || !reader->IsOpen()) {
        return Core::Result::Failure(Core::ResultCode::InvalidArgument, "Audio player requires an open reader");
    }
    if (!reader->CanSeek()) {
        return Core::Result::Failure(Core::ResultCode::InvalidArgument, "Audio player requires a seekable reader");
    }
    if (!requestedConfig.IsValid() || !FormatsMatch(reader->Format(), requestedConfig.format)) {
        return Core::Result::Failure(Core::ResultCode::InvalidArgument, "Reader and backend formats do not match");
    }

    const auto result = backend_.Open(requestedConfig);
    if (!result.Succeeded()) {
        return result;
    }
    if (!FormatsMatch(reader->Format(), backend_.ActualConfig().format)) {
        backend_.Close();
        return Core::Result::Failure(Core::ResultCode::BackendUnavailable, "Backend format does not match reader format");
    }

    reader_ = std::move(reader);
    renderError_->Clear();
    position_.store(reader_->Position(), std::memory_order_release);
    requestedPosition_.store(reader_->Position(), std::memory_order_release);
    pendingSeek_.store(0, std::memory_order_relaxed);
    seekPending_.store(false, std::memory_order_release);
    endOfFile_.store(reader_->EndOfFile(), std::memory_order_release);
    backend_.SetCallback([this](AudioBuffer& buffer) { Render(buffer); });
    open_ = true;
    return Core::Result::Success();
}

Core::Result AudioPlayer::Start()
{
    if (!open_) {
        return Core::Result::Failure(Core::ResultCode::InvalidState, "Audio player is not open");
    }
    const Core::Result renderError = LastError();
    if (!renderError.Succeeded()) {
        return renderError;
    }
    const auto result = backend_.Start();
    if (result.Succeeded()) {
        return result;
    }

    const auto recoveryResult = RecoverBackend();
    if (!recoveryResult.Succeeded()) {
        return recoveryResult;
    }
    return backend_.Start();
}

Core::Result AudioPlayer::RecoverBackend()
{
    if (!open_ || !reader_) {
        return Core::Result::Failure(Core::ResultCode::InvalidState, "Audio player is not open");
    }
    const Core::Result renderError = LastError();
    if (!renderError.Succeeded()) {
        return renderError;
    }

    const auto result = backend_.Recover();
    if (!result.Succeeded()) {
        return result;
    }
    if (!FormatsMatch(reader_->Format(), backend_.ActualConfig().format)) {
        return Core::Result::Failure(Core::ResultCode::BackendUnavailable, "Recovered backend format does not match reader");
    }

    backend_.SetCallback([this](AudioBuffer& buffer) { Render(buffer); });
    return Core::Result::Success();
}

Core::Result AudioPlayer::Pause()
{
    if (!open_) {
        return Core::Result::Failure(Core::ResultCode::InvalidState, "Audio player is not open");
    }
    if (paused_) {
        return Core::Result::Success();
    }

    const auto result = backend_.Stop();
    if (result.Succeeded()) {
        paused_ = true;
    }
    return result;
}

Core::Result AudioPlayer::Resume()
{
    if (!open_) {
        return Core::Result::Failure(Core::ResultCode::InvalidState, "Audio player is not open");
    }
    if (!paused_) {
        return Core::Result::Success();
    }

    const auto result = Start();
    if (result.Succeeded()) {
        paused_ = false;
    }
    return result;
}

Core::Result AudioPlayer::Stop()
{
    if (!open_) {
        return Core::Result::Failure(Core::ResultCode::InvalidState, "Audio player is not open");
    }
    return backend_.Stop();
}

void AudioPlayer::Close() noexcept
{
    if (!open_) {
        return;
    }
    backend_.Stop();
    backend_.Close();
    backend_.SetCallback({});
    reader_.reset();
    paused_ = false;
    seekPending_.store(false, std::memory_order_release);
    endOfFile_.store(false, std::memory_order_release);
    open_ = false;
}

Core::Result AudioPlayer::Seek(std::uint64_t frame)
{
    if (!open_) {
        return Core::Result::Failure(Core::ResultCode::InvalidState, "Audio player is not open");
    }
    const Core::Result renderError = LastError();
    if (!renderError.Succeeded()) {
        return renderError;
    }
    if (frame > reader_->FrameCount()) {
        return Core::Result::Failure(Core::ResultCode::InvalidArgument, "Audio seek position is outside the source");
    }

    pendingSeek_.store(frame, std::memory_order_relaxed);
    requestedPosition_.store(frame, std::memory_order_release);
    seekPending_.store(true, std::memory_order_release);
    return Core::Result::Success();
}

Core::Result AudioPlayer::Rewind()
{
    return Seek(0);
}

void AudioPlayer::SetEffectChain(AudioEffectChain* chain) noexcept
{
    effectChain_ = chain;
}

std::uint64_t AudioPlayer::Position() const noexcept
{
    return position_.load(std::memory_order_acquire);
}

std::uint64_t AudioPlayer::RequestedPosition() const noexcept
{
    return requestedPosition_.load(std::memory_order_acquire);
}

std::uint64_t AudioPlayer::FrameCount() const noexcept
{
    return reader_ ? reader_->FrameCount() : 0;
}

const AudioFormat& AudioPlayer::Format() const noexcept
{
    static const AudioFormat defaultFormat{};
    return reader_ ? reader_->Format() : defaultFormat;
}

bool AudioPlayer::EndOfFile() const noexcept
{
    return endOfFile_.load(std::memory_order_acquire);
}

Core::Result AudioPlayer::LastError() const
{
    return renderError_->Get();
}

bool AudioPlayer::IsOpen() const noexcept
{
    return open_;
}

bool AudioPlayer::IsPaused() const noexcept
{
    return paused_;
}

void AudioPlayer::Render(AudioBuffer& buffer) noexcept
{
    if (renderError_->HasError()) {
        buffer.Clear();
        return;
    }
    if (!reader_) {
        buffer.Clear();
        return;
    }

    if (seekPending_.exchange(false, std::memory_order_acq_rel)) {
        const auto result = reader_->Seek(pendingSeek_.load(std::memory_order_acquire));
        if (!result.Succeeded()) {
            renderError_->Latch(result);
            buffer.Clear();
            return;
        }
        position_.store(reader_->Position(), std::memory_order_release);
        endOfFile_.store(reader_->EndOfFile(), std::memory_order_release);
    }

    const auto result = reader_->Read(buffer);
    if (!result.Succeeded()) {
        renderError_->Latch(result);
        buffer.Clear();
        return;
    }
    if (effectChain_ != nullptr && !effectChain_->Process(buffer)) {
        renderError_->Latch(kEffectProcessingFailure);
        buffer.Clear();
        return;
    }
    position_.store(reader_->Position(), std::memory_order_release);
    endOfFile_.store(reader_->EndOfFile(), std::memory_order_release);
}

}