#include <gtest/gtest.h>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <memory>
#include <vector>

#include <LuAudio/Audio/Sources/AudioFile.h>
#include <LuAudio/Audio/Sources/IByteStream.h>

namespace {

using namespace LuAudio::Audio;

std::shared_ptr<const std::vector<std::byte>> TestData()
{
    auto data = std::make_shared<std::vector<std::byte>>();
    for (std::size_t index = 0; index < 16; ++index) {
        data->push_back(static_cast<std::byte>(index));
    }
    return data;
}

std::vector<std::byte> ReadBytes(IByteStream& stream, std::size_t count)
{
    std::vector<std::byte> bytes(count);
    bytes.resize(stream.Read(bytes.data(), bytes.size()));
    return bytes;
}

class TemporaryFile final {
public:
    TemporaryFile()
        : path_(std::filesystem::temp_directory_path() / "luaudio-byte-stream-tests.bin")
    {
        std::ofstream output(path_, std::ios::binary | std::ios::trunc);
        const auto data = TestData();
        output.write(reinterpret_cast<const char*>(data->data()),
            static_cast<std::streamsize>(data->size()));
    }

    explicit TemporaryFile(const std::vector<std::byte>& data)
        : path_(std::filesystem::temp_directory_path() / "luaudio-byte-stream-malformed.bin")
    {
        std::ofstream output(path_, std::ios::binary | std::ios::trunc);
        output.write(reinterpret_cast<const char*>(data.data()),
            static_cast<std::streamsize>(data.size()));
    }

    ~TemporaryFile() { std::filesystem::remove(path_); }

    const std::filesystem::path& Path() const noexcept { return path_; }

private:
    std::filesystem::path path_;
};

}

TEST(ByteStreamTests, ReadsAndSeeksMemorySource)
{
    auto stream = MakeByteStream(AudioFile::FromMemory(TestData(), AudioFileType::Wav));

    ASSERT_NE(stream, nullptr);
    EXPECT_EQ(stream->Size(), 16U);
    EXPECT_EQ(stream->Tell(), 0U);
    EXPECT_EQ(ReadBytes(*stream, 3),
        (std::vector<std::byte>{std::byte{0}, std::byte{1}, std::byte{2}}));
    EXPECT_EQ(stream->Tell(), 3U);

    ASSERT_TRUE(stream->Seek(8));
    EXPECT_EQ(ReadBytes(*stream, 32),
        (std::vector<std::byte>{std::byte{8}, std::byte{9}, std::byte{10}, std::byte{11},
            std::byte{12}, std::byte{13}, std::byte{14}, std::byte{15}}));
    EXPECT_EQ(stream->Tell(), stream->Size());
    EXPECT_TRUE(stream->Seek(stream->Size()));
    EXPECT_TRUE(ReadBytes(*stream, 1).empty());
    EXPECT_FALSE(stream->Seek(stream->Size() + 1));
}

TEST(ByteStreamTests, HandlesZeroLengthAndNullDestinationReads)
{
    auto stream = MakeByteStream(AudioFile::FromMemory(TestData(), AudioFileType::Wav));
    std::byte destination{};

    ASSERT_NE(stream, nullptr);
    EXPECT_EQ(stream->Read(&destination, 0), 0U);
    EXPECT_EQ(stream->Tell(), 0U);
    EXPECT_EQ(stream->Read(nullptr, 1), 0U);
    EXPECT_EQ(stream->Tell(), 0U);
    EXPECT_EQ(stream->Read(&destination, 1), 1U);
    EXPECT_EQ(destination, std::byte{0});
    EXPECT_EQ(stream->Tell(), 1U);
}

