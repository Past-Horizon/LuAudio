#include <LuAudio/LuAudio.h>

#include <bit>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <system_error>
#include <vector>

#if defined(_WIN32)
#include <LuAudio/Providers/Windows/WAudioDecoder.h>
#elif defined(__ANDROID__)
#include <LuAudio/Providers/Android/AAudioDecoder.h>
#elif defined(__linux__)
#include <LuAudio/Providers/Linux/LAudioDecoder.h>
#else
#error "The golden decoder adapter requires a supported LuAudio platform provider."
#endif

namespace {

using LuAudio::Audio::AudioFileType;
using LuAudio::Audio::IAudioReader;

static_assert(sizeof(float) == sizeof(std::uint32_t));

bool DetermineFileType(const std::filesystem::path& path, AudioFileType& type)
{
    std::string extension = path.extension().string();
    for (char& character : extension) {
        character = static_cast<char>(
            std::tolower(static_cast<unsigned char>(character)));
    }

    if (extension == ".wav") {
        type = AudioFileType::Wav;
        return true;
    }
    if (extension == ".mp3") {
        type = AudioFileType::Mp3;
        return true;
    }
    if (extension == ".ogg") {
        type = AudioFileType::Ogg;
        return true;
    }
    return false;
}

std::unique_ptr<IAudioReader> OpenReader(
    const std::filesystem::path& path, AudioFileType type, std::string& error)
{
    using namespace LuAudio;
    const Audio::AudioFile file(path.string(), type);
    switch (type) {
    case AudioFileType::Wav: {
        auto reader = std::make_unique<Audio::WavFileReader>();
        const auto result = reader->Open(file);
        if (result.Succeeded()) return reader;
        error = result.Message();
        return nullptr;
    }
    case AudioFileType::Ogg: {
        auto reader = std::make_unique<Audio::OggFileReader>(nullptr);
        const auto result = reader->Open(file);
        if (result.Succeeded()) return reader;
        error = result.Message();
        return nullptr;
    }
    case AudioFileType::Mp3: {
#if defined(_WIN32)
        auto reader = std::make_unique<Audio::Mp3FileReader>(
            std::make_unique<Providers::Windows::WAudioDecoder>());
#elif defined(__ANDROID__)
        auto reader = std::make_unique<Audio::Mp3FileReader>(
            std::make_unique<Providers::Android::AAudioDecoder>());
#elif defined(__linux__)
        auto reader = std::make_unique<Audio::Mp3FileReader>(
            std::make_unique<Providers::Linux::LAudioDecoder>());
#endif
        const auto result = reader->Open(file);
        if (result.Succeeded()) return reader;
        error = result.Message();
        return nullptr;
    }
    }
    return nullptr;
}

int Fail(const std::string& message)
{
    std::cerr << message << '\n';
    return 1;
}

}

int main(int argc, char** argv)
{
    if (argc != 3) {
        std::cerr << "Usage: LuAudioGoldenDecoder <audio-file> <output.f32le>\n";
        return 2;
    }
    if (!std::numeric_limits<float>::is_iec559) {
        return Fail("The golden decoder adapter requires IEEE 754 float samples.");
    }

    const std::filesystem::path inputPath = argv[1];
    const std::filesystem::path outputPath = argv[2];
    AudioFileType type{};
    if (!DetermineFileType(inputPath, type)) {
        return Fail("Unsupported audio extension: " + inputPath.extension().string());
    }

    std::string openError;
    auto reader = OpenReader(inputPath, type, openError);
    if (reader == nullptr) {
        return Fail("LuAudio open failed: " + openError);
    }

    const auto& format = reader->Format();
    if (!format.IsValid() ||
        format.sampleType != LuAudio::Audio::SampleType::Float32 ||
        format.channelLayout != LuAudio::Audio::ChannelLayout::Interleaved) {
        return Fail("LuAudio reader returned an unsupported PCM format.");
    }

    std::error_code filesystemError;
    const bool outputExists = std::filesystem::exists(outputPath, filesystemError);
    if (filesystemError) {
        return Fail("Unable to inspect PCM output path: " + filesystemError.message());
    }
    const bool outputIsSymlink = std::filesystem::is_symlink(outputPath, filesystemError);
    if (filesystemError == std::errc::no_such_file_or_directory) {
        filesystemError.clear();
    }
    if (filesystemError) {
        return Fail("Unable to inspect PCM output path: " + filesystemError.message());
    }
    if (outputExists || outputIsSymlink) {
        return Fail("PCM output already exists: " + outputPath.string());
    }
    std::ofstream output(outputPath, std::ios::binary);
    if (!output) {
        return Fail("Unable to create PCM output: " + outputPath.string());
    }

    constexpr std::size_t chunkFrames = 8192;
    std::uint64_t decodedFrames = 0;
    while (!reader->EndOfFile()) {
        LuAudio::Audio::AudioBuffer buffer(format, chunkFrames);
        const LuAudio::Core::Result readResult = reader->ReadFully(buffer);
        if (!readResult.Succeeded()) {
            output.close();
            return Fail("LuAudio read failed: " + readResult.Message());
        }
        if (buffer.FrameCount() == 0) {
            if (!reader->EndOfFile()) {
                output.close();
                return Fail("LuAudio reader stopped before reaching end of file.");
            }
            break;
        }

        if (buffer.SampleCount() >
            std::numeric_limits<std::size_t>::max() / sizeof(float)) {
            output.close();
            return Fail("Decoded PCM block is too large to write.");
        }
        const std::size_t byteCount = buffer.SampleCount() * sizeof(float);
        if (byteCount >
            static_cast<std::size_t>(std::numeric_limits<std::streamsize>::max())) {
            output.close();
            return Fail("Decoded PCM block is too large to write.");
        }

        std::vector<unsigned char> littleEndianBytes(byteCount);
        for (std::size_t sampleIndex = 0;
             sampleIndex < buffer.SampleCount(); ++sampleIndex) {
            const std::uint32_t bits = std::bit_cast<std::uint32_t>(
                buffer.Data()[sampleIndex]);
            for (std::size_t byteIndex = 0; byteIndex < sizeof(float); ++byteIndex) {
                littleEndianBytes[sampleIndex * sizeof(float) + byteIndex] =
                    static_cast<unsigned char>(bits >> (byteIndex * 8));
            }
        }
        output.write(reinterpret_cast<const char*>(littleEndianBytes.data()),
            static_cast<std::streamsize>(byteCount));
        if (!output) {
            output.close();
            return Fail("Unable to write decoded PCM output.");
        }
        decodedFrames += buffer.FrameCount();
    }
    output.close();
    if (!output || decodedFrames == 0) {
        return Fail("LuAudio produced no complete PCM output.");
    }

    std::cout << "{\"sample_type\":\"float32le-interleaved\",\"sample_rate\":"
              << format.sampleRate << ",\"channels\":" << format.channelCount
              << ",\"frames\":" << decodedFrames << "}\n";
    return 0;
}
