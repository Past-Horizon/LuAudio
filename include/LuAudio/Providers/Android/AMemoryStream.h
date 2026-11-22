#pragma once

#include <media/NdkMediaExtractor.h>

#include <cstddef>
#include <memory>
#include <vector>

namespace LuAudio::Providers::Android {

class AMemoryStream final {
public:
    explicit AMemoryStream(std::shared_ptr<const std::vector<std::byte>> data);
    ~AMemoryStream();

    AMemoryStream(const AMemoryStream&) = delete;
    AMemoryStream& operator=(const AMemoryStream&) = delete;

    media_status_t Attach(AMediaExtractor* extractor);

private:
    class Implementation;
    std::unique_ptr<Implementation> implementation_;
};

}