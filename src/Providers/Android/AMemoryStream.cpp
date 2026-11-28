#include <LuAudio/Common.h>

#if defined(__ANDROID__)

#if __ANDROID_API__ >= 26
#include <android/sharedmem.h>
#endif
#if __ANDROID_API__ < 28
#include <sys/syscall.h>
#endif
#if __ANDROID_API__ >= 28
#include <media/NdkMediaDataSource.h>
#endif

#include <limits>
#include <sys/mman.h>
#include <unistd.h>

#include <LuAudio/Providers/Android/AMemoryStream.h>

namespace LuAudio::Providers::Android {

#if __ANDROID_API__ < 28
namespace {

int CreateBackingFile(std::size_t size, bool& sharedMemory)
{
    sharedMemory = false;
    int fileDescriptor = static_cast<int>(syscall(SYS_memfd_create, "LuAudio", 0));
    if (fileDescriptor >= 0) {
        if (ftruncate(fileDescriptor, static_cast<off_t>(size)) == 0) {
            return fileDescriptor;
        }
        close(fileDescriptor);
    }

#if __ANDROID_API__ >= 26
    fileDescriptor = ASharedMemory_create("LuAudio", size);
    sharedMemory = fileDescriptor >= 0;
    return fileDescriptor;
#else
    return -1;
#endif
}

}
#endif

class AMemoryStream::Implementation final {
public:
    explicit Implementation(std::shared_ptr<const std::vector<std::byte>> data)
        : data_(std::move(data))
    {
    }

    ~Implementation()
    {
#if __ANDROID_API__ >= 28
        if (source_ != nullptr) {
            AMediaDataSource_delete(source_);
        }
#else
        if (fileDescriptor_ >= 0) {
            close(fileDescriptor_);
        }
#endif
    }

    media_status_t Attach(AMediaExtractor* extractor)
    {
        if (extractor == nullptr || data_ == nullptr || data_->empty()) {
            return AMEDIA_ERROR_INVALID_PARAMETER;
        }
#if __ANDROID_API__ >= 28
        source_ = AMediaDataSource_new();
        if (source_ == nullptr) {
            return AMEDIA_ERROR_UNKNOWN;
        }
        AMediaDataSource_setUserdata(source_, this);
        AMediaDataSource_setReadAt(source_, &ReadAt);
        AMediaDataSource_setGetSize(source_, &GetSize);
        AMediaDataSource_setClose(source_, &Close);
        return AMediaExtractor_setDataSourceCustom(extractor, source_);
#else
        if (data_->size() > static_cast<std::size_t>(std::numeric_limits<off_t>::max())) {
            return AMEDIA_ERROR_INVALID_PARAMETER;
        }
        bool sharedMemory = false;
        fileDescriptor_ = CreateBackingFile(data_->size(), sharedMemory);
        if (fileDescriptor_ < 0) {
            return AMEDIA_ERROR_UNKNOWN;
        }
        void* mapping = mmap(nullptr, data_->size(), PROT_READ | PROT_WRITE, MAP_SHARED,
            fileDescriptor_, 0);
        if (mapping == MAP_FAILED) {
            close(fileDescriptor_);
            fileDescriptor_ = -1;
            return AMEDIA_ERROR_UNKNOWN;
        }
        std::memcpy(mapping, data_->data(), data_->size());
        munmap(mapping, data_->size());
#if __ANDROID_API__ >= 26
        if (sharedMemory && ASharedMemory_setProt(fileDescriptor_, PROT_READ) != 0) {
            close(fileDescriptor_);
            fileDescriptor_ = -1;
            return AMEDIA_ERROR_UNKNOWN;
        }
#endif
        return AMediaExtractor_setDataSourceFd(extractor, fileDescriptor_, 0,
            static_cast<off64_t>(data_->size()));
#endif
    }

private:
#if __ANDROID_API__ >= 28
    static ssize_t ReadAt(void* userData, off64_t offset, void* destination, size_t size)
    {
        auto* self = static_cast<Implementation*>(userData);
        if (self == nullptr || offset < 0 || (destination == nullptr && size != 0)) {
            return -1;
        }
        const auto position = static_cast<std::uint64_t>(offset);
        if (position >= self->data_->size()) {
            return -1;
        }
        const auto available = self->data_->size() - static_cast<std::size_t>(position);
        const auto count = std::min({size, available,
            static_cast<std::size_t>(std::numeric_limits<ssize_t>::max())});
        if (count != 0) {
            std::memcpy(destination, self->data_->data() + position, count);
        }
        return static_cast<ssize_t>(count);
    }

    static off64_t GetSize(void* userData)
    {
        const auto* self = static_cast<const Implementation*>(userData);
        if (self == nullptr || self->data_->size() >
            static_cast<std::size_t>(std::numeric_limits<off64_t>::max())) {
            return -1;
        }
        return static_cast<off64_t>(self->data_->size());
    }

    static void Close(void*)
    {
    }

    AMediaDataSource* source_ = nullptr;
#else
    int fileDescriptor_ = -1;
#endif
    std::shared_ptr<const std::vector<std::byte>> data_;
};

AMemoryStream::AMemoryStream(std::shared_ptr<const std::vector<std::byte>> data)
    : implementation_(std::make_unique<Implementation>(std::move(data)))
{
}

AMemoryStream::~AMemoryStream() = default;

media_status_t AMemoryStream::Attach(AMediaExtractor* extractor)
{
    return implementation_->Attach(extractor);
}

}

#endif