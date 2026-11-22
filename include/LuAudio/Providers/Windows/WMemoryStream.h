#pragma once

#include <mfobjects.h>

#include <cstddef>
#include <memory>
#include <vector>

namespace LuAudio::Providers::Windows {

HRESULT CreateWMemoryStream(
    std::shared_ptr<const std::vector<std::byte>> data,
    IMFByteStream** destination);

}