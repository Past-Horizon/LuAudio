#include <LuAudio/Common.h>

#if defined(_WIN32)

#include <windows.h>
#include <mfidl.h>
#include <mfobjects.h>
#include <objidl.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <new>

#include <LuAudio/Providers/Windows/WMemoryStream.h>

#if defined(__MINGW32__)
extern "C" HRESULT WINAPI MFCreateMFByteStreamOnStream(
    IStream* stream, IMFByteStream** byteStream);
#endif

namespace LuAudio::Providers::Windows {
namespace {

class WMemoryStream final : public IStream {
public:
    explicit WMemoryStream(std::shared_ptr<const std::vector<std::byte>> data)
        : data_(std::move(data))
    {
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID identifier, void** object) override
    {
        if (object == nullptr) {
            return E_POINTER;
        }
        *object = nullptr;
        if (identifier == IID_IUnknown || identifier == IID_ISequentialStream ||
            identifier == IID_IStream) {
            *object = static_cast<IStream*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }

    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG references = --references_;
        if (references == 0) {
            delete this;
        }
        return references;
    }

    HRESULT STDMETHODCALLTYPE Read(void* destination, ULONG bytesToRead,
        ULONG* bytesRead) override
    {
        if (bytesRead != nullptr) {
            *bytesRead = 0;
        }
        if (destination == nullptr && bytesToRead != 0) {
            return STG_E_INVALIDPOINTER;
        }
        std::lock_guard lock(mutex_);
        const std::size_t remaining = data_->size() - static_cast<std::size_t>(position_);
        const auto count = static_cast<ULONG>(std::min<std::size_t>(bytesToRead, remaining));
        if (count != 0) {
            std::memcpy(destination, data_->data() + position_, count);
            position_ += count;
        }
        if (bytesRead != nullptr) {
            *bytesRead = count;
        }
        return count == bytesToRead ? S_OK : S_FALSE;
    }

    HRESULT STDMETHODCALLTYPE Write(const void*, ULONG, ULONG* bytesWritten) override
    {
        if (bytesWritten != nullptr) {
            *bytesWritten = 0;
        }
        return STG_E_ACCESSDENIED;
    }

    HRESULT STDMETHODCALLTYPE Seek(LARGE_INTEGER move, DWORD origin,
        ULARGE_INTEGER* newPosition) override
    {
        std::lock_guard lock(mutex_);
        std::uint64_t base = 0;
        if (origin == STREAM_SEEK_CUR) {
            base = position_;
        } else if (origin == STREAM_SEEK_END) {
            base = data_->size();
        } else if (origin != STREAM_SEEK_SET) {
            return STG_E_INVALIDFUNCTION;
        }
        std::uint64_t target = base;
        if (move.QuadPart < 0) {
            const auto distance = static_cast<std::uint64_t>(-(move.QuadPart + 1)) + 1;
            if (distance > base) {
                return STG_E_INVALIDFUNCTION;
            }
            target -= distance;
        } else {
            const auto distance = static_cast<std::uint64_t>(move.QuadPart);
            if (distance > data_->size() - base) {
                return STG_E_INVALIDFUNCTION;
            }
            target += distance;
        }
        position_ = target;
        if (newPosition != nullptr) {
            newPosition->QuadPart = position_;
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE SetSize(ULARGE_INTEGER) override { return STG_E_ACCESSDENIED; }

    HRESULT STDMETHODCALLTYPE CopyTo(IStream*, ULARGE_INTEGER,
        ULARGE_INTEGER* bytesRead, ULARGE_INTEGER* bytesWritten) override
    {
        if (bytesRead != nullptr) {
            bytesRead->QuadPart = 0;
        }
        if (bytesWritten != nullptr) {
            bytesWritten->QuadPart = 0;
        }
        return E_NOTIMPL;
    }

    HRESULT STDMETHODCALLTYPE Commit(DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE Revert() override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE LockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override
    {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE UnlockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override
    {
        return E_NOTIMPL;
    }

    HRESULT STDMETHODCALLTYPE Stat(STATSTG* status, DWORD) override
    {
        if (status == nullptr) {
            return STG_E_INVALIDPOINTER;
        }
        std::lock_guard lock(mutex_);
        std::memset(status, 0, sizeof(*status));
        status->type = STGTY_STREAM;
        status->cbSize.QuadPart = data_->size();
        status->grfMode = STGM_READ;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE Clone(IStream** clone) override
    {
        if (clone == nullptr) {
            return E_POINTER;
        }
        *clone = nullptr;
        auto* copy = new (std::nothrow) WMemoryStream(data_);
        if (copy == nullptr) {
            return E_OUTOFMEMORY;
        }
        {
            std::lock_guard lock(mutex_);
            copy->position_ = position_;
        }
        *clone = copy;
        return S_OK;
    }

private:
    ~WMemoryStream() = default;

    std::atomic<ULONG> references_{1};
    std::shared_ptr<const std::vector<std::byte>> data_;
    std::uint64_t position_ = 0;
    std::mutex mutex_;
};

}

HRESULT CreateWMemoryStream(std::shared_ptr<const std::vector<std::byte>> data,
    IMFByteStream** destination)
{
    if (destination == nullptr) {
        return E_POINTER;
    }
    *destination = nullptr;
    if (data == nullptr || data->empty()) {
        return E_INVALIDARG;
    }
    IStream* stream = new (std::nothrow) WMemoryStream(std::move(data));
    if (stream == nullptr) {
        return E_OUTOFMEMORY;
    }
    const HRESULT result = MFCreateMFByteStreamOnStream(stream, destination);
    stream->Release();
    return result;
}

}

#endif