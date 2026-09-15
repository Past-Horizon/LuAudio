#include <LuAudio/Common.h>

#include <LuAudio/Audio/Sources/IByteStream.h>

#include <algorithm>
#include <fstream>
#include <limits>

namespace LuAudio::Audio {
namespace {

class FileByteStream final : public IByteStream {
public:
    explicit FileByteStream(const std::string& path)
    {
        stream_.open(path, std::ios::binary);
        if (!stream_) {
            return;
        }
        stream_.seekg(0, std::ios::end);
        const std::streamoff size = stream_.tellg();
        if (size < 0) {
            stream_.close();
            return;
        }
        size_ = static_cast<std::uint64_t>(size);
        stream_.clear();
        stream_.seekg(0, std::ios::beg);
        if (!stream_) {
            stream_.close();
            size_ = 0;
        }
    }

    bool IsOpen() const noexcept { return stream_.is_open(); }

    std::size_t Read(void* destination, std::size_t maxBytes) override
    {
        if (!stream_ || destination == nullptr || maxBytes == 0 || position_ >= size_) {
            return 0;
        }
        const std::uint64_t remaining = size_ - position_;
        const std::uint64_t requested = std::min<std::uint64_t>(remaining, maxBytes);
        const std::uint64_t count = std::min<std::uint64_t>(requested,
            static_cast<std::uint64_t>(std::numeric_limits<std::streamsize>::max()));
        stream_.read(static_cast<char*>(destination), static_cast<std::streamsize>(count));
        const std::size_t bytesRead = static_cast<std::size_t>(stream_.gcount());
        position_ += bytesRead;
        return bytesRead;
    }

    bool Seek(std::uint64_t offset) override
    {
        if (offset > size_) {
            return false;
        }
        stream_.clear();
        stream_.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
        if (!stream_) {
            return false;
        }
        position_ = offset;
        return true;
    }

    std::uint64_t Tell() const noexcept override
    {
        return position_;
    }

    std::uint64_t Size() const noexcept override { return size_; }

private:
    std::ifstream stream_;
    std::uint64_t size_ = 0;
    std::uint64_t position_ = 0;
};

class MemoryByteStream final : public IByteStream {
public:
    explicit MemoryByteStream(std::shared_ptr<const std::vector<std::byte>> data)
        : data_(std::move(data))
    {
    }

    std::size_t Read(void* destination, std::size_t maxBytes) override
    {
        if (data_ == nullptr || destination == nullptr || maxBytes == 0 || position_ >= Size()) {
            return 0;
        }
        const std::size_t available = data_->size() - position_;
        const std::size_t count = std::min(maxBytes, available);
        std::memcpy(destination, data_->data() + position_, count);
        position_ += count;
        return count;
    }

    bool Seek(std::uint64_t offset) override
    {
        if (data_ == nullptr || offset > Size() || offset >
            static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
            return false;
        }
        position_ = static_cast<std::size_t>(offset);
        return true;
    }

    std::uint64_t Tell() const noexcept override { return position_; }

    std::uint64_t Size() const noexcept override { return data_ == nullptr ? 0 : data_->size(); }

private:
    std::shared_ptr<const std::vector<std::byte>> data_;
    std::size_t position_ = 0;
};

}

std::unique_ptr<IByteStream> MakeByteStream(const AudioFile& source)
{
    if (!source.IsValid()) {
        return nullptr;
    }
    if (source.Kind() == AudioSourceKind::Memory) {
        const auto data = source.Data();
        return data == nullptr || data->empty() ? nullptr :
            std::make_unique<MemoryByteStream>(data);
    }
    auto stream = std::make_unique<FileByteStream>(source.Path());
    return stream->IsOpen() ? std::move(stream) : nullptr;
}

}