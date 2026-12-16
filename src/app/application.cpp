#include "app/application.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace xpplayer {
namespace fs = std::filesystem;
namespace {

fs::path playerDirectory() {
    const auto needed = GetEnvironmentVariableW(L"APPDATA", nullptr, 0);
    if (needed > 0) {
        std::wstring value(needed, L'\0');
        const auto written = GetEnvironmentVariableW(L"APPDATA", value.data(), needed);
        if (written > 0 && written < needed) {
            value.resize(written);
            return fs::path(value) / L"XP Mini Player";
        }
    }

    std::wstring exe(32768, L'\0');
    const auto length = GetModuleFileNameW(nullptr, exe.data(), static_cast<DWORD>(exe.size()));
    if (length == 0 || length >= exe.size()) return fs::absolute(L"settings");
    exe.resize(length);
    return fs::path(exe).parent_path() / L"settings";
}

} // namespace

Application::Application()
    : directory_(playerDirectory()), sessionFile_(directory_ / L"last-session.m3u8"),
      log_(directory_ / L"player.log"), media_(log_), library_(directory_ / L"Artwork") {
    std::error_code error;
    fs::create_directories(directory_, error);
    if (error) log_.code(L"Create application directory", static_cast<unsigned long>(error.value()));
    const auto settings = readSettings(directory_ / L"settings.ini", error);
    if (error) report(L"COULD NOT READ SETTINGS", static_cast<unsigned long>(error.value()));
    preferences_ = settings.preferences;
    playlist_.setShuffle(settings.shuffle);
}

Application::~Application() {
    if (!started_) return;
    try {
        shutdown();
    } catch (const std::exception&) {
        log_.write(L"Exception while shutting down the player.");
    }
}

void Application::start(HWND window) {
    started_ = true;
    const auto hr = media_.initialize(window);
    if (FAILED(hr)) report(L"MEDIA FOUNDATION INITIALIZATION FAILED", static_cast<unsigned long>(hr));
    std::error_code error;
    if (fs::exists(sessionFile_, error)) import({ImportMode::Restore, {}, sessionFile_});
    else if (error) report(L"COULD NOT READ LAST SESSION", static_cast<unsigned long>(error.value()));
}

void Application::shutdown() {
    if (!std::exchange(started_, false)) return;
    const auto lastPosition = position();
    visualizer_.setActive(false);
    media_.shutdown();
    library_.stop();
    artwork_.stop();
    if (sessionOwned_) saveSession(lastPosition);
    const auto error = writeSettings(directory_ / L"settings.ini", {preferences_, playlist_.shuffled()});
    if (error) log_.code(L"Save settings", static_cast<unsigned long>(error.value()));
}

void Application::setStatus(std::wstring text) {
    if (status_ == text) return;
    status_ = std::move(text);
    changed();
}

void Application::report(std::wstring text, unsigned long error) {
    log_.code(text, error);
    setStatus(std::move(text));
}

void Application::import(ImportRequest request) {
    if (library_.active()) {
        setStatus(L"AN IMPORT IS ALREADY RUNNING");
        return;
    }
    try {
        library_.start(std::move(request));
        changed();
    } catch (const std::system_error& error) {
        report(L"COULD NOT START IMPORT", static_cast<unsigned long>(error.code().value()));
    }
}

void Application::cancelImport() {
    if (library_.active()) library_.cancel();
}

std::optional<ImportProgress> Application::importProgress() const {
    if (!library_.active()) return std::nullopt;
    return library_.progress();
}

double Application::duration() const {
    const auto total = media_.duration();
    const auto* track = playlist_.currentTrack();
    return total > 0 ? total : (track ? track->durationSeconds : 0);
}

void Application::tick() {
    processMediaEvents();
    if (auto result = library_.take()) completeImport(std::move(*result));
    if (auto artwork = artwork_.take()) {
        if (artwork->status != Gdiplus::Ok) {
            log_.code(L"Decode artwork " + artwork->path, static_cast<unsigned long>(artwork->status));
            if (artwork->manual) setStatus(L"COULD NOT OPEN ARTWORK");
        } else if (artwork->bitmap) {
            cover_ = std::move(artwork->bitmap);
            if (artwork->manual) {
                if (auto* track = playlist_.currentTrack()) track->artworkPath = std::move(artwork->path);
                setStatus(L"ARTWORK CHANGED");
            }
            changed();
        }
    }
}

