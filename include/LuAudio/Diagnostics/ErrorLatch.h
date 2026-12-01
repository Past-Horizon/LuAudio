#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

#include <LuAudio/Core/Result.h>

namespace LuAudio::Diagnostics {

/**
 * @summary Stores the first failure without locking the calling thread.
 */
class ErrorLatch final {
public:
    static constexpr std::size_t MessageCapacity = 512;

    ErrorLatch() noexcept;

    /**
     * @summary Stores the first unsuccessful result.
     * @param result Failure to preserve.
     */
    void Latch(const Core::Result& result) noexcept;
    /** @summary Checks whether a failure has been stored. */
    bool HasError() const noexcept;
    /**
     * @summary Gets the stored failure.
     * @returns The stored failure, or success when empty.
     */
    Core::Result Get() const;
    /** @summary Clears the stored failure. */
    void Clear() noexcept;

private:
    static_assert(std::atomic<char>::is_always_lock_free);
    static_assert(std::atomic<std::uint8_t>::is_always_lock_free);
    static_assert(std::atomic<std::size_t>::is_always_lock_free);

    std::array<std::atomic<char>, MessageCapacity> message_{};
    std::atomic<std::size_t> messageLength_{0};
    std::atomic<std::uint8_t> code_{
        static_cast<std::uint8_t>(Core::ResultCode::Success)};
    std::atomic<std::uint8_t> state_{0};
};

}
