#pragma once

#include "platform/diagnostics.hpp"

#include <windows.h>
#include <array>
#include <atomic>
#include <thread>

namespace xpplayer {

class AudioVisualizer {
public:
    static constexpr std::size_t bandCount = 16;

    explicit AudioVisualizer(const Diagnostics& log);
    ~AudioVisualizer();

    AudioVisualizer(const AudioVisualizer&) = delete;
    AudioVisualizer& operator=(const AudioVisualizer&) = delete;

    void setActive(bool active) noexcept;
    [[nodiscard]] std::array<float, bandCount> levels() const noexcept;

private:
    void run(std::stop_token stop);
    void clearLevels() noexcept;

    const Diagnostics& log_;
    HANDLE wakeEvent_ = nullptr;
    std::atomic<bool> active_{false};
    std::array<std::atomic<float>, bandCount> levels_{};
    std::jthread worker_;
};

} // namespace xpplayer
