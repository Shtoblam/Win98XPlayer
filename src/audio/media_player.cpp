#include "audio/media_player.hpp"

#include <mfapi.h>
#include <mferror.h>
#include <oleauto.h>
#include <shlwapi.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <new>
#include <utility>

namespace xpplayer {
using Microsoft::WRL::ComPtr;

class MediaPlayer::Notifications {
public:
    void attach(HWND window) {
        std::lock_guard lock(mutex_);
        window_ = window;
        if (!window) events_.clear();
    }

    HRESULT post(MediaEvent event) {
        std::lock_guard lock(mutex_);
        if (!window_) return S_OK;
        const bool first = events_.empty();
        events_.push_back(event);
        if (first && !PostMessageW(window_, kMediaEventMessage, 0, 0)) {
            OutputDebugStringW(L"XP Mini Player: PostMessage for audio failed; the UI timer will drain events.\n");
        }
        return S_OK;
    }

    std::vector<MediaEvent> take() {
        std::lock_guard lock(mutex_);
        return std::exchange(events_, {});
    }

private:
    std::mutex mutex_;
    HWND window_ = nullptr;
    std::vector<MediaEvent> events_;
};

class MediaPlayer::Notify final : public IMFMediaEngineNotify {
public:
    Notify(std::shared_ptr<Notifications> target, std::uint64_t source)
        : target_(std::move(target)), source_(source) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** object) override {
        if (!object) return E_POINTER;
        *object = nullptr;
        if (id != IID_IUnknown && id != __uuidof(IMFMediaEngineNotify)) return E_NOINTERFACE;
        *object = static_cast<IMFMediaEngineNotify*>(this);
        AddRef();
        return S_OK;
    }

    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG count = --refs_;
        if (count == 0) delete this;
        return count;
    }

    HRESULT STDMETHODCALLTYPE EventNotify(DWORD type, DWORD_PTR detail, DWORD error) override {
        switch (type) {
            case MF_MEDIA_ENGINE_EVENT_ERROR:
            case MF_MEDIA_ENGINE_EVENT_ENDED:
            case MF_MEDIA_ENGINE_EVENT_LOADSTART:
            case MF_MEDIA_ENGINE_EVENT_LOADEDMETADATA:
            case MF_MEDIA_ENGINE_EVENT_CANPLAY:
            case MF_MEDIA_ENGINE_EVENT_CANPLAYTHROUGH:
            case MF_MEDIA_ENGINE_EVENT_PLAY:
            case MF_MEDIA_ENGINE_EVENT_PLAYING:
            case MF_MEDIA_ENGINE_EVENT_PAUSE:
            case MF_MEDIA_ENGINE_EVENT_WAITING:
            case MF_MEDIA_ENGINE_EVENT_STALLED:
            case MF_MEDIA_ENGINE_EVENT_STREAMRENDERINGERROR:
            case MF_MEDIA_ENGINE_EVENT_RESOURCELOST:
                try {
                    return target_->post({source_, type, detail, error});
                } catch (const std::bad_alloc&) {
                    OutputDebugStringW(L"XP Mini Player: out of memory while queueing an audio event.\n");
                    return E_OUTOFMEMORY;
                }
            default:
                return S_OK;
        }
    }

private:
    std::atomic<ULONG> refs_{1};
    const std::shared_ptr<Notifications> target_;
    const std::uint64_t source_;
};

MediaPlayer::MediaPlayer(const Diagnostics& log)
    : log_(log), notifications_(std::make_shared<Notifications>()) {}

MediaPlayer::~MediaPlayer() { shutdown(); }

HRESULT MediaPlayer::initialize(HWND window) {
    notifications_->attach(window);
    return CoCreateInstance(CLSID_MFMediaEngineClassFactory, nullptr, CLSCTX_INPROC_SERVER,
                            IID_PPV_ARGS(factory_.ReleaseAndGetAddressOf()));
}

HRESULT MediaPlayer::open(const std::wstring& path, bool autoplay, double initialPosition,
                          int volume, bool muted) {
    clear();
    if (!factory_) return fail(MF_E_NOT_INITIALIZED);

    std::vector<wchar_t> url(32768);
    DWORD length = static_cast<DWORD>(url.size());
    HRESULT hr = UrlCreateFromPathW(path.c_str(), url.data(), &length, 0);
    if (FAILED(hr)) return fail(hr);
    const std::unique_ptr<OLECHAR, decltype(&SysFreeString)> sourceUrl(SysAllocString(url.data()), SysFreeString);
    if (!sourceUrl) return fail(E_OUTOFMEMORY);

    ComPtr<IMFAttributes> attributes;
    hr = MFCreateAttributes(attributes.GetAddressOf(), 1);
    if (FAILED(hr)) return fail(hr);
    // Each engine has a separate source ID so a delayed error or Ended cannot act on a newer track.
    ComPtr<IMFMediaEngineNotify> notify;
    notify.Attach(new (std::nothrow) Notify(notifications_, source_));
    if (!notify) return fail(E_OUTOFMEMORY);
    hr = attributes->SetUnknown(MF_MEDIA_ENGINE_CALLBACK, notify.Get());
    if (FAILED(hr)) return fail(hr);
    hr = factory_->CreateInstance(MF_MEDIA_ENGINE_AUDIOONLY, attributes.Get(), engine_.GetAddressOf());
    if (FAILED(hr)) return fail(hr);
    hr = setVolume(volume);
    if (SUCCEEDED(hr)) hr = setMuted(muted);
    if (SUCCEEDED(hr)) hr = engine_->SetSource(sourceUrl.get());
    if (SUCCEEDED(hr)) hr = engine_->Load();
    if (FAILED(hr)) return fail(hr);

    state_.load(autoplay);
    if (std::isfinite(initialPosition) && initialPosition > 0) initialPosition_ = initialPosition;
    return S_OK;
}

