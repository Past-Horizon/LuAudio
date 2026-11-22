#include <LuAudio/Common.h>

#include <LuAudio/Audio/Codecs/Callbacks.h>

#include <cstdio>
#include <limits>

namespace LuAudio::Audio::Callbacks {

std::size_t Read(IByteStream& stream, void* destination, std::size_t maxBytes) noexcept
{
    if (destination == nullptr || maxBytes == 0) {
        return 0;
    }
    return stream.Read(destination, maxBytes);
}

bool Seek(IByteStream& stream, std::int64_t offset, int origin) noexcept
{
    const std::uint64_t size = stream.Size();
    std::uint64_t base = 0;
    if (origin == SEEK_CUR) {
        base = stream.Tell();
    } else if (origin == SEEK_END) {
        base = size;
    } else if (origin != SEEK_SET) {
        return false;
    }

    std::uint64_t target = 0;
    if (offset >= 0) {
        const auto positiveOffset = static_cast<std::uint64_t>(offset);
        if (positiveOffset > std::numeric_limits<std::uint64_t>::max() - base) {
            return false;
        }
        target = base + positiveOffset;
    } else {
        const auto negativeOffset = static_cast<std::uint64_t>(-(offset + 1)) + 1;
        if (negativeOffset > base) {
            return false;
        }
        target = base - negativeOffset;
    }
    return stream.Seek(target);
}

std::uint64_t Tell(const IByteStream& stream) noexcept
{
    return stream.Tell();
}

}