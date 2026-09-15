#pragma once

#include <LuAudio/Common.h>

#include <cstddef>
#include <cstdint>
#include <memory>

#include <LuAudio/Audio/Sources/AudioFile.h>

namespace LuAudio::Audio {

/**
 * @summary Provides seekable access to encoded audio bytes.
 */
class IByteStream {
public:
    virtual ~IByteStream() = default;

    virtual std::size_t Read(void* destination, std::size_t maxBytes) = 0;
    virtual bool Seek(std::uint64_t offset) = 0;
    virtual std::uint64_t Tell() const noexcept = 0;
    virtual std::uint64_t Size() const noexcept = 0;
};

/**
 * @summary Creates a byte stream for a file or memory-backed audio source.
 */
std::unique_ptr<IByteStream> MakeByteStream(const AudioFile& source);

}