HRESULT MediaPlayer::start() {
    const auto hr = engine_->Play();
    if (FAILED(hr)) return fail(hr);
    state_.starting();
    return S_OK;
}

HRESULT MediaPlayer::play() {
    if (!engine_) return MF_E_INVALIDREQUEST;
    if (state_.phase() == PlaybackPhase::Loading) {
        state_.requestDuringLoad(true);
        return S_FALSE;
    }
    if (!state_.canStart()) return S_FALSE;
    if (state_.phase() == PlaybackPhase::Ended) {
        const auto hr = seek(0);
        if (FAILED(hr)) return fail(hr);
    }
    return start();
}

HRESULT MediaPlayer::pause() {
    if (!engine_) return MF_E_INVALIDREQUEST;
    if (state_.phase() == PlaybackPhase::Loading) {
        state_.requestDuringLoad(false);
        return S_OK;
    }
    const auto hr = engine_->Pause();
    if (SUCCEEDED(hr)) state_.paused();
    return hr;
}

HRESULT MediaPlayer::stop() {
    const auto hr = pause();
    if (FAILED(hr)) return hr;
    if (state_.phase() == PlaybackPhase::Loading) {
        initialPosition_.reset();
        return S_OK;
    }
    state_.stopped();
    return seek(0);
}

HRESULT MediaPlayer::seek(double seconds) {
    if (!engine_) return MF_E_INVALIDREQUEST;
    if (!std::isfinite(seconds) || seconds < 0) seconds = 0;
    if (state_.phase() == PlaybackPhase::Loading) {
        initialPosition_ = seconds;
        return S_FALSE;
    }
    const auto total = duration();
    if (total > 0) seconds = std::min(seconds, total);
    return engine_->SetCurrentTime(seconds);
}

HRESULT MediaPlayer::setVolume(int volume) {
    return engine_ ? engine_->SetVolume(static_cast<double>(std::clamp(volume, 0, 100)) / 100) : S_OK;
}

HRESULT MediaPlayer::setMuted(bool muted) {
    return engine_ ? engine_->SetMuted(muted ? TRUE : FALSE) : S_OK;
}

double MediaPlayer::position() const {
    if (initialPosition_) return *initialPosition_;
    if (!engine_) return 0;
    const auto value = engine_->GetCurrentTime();
    return std::isfinite(value) && value >= 0 ? value : 0;
}

double MediaPlayer::duration() const {
    if (!engine_) return 0;
    const auto value = engine_->GetDuration();
    return std::isfinite(value) && value > 0 ? value : 0;
}

std::vector<MediaEvent> MediaPlayer::takeEvents() { return notifications_->take(); }

MediaResult MediaPlayer::handle(const MediaEvent& event) {
    if (!engine_ || event.source != source_) return {};
    switch (event.type) {
        case MF_MEDIA_ENGINE_EVENT_LOADSTART:
            log_.write(L"Media Foundation load started (source " + std::to_wstring(event.source) + L")");
            return {};
        case MF_MEDIA_ENGINE_EVENT_ERROR: {
            const auto code = static_cast<HRESULT>(event.error);
            return {MediaUpdate::Failed, fail(FAILED(code) ? code : E_FAIL)};
        }
        case MF_MEDIA_ENGINE_EVENT_CANPLAY:
        case MF_MEDIA_ENGINE_EVENT_CANPLAYTHROUGH: {
            if (state_.phase() != PlaybackPhase::Loading) return {};
            const bool autoplay = state_.ready();
            if (const auto initial = std::exchange(initialPosition_, std::nullopt)) {
                const auto hr = seek(*initial);
                if (FAILED(hr)) log_.code(L"Restore audio position", static_cast<unsigned long>(hr));
            }
            if (autoplay) {
                const auto hr = start();
                if (FAILED(hr)) return {MediaUpdate::Failed, hr};
            }
            log_.write(L"Media Foundation source ready (source " + std::to_wstring(event.source) + L")");
            return {MediaUpdate::Ready, S_OK};
        }
        case MF_MEDIA_ENGINE_EVENT_PLAYING:
            if (!state_.playing()) return {};
            log_.write(L"Media Foundation playing (source " + std::to_wstring(event.source) + L")");
            return {MediaUpdate::Playing, S_OK};
        case MF_MEDIA_ENGINE_EVENT_ENDED:
            if (!state_.ended()) return {};
            log_.write(L"Media Foundation playback ended (source " + std::to_wstring(event.source) + L")");
            return {MediaUpdate::Ended, S_OK};
        default: return {};
    }
}

HRESULT MediaPlayer::fail(HRESULT error) noexcept {
    clear();
    state_.failed();
    return error;
}

void MediaPlayer::clear() noexcept {
    ++source_;
    state_.clear();
    initialPosition_.reset();
    if (engine_) {
        const auto hr = engine_->Shutdown();
        if (FAILED(hr)) log_.code(L"Media Engine shutdown", static_cast<unsigned long>(hr));
        engine_.Reset();
    }
}

void MediaPlayer::shutdown() noexcept {
    notifications_->attach(nullptr);
    clear();
    factory_.Reset();
}

} // namespace xpplayer