void Application::completeImport(ImportResult result) {
    changed();
    if (result.cancelled) {
        setStatus(L"IMPORT CANCELLED");
        return;
    }
    if (result.error) {
        report(result.mode == ImportMode::Restore ? L"COULD NOT RESTORE LAST SESSION" : L"COULD NOT IMPORT PLAYLIST",
               static_cast<unsigned long>(result.error.value()));
        return;
    }
    if (result.skipped || result.unreadableTags || result.cacheErrors) {
        log_.write(L"Import: skipped " + std::to_wstring(result.skipped) +
                   L", metadata unavailable " + std::to_wstring(result.unreadableTags) +
                   L", artwork cache failures " + std::to_wstring(result.cacheErrors));
    }
    if (result.tracks.empty()) {
        if (result.mode != ImportMode::Restore) setStatus(L"NO SUPPORTED AUDIO FILES FOUND");
        else if (result.skipped) setStatus(L"LAST SESSION HAS NO AVAILABLE AUDIO");
        return;
    }

    const bool replacing = result.mode != ImportMode::Append;
    const bool selectNew = replacing || playlist_.empty();
    if (selectNew) resetRecovery();
    const bool restoring = result.mode == ImportMode::Restore;
    const auto count = result.tracks.size();
    if (replacing) playlist_.replace(std::move(result.tracks), result.position.selected);
    else playlist_.add(std::move(result.tracks));
    sessionOwned_ = true;

    if (selectNew && !restoring && media_.available()) {
        autoAdvance_ = true;
        attempted_.insert(*playlist_.current());
    }
    const bool opened = !selectNew || openCurrent(!restoring, true, result.position.seconds);
    if (!opened && autoAdvance_) advanceAutomatically();
    if (opened) {
        auto status = restoring ? std::wstring(L"RESTORED LAST PLAYLIST") : std::to_wstring(count) + L" TRACK(S) ADDED";
        if (result.skipped) status += L" (" + std::to_wstring(result.skipped) + L" SKIPPED)";
        setStatus(std::move(status));
    }
    if (!restoring) saveSession(position());
}

void Application::showArtwork() {
    cover_.reset();
    const auto* track = playlist_.currentTrack();
    if (track) artwork_.request(track->artworkPath, track->path);
    else artwork_.request({});
    changed();
}

void Application::changeArtwork(std::wstring path) {
    artwork_.request(std::move(path), {}, true);
}

bool Application::openCurrent(bool autoplay, bool selectionChanged, double position) {
    const auto* track = playlist_.currentTrack();
    if (!track) return false;
    if (selectionChanged) showArtwork();
    const auto hr = media_.open(track->path, autoplay, position, preferences_.volume, preferences_.muted);
    if (FAILED(hr)) {
        visualizer_.setActive(false);
        audioFailure(L"Open audio", hr);
        return false;
    }
    visualizer_.setActive(autoplay);
    setStatus(L"LOADED: " + track->title);
    return true;
}

void Application::audioFailure(std::wstring_view operation, HRESULT error) {
    visualizer_.setActive(false);
    const auto* track = playlist_.currentTrack();
    log_.code(std::wstring(operation) + (track ? L": " + track->path : L""), static_cast<unsigned long>(error));
    setStatus(track ? L"AUDIO ERROR: " + track->title : L"AUDIO PLAYBACK ERROR");
}

