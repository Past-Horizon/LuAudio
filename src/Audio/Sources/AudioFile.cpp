#include <LuAudio/Common.h>

#include <LuAudio/Audio/Sources/AudioFile.h>

namespace LuAudio::Audio {

AudioFile::AudioFile(std::string path, AudioFileType type)
    : path_(std::move(path)), type_(type)
{
}

AudioFile AudioFile::FromMemory(std::shared_ptr<const std::vector<std::byte>> data,
    AudioFileType type)
{
    AudioFile source;
    source.kind_ = AudioSourceKind::Memory;
    source.type_ = type;
    source.data_ = std::move(data);
    return source;
}

const std::string& AudioFile::Path() const noexcept
{
    return path_;
}

std::shared_ptr<const std::vector<std::byte>> AudioFile::Data() const noexcept
{
    return data_;
}

AudioSourceKind AudioFile::Kind() const noexcept
{
    return kind_;
}

AudioFileType AudioFile::Type() const noexcept
{
    return type_;
}

bool AudioFile::IsValid() const noexcept
{
    return kind_ == AudioSourceKind::File ? !path_.empty() :
        data_ != nullptr && !data_->empty();
}

}