TEST(ByteStreamTests, FailedSeekDoesNotChangePosition)
{
    auto stream = MakeByteStream(AudioFile::FromMemory(TestData(), AudioFileType::Ogg));

    ASSERT_NE(stream, nullptr);
    ASSERT_EQ(ReadBytes(*stream, 2),
        (std::vector<std::byte>{std::byte{0}, std::byte{1}}));
    EXPECT_FALSE(stream->Seek(stream->Size() + 1));
    EXPECT_EQ(stream->Tell(), 2U);
    EXPECT_EQ(ReadBytes(*stream, 1), (std::vector<std::byte>{std::byte{2}}));
}

TEST(ByteStreamTests, ReadsAndSeeksFileSource)
{
    const TemporaryFile file;
    const AudioFile source(file.Path().string(), AudioFileType::Wav);
    auto stream = MakeByteStream(source);

    ASSERT_NE(stream, nullptr);
    EXPECT_EQ(stream->Size(), 16U);
    EXPECT_EQ(ReadBytes(*stream, 5),
        (std::vector<std::byte>{std::byte{0}, std::byte{1}, std::byte{2}, std::byte{3},
            std::byte{4}}));
    ASSERT_TRUE(stream->Seek(14));
    EXPECT_EQ(ReadBytes(*stream, 4),
        (std::vector<std::byte>{std::byte{14}, std::byte{15}}));
}

TEST(ByteStreamTests, ReadsMalformedBytesWithoutTreatingThemAsAudio)
{
    const std::vector<std::byte> malformed{
        std::byte{0x00}, std::byte{0xff}, std::byte{0x13}, std::byte{0x7e}, std::byte{0x01}};
    const TemporaryFile file(malformed);
    auto stream = MakeByteStream(AudioFile(file.Path().string(), AudioFileType::Wav));

    ASSERT_NE(stream, nullptr);
    EXPECT_EQ(stream->Size(), malformed.size());
    EXPECT_EQ(ReadBytes(*stream, malformed.size() + 32), malformed);
    EXPECT_EQ(stream->Tell(), malformed.size());
}

TEST(ByteStreamTests, HandlesTruncatedFileAtEndOfStream)
{
    const std::vector<std::byte> truncated{std::byte{0x52}, std::byte{0x49}, std::byte{0x46}};
    const TemporaryFile file(truncated);
    auto stream = MakeByteStream(AudioFile(file.Path().string(), AudioFileType::Wav));
    std::vector<std::byte> destination(32);

    ASSERT_NE(stream, nullptr);
    EXPECT_EQ(stream->Read(destination.data(), destination.size()), truncated.size());
    EXPECT_EQ(stream->Tell(), truncated.size());
    EXPECT_EQ(stream->Read(destination.data(), 1), 0U);
    EXPECT_EQ(stream->Tell(), truncated.size());
    ASSERT_TRUE(stream->Seek(1));
    EXPECT_EQ(stream->Read(destination.data(), 1), 1U);
    EXPECT_EQ(destination[0], std::byte{0x49});
}

TEST(ByteStreamTests, KeepsMemoryAliveThroughAudioFile)
{
    auto data = TestData();
    const AudioFile source = AudioFile::FromMemory(data, AudioFileType::Ogg);
    data.reset();
    auto stream = MakeByteStream(source);

    ASSERT_NE(stream, nullptr);
    EXPECT_EQ(ReadBytes(*stream, 2),
        (std::vector<std::byte>{std::byte{0}, std::byte{1}}));
}

TEST(ByteStreamTests, RejectsInvalidSources)
{
    EXPECT_EQ(MakeByteStream(AudioFile()), nullptr);
    EXPECT_EQ(MakeByteStream(AudioFile("missing-byte-stream-test.bin", AudioFileType::Wav)),
        nullptr);
    EXPECT_EQ(MakeByteStream(AudioFile::FromMemory(nullptr, AudioFileType::Mp3)), nullptr);
    EXPECT_EQ(MakeByteStream(AudioFile::FromMemory(
        std::make_shared<const std::vector<std::byte>>(), AudioFileType::Ogg)), nullptr);
}