void Application::processMediaEvents() {
    for (const auto& event : media_.takeEvents()) {
        const auto result = media_.handle(event);
        if (event.type == MF_MEDIA_ENGINE_EVENT_ERROR || event.type == MF_MEDIA_ENGINE_EVENT_STREAMRENDERINGERROR ||
            event.type == MF_MEDIA_ENGINE_EVENT_RESOURCELOST) {
            log_.code(L"Media event " + std::to_wstring(event.type) + L" (source " +
                      std::to_wstring(event.source) + L", detail " + std::to_wstring(event.detail) + L")",
                      event.error);
        }
        switch (result.update) {
            case MediaUpdate::Ready:
                changed();
                break;
            case MediaUpdate::Playing:
                visualizer_.setActive(true);
                resetRecovery();
                setStatus(L"PLAYING");
                break;
            case MediaUpdate::Failed:
                audioFailure(L"Media Foundation playback", result.error);
                if (autoAdvance_) advanceAutomatically();
                break;
            case MediaUpdate::Ended:
                visualizer_.setActive(false);
                resetRecovery();
                if (preferences_.repeat == RepeatMode::Track) openCurrent(true, false);
                else {
                    autoAdvance_ = true;
                    advanceAutomatically();
                }
                break;
            default: break;
        }
    }
}

void Application::advanceAutomatically() {
    const auto size = playlist_.size();
    for (std::size_t step = 0; step < size * 2; ++step) {
        const auto old = playlist_.current();
        const auto mode = preferences_.repeat == RepeatMode::Track ? RepeatMode::Off : preferences_.repeat;
        const auto target = playlist_.afterEnd(mode);
        if (!target) {
            if (attempted_.empty()) {
                const auto hr = media_.stop();
                if (FAILED(hr)) audioFailure(L"Rewind at end of playlist", hr);
                else setStatus(L"END OF PLAYLIST");
            }
            resetRecovery();
            return;
        }
        if (attempted_.insert(*target).second && openCurrent(true, target != old)) return;
        if (attempted_.size() == size) break;
    }
    resetRecovery();
    setStatus(L"NO PLAYABLE TRACK FOUND");
}

void Application::resetRecovery() {
    autoAdvance_ = false;
    attempted_.clear();
}

void Application::select(std::size_t index) {
    const auto old = playlist_.current();
    if (!playlist_.select(index)) return;
    resetRecovery();
    openCurrent(true, old != index);
}

void Application::play() {
    if (playlist_.empty()) return;
    if (!media_.available()) {
        setStatus(L"AUDIO ENGINE UNAVAILABLE");
        return;
    }
    resetRecovery();
    if (media_.phase() == PlaybackPhase::Failed || media_.phase() == PlaybackPhase::Empty) {
        openCurrent(true, false);
        return;
    }
    const auto hr = media_.play();
    if (FAILED(hr)) audioFailure(L"Play", hr);
    else {
        visualizer_.setActive(true);
        if (media_.phase() == PlaybackPhase::Loading) setStatus(L"LOADING AUDIO...");
    }
}

void Application::pause() {
    if (playlist_.empty()) {
        setStatus(L"NO TRACK LOADED");
        return;
    }
    resetRecovery();
    const auto hr = media_.pause();
    if (FAILED(hr)) audioFailure(L"Pause", hr);
    else {
        visualizer_.setActive(false);
        setStatus(L"PAUSED");
    }
}

void Application::togglePlayPause() {
    if (media_.wantsPlayback()) pause();
    else play();
}

void Application::stop() {
    resetRecovery();
    if (playlist_.empty()) {
        setStatus(L"READY");
        return;
    }
    if (media_.phase() == PlaybackPhase::Failed) {
        media_.clear();
        visualizer_.setActive(false);
        setStatus(L"STOPPED");
        return;
    }
    const auto hr = media_.stop();
    if (FAILED(hr)) audioFailure(L"Stop", hr);
    else {
        visualizer_.setActive(false);
        setStatus(L"STOPPED");
    }
}

void Application::seek(double seconds) {
    if (playlist_.empty() || duration() <= 0) return;
    const auto hr = media_.seek(std::clamp(seconds, 0.0, duration()));
    if (FAILED(hr)) audioFailure(L"Seek", hr);
}

void Application::next() {
    if (playlist_.empty()) return;
    resetRecovery();
    const auto old = playlist_.current();
    const auto target = playlist_.next(preferences_.repeat == RepeatMode::Playlist);
    if (target) openCurrent(true, target != old);
    else {
        const auto hr = media_.stop();
        if (FAILED(hr) && media_.phase() != PlaybackPhase::Failed) audioFailure(L"Stop at end of playlist", hr);
        else {
            visualizer_.setActive(false);
            setStatus(L"END OF PLAYLIST");
        }
    }
}

