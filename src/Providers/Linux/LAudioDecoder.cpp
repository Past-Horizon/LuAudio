#include <LuAudio/Common.h>

#if defined(__linux__)

#include <algorithm>
#include <array>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <string_view>
#include <vector>

#include <gst/app/gstappsink.h>
#include <gst/gst.h>
#include <gst/pbutils/gstdiscoverer.h>

#include <LuAudio/Audio/Sources/IByteStream.h>
#include <LuAudio/Providers/Linux/LAudioDecoder.h>
#include <LuAudio/Providers/Linux/LMemoryStream.h>

namespace LuAudio::Providers::Linux {

namespace {

Audio::Result Failure(Audio::ResultCode code, const char* message) { return Audio::Result::Failure(code, message); }

void LinkDecodedPad(GstElement*, GstPad* pad, gpointer userData)
{
    auto* convert = GST_ELEMENT(userData);
    GstPad* sink = gst_element_get_static_pad(convert, "sink");
    if (!gst_pad_is_linked(sink)) gst_pad_link(pad, sink);
    gst_object_unref(sink);
}

GstClockTime DiscoverDuration(const Audio::AudioFile& file)
{
    if (file.Kind() != Audio::AudioSourceKind::File) {
        return GST_CLOCK_TIME_NONE;
    }

    GError* error = nullptr;
    gchar* uri = g_filename_to_uri(file.Path().c_str(), nullptr, &error);
    if (uri == nullptr) {
        if (error != nullptr) {
            g_error_free(error);
        }
        return GST_CLOCK_TIME_NONE;
    }

    GstDiscoverer* discoverer = gst_discoverer_new(5 * GST_SECOND, &error);
    if (discoverer == nullptr) {
        g_free(uri);
        if (error != nullptr) {
            g_error_free(error);
        }
        return GST_CLOCK_TIME_NONE;
    }

    GstDiscovererInfo* info = gst_discoverer_discover_uri(discoverer, uri, &error);
    GstClockTime duration = GST_CLOCK_TIME_NONE;
    if (info != nullptr && gst_discoverer_info_get_result(info) == GST_DISCOVERER_OK) {
        duration = gst_discoverer_info_get_duration(info);
    }
    if (info != nullptr) {
        gst_discoverer_info_unref(info);
    }
    g_object_unref(discoverer);
    g_free(uri);
    if (error != nullptr) {
        g_error_free(error);
    }
    return duration;
}

struct Mp3GaplessInfo {
    std::uint32_t sampleRate;
    std::uint32_t encoderDelay;
    std::uint32_t encoderPadding;
};

std::uint32_t ReadBigEndian32(const std::uint8_t* bytes)
{
    return (static_cast<std::uint32_t>(bytes[0]) << 24) |
        (static_cast<std::uint32_t>(bytes[1]) << 16) |
        (static_cast<std::uint32_t>(bytes[2]) << 8) |
        static_cast<std::uint32_t>(bytes[3]);
}

bool ReadAt(Audio::IByteStream& stream, std::uint64_t offset, void* destination,
    std::size_t byteCount)
{
    if (!stream.Seek(offset)) {
        return false;
    }

    auto* bytes = static_cast<std::uint8_t*>(destination);
    std::size_t totalRead = 0;
    while (totalRead < byteCount) {
        const auto bytesRead = stream.Read(bytes + totalRead, byteCount - totalRead);
        if (bytesRead == 0) {
            return false;
        }
        totalRead += bytesRead;
    }
    return true;
}

std::optional<Mp3GaplessInfo> ReadMp3GaplessInfo(const Audio::AudioFile& file)
{
    auto stream = Audio::MakeByteStream(file);
    if (stream == nullptr || stream->Size() < 4) {
        return std::nullopt;
    }

    std::uint64_t audioOffset = 0;
    std::array<std::uint8_t, 10> id3Header{};
    if (stream->Size() >= id3Header.size() &&
        ReadAt(*stream, 0, id3Header.data(), id3Header.size()) &&
        id3Header[0] == 'I' && id3Header[1] == 'D' && id3Header[2] == '3') {
        for (std::size_t index = 6; index < 10; ++index) {
            if ((id3Header[index] & 0x80U) != 0) {
                return std::nullopt;
            }
        }
        const std::uint64_t tagSize =
            (static_cast<std::uint64_t>(id3Header[6]) << 21) |
            (static_cast<std::uint64_t>(id3Header[7]) << 14) |
            (static_cast<std::uint64_t>(id3Header[8]) << 7) |
            static_cast<std::uint64_t>(id3Header[9]);
        audioOffset = 10 + tagSize + ((id3Header[5] & 0x10U) != 0 ? 10 : 0);
    }
    if (audioOffset >= stream->Size()) {
        return std::nullopt;
    }

    constexpr std::size_t maxHeaderBytes = 8192;
    const auto availableBytes = stream->Size() - audioOffset;
    const auto headerSize = static_cast<std::size_t>(
        std::min<std::uint64_t>(availableBytes, maxHeaderBytes));
    if (headerSize < 4) {
        return std::nullopt;
    }
    std::vector<std::uint8_t> header(headerSize);
    if (!ReadAt(*stream, audioOffset, header.data(), header.size())) {
        return std::nullopt;
    }

    std::size_t frameOffset = 0;
    while (frameOffset + 4 <= header.size() &&
        (header[frameOffset] != 0xFF ||
            (header[frameOffset + 1] & 0xE0U) != 0xE0U)) {
        ++frameOffset;
    }
    if (frameOffset + 4 > header.size()) {
        return std::nullopt;
    }

    const auto version = (header[frameOffset + 1] >> 3) & 0x03U;
    const auto layer = (header[frameOffset + 1] >> 1) & 0x03U;
    const auto sampleRateIndex = (header[frameOffset + 2] >> 2) & 0x03U;
    if (version == 1 || layer != 1 || sampleRateIndex == 3) {
        return std::nullopt;
    }
    constexpr std::uint32_t sampleRates[3] = {44100, 48000, 32000};
    std::uint32_t sampleRate = sampleRates[sampleRateIndex];
    if (version == 2) {
        sampleRate /= 2;
    } else if (version == 0) {
        sampleRate /= 4;
    }

    const bool mono = (header[frameOffset + 3] >> 6) == 3;
    const std::size_t sideInfoBytes = version == 3
        ? (mono ? 17 : 32)
        : (mono ? 9 : 17);
    const std::size_t crcBytes = (header[frameOffset + 1] & 1U) == 0 ? 2 : 0;
    const std::size_t xingOffset = frameOffset + 4 + crcBytes + sideInfoBytes;
    if (xingOffset + 8 > header.size()) {
        return std::nullopt;
    }

    const std::string_view xing(
        reinterpret_cast<const char*>(header.data() + xingOffset), 4);
    if (xing != "Xing" && xing != "Info") {
        return std::nullopt;
    }
    const auto flags = ReadBigEndian32(header.data() + xingOffset + 4);
    std::size_t encoderOffset = xingOffset + 8;
    constexpr std::uint32_t frameCountFlag = 0x01;
    constexpr std::uint32_t byteCountFlag = 0x02;
    constexpr std::uint32_t tocFlag = 0x04;
    constexpr std::uint32_t qualityFlag = 0x08;
    if ((flags & frameCountFlag) != 0) encoderOffset += 4;
    if ((flags & byteCountFlag) != 0) encoderOffset += 4;
    if ((flags & tocFlag) != 0) encoderOffset += 100;
    if ((flags & qualityFlag) != 0) encoderOffset += 4;
    if (encoderOffset + 24 > header.size()) {
        return std::nullopt;
    }

    const std::string_view encoder(
        reinterpret_cast<const char*>(header.data() + encoderOffset), 4);
    if (encoder != "LAME" && encoder != "Lavc") {
        return std::nullopt;
    }
    const auto delayAndPadding = header.data() + encoderOffset + 21;
    const std::uint32_t encoderDelay =
        (static_cast<std::uint32_t>(delayAndPadding[0]) << 4) |
        (static_cast<std::uint32_t>(delayAndPadding[1]) >> 4);
    const std::uint32_t encoderPadding =
        ((static_cast<std::uint32_t>(delayAndPadding[1]) & 0x0FU) << 8) |
        static_cast<std::uint32_t>(delayAndPadding[2]);
    if (encoderDelay == 0 || encoderPadding == 0) {
        return std::nullopt;
    }

    return Mp3GaplessInfo{sampleRate, encoderDelay, encoderPadding};
}

}

class LAudioDecoder::Implementation {
public:
    Implementation()
    {
        static std::once_flag initialized;
        std::call_once(initialized, [] { gst_init(nullptr, nullptr); });
    }

