#pragma once

#include <LuAudio/Common.h>

#include <cstddef>
#include <memory>

namespace LuAudio::Audio {

/**
 * @summary Identifies where encoded audio bytes are stored.
 */
enum class AudioSourceKind {
    File,
    Memory
};

/**
 * @summary Identifies a supported audio file format.
 */
enum class AudioFileType {
    /** @summary RIFF/WAVE audio file. */
    Wav,
    /** @summary MPEG Layer III audio file. */
    Mp3,
    /** @summary Ogg container with a currently supported audio codec. */
    Ogg
};

/**
 * @summary Describes an audio file supplied to a reader.
 */
class AudioFile {
public:
    /** @summary Creates an empty file description. */
    AudioFile() = default;
    /**
     * @summary Creates a file description.
     * @param path File path.
     * @param type File format.
     */
    AudioFile(std::string path, AudioFileType type);

    /**
     * @summary Creates a memory-backed audio description.
     * @param data Owned encoded audio bytes.
     * @param type File format.
     */
    static AudioFile FromMemory(std::shared_ptr<const std::vector<std::byte>> data,
        AudioFileType type);

    /**
     * @summary Gets the file path.
     * @returns The file path.
     */
    const std::string& Path() const noexcept;
    /**
     * @summary Gets the owned encoded bytes.
     * @returns The memory buffer, or null for a file-backed description.
     */
    std::shared_ptr<const std::vector<std::byte>> Data() const noexcept;
    /**
     * @summary Gets the source kind.
     * @returns Whether the source is file-backed or memory-backed.
     */
    AudioSourceKind Kind() const noexcept;
    /**
     * @summary Gets the file format.
     * @returns The file type.
     */
    AudioFileType Type() const noexcept;
    /**
     * @summary Checks whether a path was supplied.
     * @returns True when the description can be opened.
     */
    bool IsValid() const noexcept;

private:
    AudioSourceKind kind_ = AudioSourceKind::File;
    std::string path_;
    AudioFileType type_ = AudioFileType::Wav;
    std::shared_ptr<const std::vector<std::byte>> data_;
};

}
