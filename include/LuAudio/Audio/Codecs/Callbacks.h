#pragma once

#include <LuAudio/Common.h>

#include <cstddef>
#include <cstdint>

#include <LuAudio/Audio/Sources/IByteStream.h>

namespace LuAudio::Audio::Callbacks {

// @note third party can't consume LuAudio result objects, so we use this

/**
 * @summary Reads a bounded number of bytes from a byte stream.
 * @returns The number of bytes read. Zero indicates invalid input or EOF.
 */
std::size_t Read(IByteStream& stream, void* destination, std::size_t maxBytes) noexcept;

/**
 * @summary Applies a signed seek relative to a standard stream origin.
 * @returns True when the target position is valid and was applied.
 */
bool Seek(IByteStream& stream, std::int64_t offset, int origin) noexcept;

/**
 * @summary Gets the current stream position.
 * @returns The current byte position.
 */
std::uint64_t Tell(const IByteStream& stream) noexcept;

}