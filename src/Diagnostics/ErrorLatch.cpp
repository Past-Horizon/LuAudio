#include <LuAudio/Diagnostics/ErrorLatch.h>

#include <string>
#include <string_view>

namespace LuAudio::Diagnostics {

ErrorLatch::ErrorLatch() noexcept = default;

void ErrorLatch::Latch(const Core::Result& result) noexcept
{
    if (result.Succeeded()) {
        return;
    }

    std::uint8_t expected = 0;
    if (!state_.compare_exchange_strong(
            expected, 1, std::memory_order_acq_rel, std::memory_order_relaxed)) {
        return;
    }

    const auto& message = result.Message();
    const bool truncated = message.size() >= MessageCapacity;
    constexpr std::string_view marker = "... [message truncated]";
    const std::size_t length = truncated ? MessageCapacity - 1 : message.size();
    const std::size_t prefixLength = truncated ? length - marker.size() : length;

    for (std::size_t index = 0; index < prefixLength; ++index) {
        message_[index].store(message[index], std::memory_order_relaxed);
    }
    for (std::size_t index = prefixLength; index < length; ++index) {
        message_[index].store(marker[index - prefixLength], std::memory_order_relaxed);
    }
    message_[length].store('\0', std::memory_order_relaxed);
    messageLength_.store(length, std::memory_order_relaxed);
    code_.store(static_cast<std::uint8_t>(result.Code()), std::memory_order_relaxed);
    state_.store(2, std::memory_order_release);
}

bool ErrorLatch::HasError() const noexcept
{
    return state_.load(std::memory_order_acquire) != 0;
}

Core::Result ErrorLatch::Get() const
{
    if (state_.load(std::memory_order_acquire) != 2) {
        return Core::Result::Success();
    }

    const std::size_t length = messageLength_.load(std::memory_order_relaxed);
    std::array<char, MessageCapacity> message{};
    for (std::size_t index = 0; index < length; ++index) {
        message[index] = message_[index].load(std::memory_order_relaxed);
    }
    return Core::Result::Failure(
        static_cast<Core::ResultCode>(code_.load(std::memory_order_relaxed)),
        std::string(message.data(), length));
}

void ErrorLatch::Clear() noexcept
{
    state_.store(0, std::memory_order_release);
    messageLength_.store(0, std::memory_order_relaxed);
    code_.store(static_cast<std::uint8_t>(Core::ResultCode::Success),
        std::memory_order_relaxed);
}

}
