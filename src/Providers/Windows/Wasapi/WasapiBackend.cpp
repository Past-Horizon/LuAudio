#include <utility>

#include <LuAudio/Providers/Windows/Wasapi/WasapiBackend.h>
#include <LuAudio/Diagnostics/Logger.h>

namespace LuAudio::Providers::Windows::Wasapi {

WasapiBackend::WasapiBackend()
    : device_(std::make_unique<WasapiDevice>())
{
    Diagnostics::Log::Info("WASAPI backend created");
}

WasapiBackend::~WasapiBackend() = default;

Core::Result WasapiBackend::Open(const Audio::AudioStreamConfig& requestedConfig)
{
    Diagnostics::Log::Debug("Opening WASAPI backend");
    return device_->Open(requestedConfig);
}

Core::Result WasapiBackend::Start()
{
    Diagnostics::Log::Info("Starting WASAPI backend");
    return device_->Start(callback_);
}

Core::Result WasapiBackend::Recover()
{
    return device_->Recover();
}

Core::Result WasapiBackend::Stop()
{
    Diagnostics::Log::Debug("Stopping WASAPI backend");
    return device_->Stop();
}

void WasapiBackend::Close() noexcept
{
    Diagnostics::Log::Info("Closing WASAPI backend");
    device_->Close();
}

void WasapiBackend::SetCallback(Audio::AudioCallback callback)
{
    Diagnostics::Log::Trace("WASAPI audio callback updated");
    callback_ = std::move(callback);
}

const Audio::AudioStreamConfig& WasapiBackend::ActualConfig() const noexcept
{
    return device_->ActualConfig();
}

}
