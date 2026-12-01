#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include <LuAudio/Audio/Contracts/Keyframes.h>

namespace LuAudio::Keyframes {

class KeyframesSet final : public IKeyframesSet {
public:
    KeyframesSet() = default;
    ~KeyframesSet() = default;

    KeyframesSet(const KeyframesSet&) = delete;
    KeyframesSet& operator=(const KeyframesSet&) = delete;
    KeyframesSet(KeyframesSet&&) noexcept = default;
    KeyframesSet& operator=(KeyframesSet&&) noexcept = default;

    bool Set(TargetHandle target, std::shared_ptr<const IKeyframesTrack> track) override;
    bool Remove(TargetHandle target) noexcept override;
    void Clear() noexcept override;

    std::size_t Size() const noexcept override;
    std::size_t EvaluateBlock(
        std::uint64_t startFrame,
        std::uint32_t frameCount,
        ControlEvent* output,
        std::size_t capacity) const noexcept override;

private:
    struct Entry {
        TargetHandle target;
        std::shared_ptr<const IKeyframesTrack> track;
    };

    std::vector<Entry> entries_;
};

}