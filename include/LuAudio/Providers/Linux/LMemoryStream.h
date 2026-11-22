#pragma once

#include <memory>

namespace LuAudio::Audio {
class AudioFile;
}

typedef struct _GstElement GstElement;

namespace LuAudio::Providers::Linux {

class LMemoryStream final {
public:
    static GstElement* Create(const Audio::AudioFile& source);
};

}