#pragma once

namespace xpplayer {

enum class PlaybackPhase { Empty, Loading, Ready, Starting, Playing, Paused, Stopped, Ended, Failed };

class PlaybackState {
public:
    [[nodiscard]] PlaybackPhase phase() const noexcept { return phase_; }
    [[nodiscard]] bool wantsPlayback() const noexcept {
        return phase_ == PlaybackPhase::Starting || phase_ == PlaybackPhase::Playing ||
            (phase_ == PlaybackPhase::Loading && autoplay_);
    }
    [[nodiscard]] bool canStart() const noexcept {
        return phase_ == PlaybackPhase::Ready || phase_ == PlaybackPhase::Paused ||
            phase_ == PlaybackPhase::Stopped || phase_ == PlaybackPhase::Ended;
    }

    void load(bool autoplay) noexcept { phase_ = PlaybackPhase::Loading; autoplay_ = autoplay; }
    bool ready() noexcept {
        if (phase_ != PlaybackPhase::Loading) return false;
        phase_ = PlaybackPhase::Ready;
        return autoplay_;
    }
    void requestDuringLoad(bool play) noexcept { autoplay_ = play; }
    void starting() noexcept { phase_ = PlaybackPhase::Starting; }
    bool playing() noexcept {
        if (phase_ != PlaybackPhase::Starting) return false;
        phase_ = PlaybackPhase::Playing;
        return true;
    }
    void paused() noexcept { phase_ = PlaybackPhase::Paused; }
    void stopped() noexcept { phase_ = PlaybackPhase::Stopped; }
    bool ended() noexcept {
        if (phase_ != PlaybackPhase::Playing && phase_ != PlaybackPhase::Starting) return false;
        phase_ = PlaybackPhase::Ended;
        return true;
    }
    void failed() noexcept { phase_ = PlaybackPhase::Failed; }
    void clear() noexcept { phase_ = PlaybackPhase::Empty; }

private:
    PlaybackPhase phase_ = PlaybackPhase::Empty;
    bool autoplay_ = false;
};

} // namespace xpplayer