    ~Implementation() { Close(); }

    Audio::Result Open(const Audio::AudioFile& file, Audio::DecoderInfo& destination)
    {
        destination = {};
        Close();
        if (!file.IsValid()) {
            return Failure(Audio::ResultCode::InvalidArgument, "Audio source is invalid");
        }
        auto* source = LMemoryStream::Create(file);
        if (source == nullptr) {
            return Failure(Audio::ResultCode::InvalidArgument, "Unable to open Linux audio source");
        }
        pipeline_ = gst_pipeline_new("luaudio-decoder");
        auto* decoder = gst_element_factory_make("decodebin", "decoder");
        auto* convert = gst_element_factory_make("audioconvert", "convert");
        auto* resample = gst_element_factory_make("audioresample", "resample");
        auto* sink = gst_element_factory_make("appsink", "sink");
        if (pipeline_ == nullptr || source == nullptr || decoder == nullptr || convert == nullptr ||
            resample == nullptr || sink == nullptr) {
            if (source != nullptr) gst_object_unref(source);
            if (decoder != nullptr) gst_object_unref(decoder);
            if (convert != nullptr) gst_object_unref(convert);
            if (resample != nullptr) gst_object_unref(resample);
            if (sink != nullptr) gst_object_unref(sink);
            Close();
            return Failure(Audio::ResultCode::BackendUnavailable, "Required GStreamer plugins are unavailable");
        }
        auto* caps = gst_caps_new_simple("audio/x-raw", "format", G_TYPE_STRING, "F32LE",
            "layout", G_TYPE_STRING, "interleaved", nullptr);
        g_object_set(sink, "caps", caps, "sync", FALSE, "max-buffers", 4, "drop", FALSE, nullptr);
        gst_caps_unref(caps);
        gst_bin_add_many(GST_BIN(pipeline_), source, decoder, convert, resample, sink, nullptr);
        sink_ = sink;
        if (!gst_element_link(source, decoder) ||
            !gst_element_link_many(convert, resample, sink_, nullptr)) {
            Close();
            return Failure(Audio::ResultCode::BackendUnavailable, "Unable to configure GStreamer audio conversion");
        }
        g_signal_connect(decoder, "pad-added", G_CALLBACK(LinkDecodedPad), convert);
        if (gst_element_set_state(pipeline_, GST_STATE_PAUSED) == GST_STATE_CHANGE_FAILURE ||
            gst_element_get_state(pipeline_, nullptr, nullptr, 5 * GST_SECOND) == GST_STATE_CHANGE_FAILURE ||
            !ReadCaps()) {
            Close();
            return Failure(Audio::ResultCode::ProcessingFailed, "Unable to open Linux audio stream");
        }
        if (gst_element_set_state(pipeline_, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
            Close();
            return Failure(Audio::ResultCode::BackendUnavailable, "Unable to start GStreamer decoder");
        }
        const GstClockTime discoveredDuration = DiscoverDuration(file);
        if (GST_CLOCK_TIME_IS_VALID(discoveredDuration)) {
            frameCount_ = gst_util_uint64_scale(discoveredDuration, sampleRate_, GST_SECOND);
        } else {
            gint64 duration = GST_CLOCK_TIME_NONE;
            if (gst_element_query_duration(pipeline_, GST_FORMAT_TIME, &duration) && duration >= 0) {
                frameCount_ = gst_util_uint64_scale(static_cast<guint64>(duration),
                    sampleRate_, GST_SECOND);
            }
        }
        if (file.Type() == Audio::AudioFileType::Mp3) {
            constexpr std::uint32_t mp3DecoderDelayFrames = 529;
            const auto gaplessInfo = ReadMp3GaplessInfo(file);
            if (gaplessInfo.has_value() && gaplessInfo->sampleRate == sampleRate_ &&
                gaplessInfo->encoderPadding >= mp3DecoderDelayFrames) {
                // LAME's padding includes the MPEG decoder delay; FFmpeg-style
                // gapless output shifts those 529 samples from the tail to the head.
                initialDelayFrames_ =
                    gaplessInfo->encoderDelay + mp3DecoderDelayFrames;
                initialDelayFramesRemaining_ = initialDelayFrames_;
                endPaddingFrames_ =
                    gaplessInfo->encoderPadding - mp3DecoderDelayFrames;
                const auto clippedFrames = initialDelayFrames_ + endPaddingFrames_;
                if (frameCount_ > clippedFrames) {
                    frameCount_ -= clippedFrames;
                } else {
                    frameCount_ = 0;
                }
            }
        }
        destination.format = {sampleRate_, channelCount_, Audio::SampleType::Float32,
            Audio::ChannelLayout::Interleaved};
        destination.frameCount = frameCount_;
        open_ = true;
        return Audio::Result::Success();
    }

    Audio::Result Read(std::vector<float>& destination, std::size_t maxFrames, std::size_t& framesRead)
    {
        destination.clear();
        framesRead = 0;
        if (!open_) {
            return Failure(Audio::ResultCode::InvalidState, "Linux audio decoder is not open");
        }
        destination.reserve(maxFrames * channelCount_);
        while (framesRead < maxFrames) {
            if (pendingOffset_ < pending_.size()) {
                const auto available = (pending_.size() - pendingOffset_) / channelCount_;
                const auto count = std::min(maxFrames - framesRead, available);
                destination.insert(destination.end(), pending_.begin() + pendingOffset_,
                    pending_.begin() + pendingOffset_ + count * channelCount_);
                pendingOffset_ += count * channelCount_;
                framesRead += count;
                position_ += count;
                continue;
            }
            pending_.clear();
            pendingOffset_ = 0;
            if (endOfFile_) {
                break;
            }

            GstSample* sample = gst_app_sink_pull_sample(GST_APP_SINK(sink_));
            if (sample == nullptr) {
                endOfFile_ = true;
                trailingSamples_.clear();
                break;
            }
            GstBuffer* buffer = gst_sample_get_buffer(sample);
            GstMapInfo map{};
            if (buffer == nullptr || !gst_buffer_map(buffer, &map, GST_MAP_READ)) {
                gst_sample_unref(sample);
                return Failure(Audio::ResultCode::ProcessingFailed, "Unable to read GStreamer audio buffer");
            }
            const auto frameBytes = channelCount_ * sizeof(float);
            if (map.size % frameBytes != 0) {
                gst_buffer_unmap(buffer, &map);
                gst_sample_unref(sample);
                return Failure(Audio::ResultCode::ProcessingFailed,
                    "GStreamer returned an incomplete interleaved audio frame");
            }
            const auto frameCount = map.size / frameBytes;
            const auto skippedFrames = std::min(
                initialDelayFramesRemaining_, static_cast<std::uint64_t>(frameCount));
            initialDelayFramesRemaining_ -= skippedFrames;
            const auto firstSample = skippedFrames * channelCount_;
            const auto sampleCount = frameCount * channelCount_;
            const auto* samples = reinterpret_cast<const float*>(map.data);
            pending_.clear();
            if (endPaddingFrames_ == 0) {
                pending_.assign(samples + firstSample, samples + sampleCount);
            } else {
                const auto trailingSampleLimit =
                    static_cast<std::size_t>(endPaddingFrames_) * channelCount_;
                for (std::size_t index = firstSample; index < sampleCount; ++index) {
                    trailingSamples_.push_back(samples[index]);
                    if (trailingSamples_.size() > trailingSampleLimit) {
                        pending_.push_back(trailingSamples_.front());
                        trailingSamples_.pop_front();
                    }
                }
            }
            gst_buffer_unmap(buffer, &map);
            gst_sample_unref(sample);
        }
        return Audio::Result::Success();
    }

    Audio::Result Seek(std::uint64_t frame)
    {
        if (!open_) {
            return Failure(Audio::ResultCode::InvalidState, "Linux audio decoder is not open");
        }
        const auto timestamp = gst_util_uint64_scale(frame, GST_SECOND, sampleRate_);
        if (!gst_element_seek_simple(pipeline_, GST_FORMAT_TIME,
            static_cast<GstSeekFlags>(GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_KEY_UNIT), timestamp)) {
            return Failure(Audio::ResultCode::InvalidArgument, "Linux audio seek failed");
        }
        pending_.clear();
        pendingOffset_ = 0;
        trailingSamples_.clear();
        initialDelayFramesRemaining_ = frame == 0 ? initialDelayFrames_ : 0;
        position_ = frame;
        endOfFile_ = false;
        return Audio::Result::Success();
    }

    bool EndOfFile() const noexcept
    {
        return endOfFile_ && pendingOffset_ >= pending_.size();
    }

private:
    void Close() noexcept
    {
        if (pipeline_ != nullptr) {
            gst_element_set_state(pipeline_, GST_STATE_NULL);
            gst_object_unref(pipeline_);
            pipeline_ = nullptr;
            sink_ = nullptr;
        }
        pending_.clear();
        pendingOffset_ = 0;
        trailingSamples_.clear();
        sampleRate_ = 0;
        channelCount_ = 0;
        frameCount_ = 0;
        position_ = 0;
        initialDelayFrames_ = 0;
        initialDelayFramesRemaining_ = 0;
        endPaddingFrames_ = 0;
        open_ = false;
        endOfFile_ = false;
    }

    bool ReadCaps()
    {
        GstPad* pad = gst_element_get_static_pad(sink_, "sink");
        GstCaps* caps = gst_pad_get_current_caps(pad);
        gst_object_unref(pad);
        if (caps == nullptr || gst_caps_is_empty(caps)) {
            if (caps != nullptr) gst_caps_unref(caps);
            return false;
        }
        const auto* structure = gst_caps_get_structure(caps, 0);
        gint rate = 0;
        gint channels = 0;
        const bool valid = gst_structure_get_int(structure, "rate", &rate) &&
            gst_structure_get_int(structure, "channels", &channels) && rate > 0 && channels > 0;
        if (valid) {
            sampleRate_ = static_cast<std::uint32_t>(rate);
            channelCount_ = static_cast<std::uint32_t>(channels);
        }
        gst_caps_unref(caps);
        return valid;
    }

    GstElement* pipeline_ = nullptr;
    GstElement* sink_ = nullptr;
    std::uint32_t sampleRate_ = 0;
    std::uint32_t channelCount_ = 0;
    std::uint64_t frameCount_ = 0;
    std::uint64_t position_ = 0;
    std::uint64_t initialDelayFrames_ = 0;
    std::uint64_t initialDelayFramesRemaining_ = 0;
    std::uint64_t endPaddingFrames_ = 0;
    std::vector<float> pending_;
    std::size_t pendingOffset_ = 0;
    std::deque<float> trailingSamples_;
    bool open_ = false;
    bool endOfFile_ = false;
};

LAudioDecoder::LAudioDecoder() : implementation_(std::make_unique<Implementation>()) {}
LAudioDecoder::~LAudioDecoder() = default;

Audio::Result LAudioDecoder::Open(const Audio::AudioFile& file, Audio::DecoderInfo& destination)
{
    return implementation_->Open(file, destination);
}
Audio::Result LAudioDecoder::Read(std::vector<float>& destination, std::size_t maxFrames, std::size_t& framesRead)
{
    return implementation_->Read(destination, maxFrames, framesRead);
}
Audio::Result LAudioDecoder::Seek(std::uint64_t frame) { return implementation_->Seek(frame); }
bool LAudioDecoder::EndOfFile() const noexcept { return implementation_->EndOfFile(); }

}

#endif
