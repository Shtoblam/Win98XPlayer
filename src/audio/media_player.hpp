#pragma once

#include "audio/playback_state.hpp"
#include "platform/diagnostics.hpp"

#include <windows.h>
#include <mfmediaengine.h>
#include <wrl/client.h>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace xpplayer {

constexpr UINT kMediaEventMessage = WM_APP + 31;

struct MediaEvent {
    std::uint64_t source;
    DWORD type;
    DWORD_PTR detail;
    DWORD error;
};

enum class MediaUpdate { Ignored, Ready, Playing, Ended, Failed };
struct MediaResult {
    MediaUpdate update = MediaUpdate::Ignored;
    HRESULT error = S_OK;
};

class MediaPlayer {
public:
    explicit MediaPlayer(const Diagnostics& log);
    ~MediaPlayer();

    HRESULT initialize(HWND window);
    HRESULT open(const std::wstring& path, bool autoplay, double initialPosition, int volume, bool muted);
    HRESULT play();
    HRESULT pause();
    HRESULT stop();
    HRESULT seek(double seconds);
    HRESULT setVolume(int volume);
    HRESULT setMuted(bool muted);
    void clear() noexcept;
    void shutdown() noexcept;

    [[nodiscard]] double position() const;
    [[nodiscard]] double duration() const;
    [[nodiscard]] PlaybackPhase phase() const noexcept { return state_.phase(); }
    [[nodiscard]] bool wantsPlayback() const noexcept { return state_.wantsPlayback(); }
    [[nodiscard]] bool available() const noexcept { return static_cast<bool>(factory_); }
    [[nodiscard]] std::vector<MediaEvent> takeEvents();
    MediaResult handle(const MediaEvent& event);

private:
    class Notifications;
    class Notify;
    HRESULT start();
    HRESULT fail(HRESULT error) noexcept;

    const Diagnostics& log_;
    std::shared_ptr<Notifications> notifications_;
    Microsoft::WRL::ComPtr<IMFMediaEngineClassFactory> factory_;
    Microsoft::WRL::ComPtr<IMFMediaEngine> engine_;
    PlaybackState state_;
    std::uint64_t source_ = 0;
    std::optional<double> initialPosition_;
};

} // namespace xpplayer
