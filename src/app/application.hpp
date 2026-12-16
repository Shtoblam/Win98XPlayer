#pragma once

#include "audio/media_player.hpp"
#include "audio/audio_visualizer.hpp"
#include "library/artwork.hpp"
#include "library/library_import.hpp"

#include <unordered_set>

namespace xpplayer {

class Application {
public:
    Application();
    ~Application();

    void start(HWND window);
    void shutdown();
    void tick();
    void processMediaEvents();

    void import(ImportRequest request);
    void cancelImport();
    void exportPlaylist(const std::filesystem::path& path);
    void changeArtwork(std::wstring path);

    void select(std::size_t index);
    void play();
    void pause();
    void togglePlayPause();
    void stop();
    void seek(double seconds);
    void next();
    void previous();
    void removeCurrent();
    void clear();
    void moveCurrent(int step);

    void setVolume(int volume);
    void toggleMute();
    void toggleRepeat(RepeatMode mode);
    void toggleShuffle();
    void setAlwaysOnTop(bool enabled);
    void toggleStatusBar();
    void setStatus(std::wstring text);
    void report(std::wstring text, unsigned long error);
    void trace(std::wstring_view text) const noexcept { log_.write(text); }

    [[nodiscard]] const Playlist& playlist() const noexcept { return playlist_; }
    [[nodiscard]] const Preferences& preferences() const noexcept { return preferences_; }
    [[nodiscard]] const std::wstring& status() const noexcept { return status_; }
    [[nodiscard]] Gdiplus::Bitmap* cover() const noexcept { return cover_.get(); }
    [[nodiscard]] double position() const { return media_.position(); }
    [[nodiscard]] double duration() const;
    [[nodiscard]] bool playbackActive() const noexcept { return media_.wantsPlayback(); }
    [[nodiscard]] bool playbackPaused() const noexcept { return media_.phase() == PlaybackPhase::Paused; }
    [[nodiscard]] std::array<float, AudioVisualizer::bandCount> visualizerLevels() const noexcept {
        return visualizer_.levels();
    }
    [[nodiscard]] std::optional<ImportProgress> importProgress() const;
    [[nodiscard]] std::size_t revision() const noexcept { return revision_; }

private:
    void completeImport(ImportResult result);
    void showArtwork();
    bool openCurrent(bool autoplay, bool selectionChanged, double position = 0);
    void advanceAutomatically();
    void audioFailure(std::wstring_view operation, HRESULT error);
    void saveSession(double position);
    void resetRecovery();
    void changed() noexcept { ++revision_; }

    const std::filesystem::path directory_;
    const std::filesystem::path sessionFile_;
    Diagnostics log_;
    MediaPlayer media_;
    AudioVisualizer visualizer_;
    LibraryImport library_;
    ArtworkLoader artwork_;
    Playlist playlist_;
    Preferences preferences_;
    std::wstring status_ = L"READY";
    std::unique_ptr<Gdiplus::Bitmap> cover_;
    std::unordered_set<std::size_t> attempted_;
    std::size_t revision_ = 0;
    bool started_ = false;
    bool sessionOwned_ = false;
    bool autoAdvance_ = false;
};

} // namespace xpplayer
