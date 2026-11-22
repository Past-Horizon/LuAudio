#include <LuAudio/Common.h>

#if defined(__linux__)

#include <gst/base/gstbasesrc.h>
#include <gst/gst.h>

#include <algorithm>

#include <LuAudio/Audio/Sources/IByteStream.h>
#include <LuAudio/Providers/Linux/LMemoryStream.h>

namespace LuAudio::Providers::Linux {
namespace {

typedef struct _LMemoryStreamSource {
    GstBaseSrc parent;
    Audio::IByteStream* stream;
} LMemoryStreamSource;

typedef struct _LMemoryStreamSourceClass {
    GstBaseSrcClass parentClass;
} LMemoryStreamSourceClass;

G_DEFINE_TYPE(LMemoryStreamSource, l_memory_stream_source, GST_TYPE_BASE_SRC)

void FinalizeSource(GObject* object)
{
    auto* source = reinterpret_cast<LMemoryStreamSource*>(object);
    delete source->stream;
    source->stream = nullptr;
    G_OBJECT_CLASS(l_memory_stream_source_parent_class)->finalize(object);
}

gboolean GetSize(GstBaseSrc* base, guint64* size)
{
    auto* source = reinterpret_cast<LMemoryStreamSource*>(base);
    if (source->stream == nullptr || size == nullptr) {
        return FALSE;
    }
    *size = source->stream->Size();
    return TRUE;
}

gboolean IsSeekable(GstBaseSrc* base)
{
    auto* source = reinterpret_cast<LMemoryStreamSource*>(base);
    return source->stream != nullptr;
}

GstFlowReturn CreateBuffer(GstBaseSrc* base, guint64 offset, guint requested,
    GstBuffer** destination)
{
    auto* source = reinterpret_cast<LMemoryStreamSource*>(base);
    if (source->stream == nullptr || destination == nullptr) {
        return GST_FLOW_ERROR;
    }
    *destination = nullptr;
    const std::uint64_t size = source->stream->Size();
    if (offset >= size) {
        return GST_FLOW_EOS;
    }
    const auto count = static_cast<guint>(std::min<std::uint64_t>(requested, size - offset));
    if (count == 0 || !source->stream->Seek(offset)) {
        return count == 0 ? GST_FLOW_EOS : GST_FLOW_ERROR;
    }
    GstBuffer* buffer = gst_buffer_new_allocate(nullptr, count, nullptr);
    if (buffer == nullptr) {
        return GST_FLOW_ERROR;
    }
    GstMapInfo map{};
    if (!gst_buffer_map(buffer, &map, GST_MAP_WRITE)) {
        gst_buffer_unref(buffer);
        return GST_FLOW_ERROR;
    }
    const std::size_t bytesRead = source->stream->Read(map.data, count);
    gst_buffer_unmap(buffer, &map);
    if (bytesRead == 0) {
        gst_buffer_unref(buffer);
        return GST_FLOW_EOS;
    }
    gst_buffer_resize(buffer, 0, static_cast<gssize>(bytesRead));
    GST_BUFFER_OFFSET(buffer) = offset;
    GST_BUFFER_OFFSET_END(buffer) = offset + bytesRead;
    *destination = buffer;
    return GST_FLOW_OK;
}

void l_memory_stream_source_class_init(LMemoryStreamSourceClass* sourceClass)
{
    auto* objectClass = G_OBJECT_CLASS(sourceClass);
    objectClass->finalize = &FinalizeSource;

    auto* elementClass = GST_ELEMENT_CLASS(sourceClass);
    auto* srcTemplate = gst_pad_template_new("src", GST_PAD_SRC, GST_PAD_ALWAYS,
        gst_caps_new_any());
    gst_element_class_add_pad_template(elementClass, srcTemplate);
    gst_element_class_set_static_metadata(elementClass,
        "LuAudio memory stream source",
        "Source/Audio",
        "In-memory byte stream source for decoder",
        "LuAudio");

    auto* baseClass = GST_BASE_SRC_CLASS(sourceClass);
    baseClass->get_size = &GetSize;
    baseClass->is_seekable = &IsSeekable;
    baseClass->create = &CreateBuffer;
}

void l_memory_stream_source_init(LMemoryStreamSource* source)
{
    source->stream = nullptr;
    gst_base_src_set_format(GST_BASE_SRC(source), GST_FORMAT_BYTES);
}

}

GstElement* LMemoryStream::Create(const Audio::AudioFile& audioFile)
{
    auto stream = Audio::MakeByteStream(audioFile);
    if (stream == nullptr) {
        return nullptr;
    }
    auto* source = reinterpret_cast<LMemoryStreamSource*>(g_object_new(
        l_memory_stream_source_get_type(), nullptr));
    if (source == nullptr) {
        return nullptr;
    }
    source->stream = stream.release();
    return GST_ELEMENT(source);
}

}

#endif