void Application::previous() {
    const auto old = playlist_.current();
    const auto target = playlist_.previous(position(), 3, preferences_.repeat == RepeatMode::Playlist);
    if (target) {
        resetRecovery();
        openCurrent(true, target != old);
    }
}

void Application::removeCurrent() {
    const auto current = playlist_.current();
    if (!current) return;
    resetRecovery();
    playlist_.remove(*current);
    if (playlist_.empty()) clear();
    else {
        openCurrent(false, true);
        saveSession(0);
    }
}

void Application::clear() {
    cancelImport();
    resetRecovery();
    media_.clear();
    visualizer_.setActive(false);
    playlist_.clear();
    sessionOwned_ = true;
    showArtwork();
    setStatus(L"PLAYLIST CLEARED");
    saveSession(0);
}

void Application::moveCurrent(int step) {
    const auto index = playlist_.current();
    if (!index || (step < 0 && *index == 0) || (step > 0 && *index + 1 == playlist_.size())) return;
    const auto target = step < 0 ? *index - 1 : *index + 1;
    const auto moved = playlist_.move(*index, target);
    if (!moved) return;
    resetRecovery();
    changed();
    setStatus(step < 0 ? L"TRACK MOVED UP" : L"TRACK MOVED DOWN");
    saveSession(position());
}

void Application::saveSession(double position) {
    const auto error = writePlaylist(sessionFile_, playlist_.tracks(),
        SessionPosition{playlist_.current().value_or(0), position});
    if (!error) return;
    if (started_) report(L"COULD NOT SAVE LAST SESSION", static_cast<unsigned long>(error.value()));
    else log_.code(L"Save last session", static_cast<unsigned long>(error.value()));
}

void Application::exportPlaylist(const fs::path& path) {
    if (playlist_.empty()) {
        setStatus(L"PLAYLIST IS EMPTY");
        return;
    }
    const auto error = writePlaylist(path, playlist_.tracks());
    if (error) report(L"COULD NOT SAVE PLAYLIST", static_cast<unsigned long>(error.value()));
    else setStatus(L"PLAYLIST SAVED");
}

void Application::setVolume(int volume) {
    const int value = std::clamp(volume, 0, 100);
    if (value == preferences_.volume && !preferences_.muted) return;
    const auto hr = media_.setVolume(value);
    if (FAILED(hr)) {
        audioFailure(L"Set volume", hr);
        return;
    }
    preferences_.volume = value;
    changed();
    if (preferences_.muted) toggleMute();
}

void Application::toggleMute() {
    const auto hr = media_.setMuted(!preferences_.muted);
    if (FAILED(hr)) {
        audioFailure(L"Set mute", hr);
        return;
    }
    preferences_.muted = !preferences_.muted;
    changed();
    setStatus(preferences_.muted ? L"MUTED" : L"SOUND ON");
}

void Application::toggleRepeat(RepeatMode mode) {
    resetRecovery();
    preferences_.repeat = preferences_.repeat == mode ? RepeatMode::Off : mode;
    const bool track = mode == RepeatMode::Track;
    setStatus(std::wstring(track ? L"REPEAT TRACK: " : L"REPEAT PLAYLIST: ") +
              (preferences_.repeat == RepeatMode::Off ? L"OFF" : L"ON"));
    changed();
}

void Application::toggleShuffle() {
    resetRecovery();
    playlist_.setShuffle(!playlist_.shuffled());
    setStatus(playlist_.shuffled() ? L"SHUFFLE: ON" : L"SHUFFLE: OFF");
    changed();
}

void Application::setAlwaysOnTop(bool enabled) {
    preferences_.alwaysOnTop = enabled;
    setStatus(enabled ? L"ALWAYS ON TOP: ON" : L"ALWAYS ON TOP: OFF");
    changed();
}

void Application::toggleStatusBar() {
    preferences_.showStatus = !preferences_.showStatus;
    setStatus(preferences_.showStatus ? L"STATUS BAR SHOWN" : L"STATUS BAR HIDDEN");
    changed();
}

} // namespace xpplayer
