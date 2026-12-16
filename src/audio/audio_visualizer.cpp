#include "audio/audio_visualizer.hpp"

#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <ksmedia.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <stop_token>
#include <system_error>
#include <utility>

namespace xpplayer {
namespace {

using Microsoft::WRL::ComPtr;
constexpr std::size_t kFftSize = 1024;
constexpr double kPi = 3.14159265358979323846;

class ActivationHandler final : public IActivateAudioInterfaceCompletionHandler {
public:
    explicit ActivationHandler(HANDLE completed) : completed_(completed) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** object) override {
        if (!object) return E_POINTER;
        *object = nullptr;
        if (iid != IID_IUnknown && iid != __uuidof(IActivateAudioInterfaceCompletionHandler))
            return E_NOINTERFACE;
        *object = static_cast<IActivateAudioInterfaceCompletionHandler*>(this);
        AddRef();
        return S_OK;
    }

    ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }

    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG remaining = --references_;
        if (remaining == 0) delete this;
        return remaining;
    }

    HRESULT STDMETHODCALLTYPE ActivateCompleted(IActivateAudioInterfaceAsyncOperation* operation) override {
        HRESULT activation = E_UNEXPECTED;
        ComPtr<IUnknown> unknown;
        HRESULT hr = operation
            ? operation->GetActivateResult(&activation, unknown.GetAddressOf())
            : E_POINTER;
        if (SUCCEEDED(hr)) hr = activation;
        if (SUCCEEDED(hr)) hr = unknown.As(&client_);
        result_.store(hr, std::memory_order_release);
        SetEvent(completed_);
        return S_OK;
    }

    [[nodiscard]] HRESULT result() const noexcept {
        return result_.load(std::memory_order_acquire);
    }

    [[nodiscard]] ComPtr<IAudioClient> client() const noexcept { return client_; }

private:
    std::atomic<ULONG> references_{1};
    HANDLE completed_ = nullptr;
    std::atomic<HRESULT> result_{E_PENDING};
    ComPtr<IAudioClient> client_;
};

struct CaptureSession {
    HANDLE sampleReady = nullptr;
    ComPtr<IAudioClient> client;
    ComPtr<IAudioCaptureClient> capture;
    UINT32 sampleRate = 0;
    UINT16 channels = 0;
    UINT16 bitsPerSample = 0;
    UINT16 blockAlign = 0;
    bool floatingPoint = false;

    ~CaptureSession() {
        if (client) client->Stop();
        if (sampleReady) CloseHandle(sampleReady);
    }

    HRESULT open() {
        HANDLE activationDone = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!activationDone) return HRESULT_FROM_WIN32(GetLastError());

        AUDIOCLIENT_ACTIVATION_PARAMS parameters{};
        parameters.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
        parameters.ProcessLoopbackParams.TargetProcessId = GetCurrentProcessId();
        parameters.ProcessLoopbackParams.ProcessLoopbackMode =
            PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE;

        PROPVARIANT activation{};
        activation.vt = VT_BLOB;
        activation.blob.cbSize = sizeof(parameters);
        activation.blob.pBlobData = reinterpret_cast<BYTE*>(&parameters);

        ComPtr<ActivationHandler> handler;
        handler.Attach(new (std::nothrow) ActivationHandler(activationDone));
        ComPtr<IActivateAudioInterfaceAsyncOperation> operation;
        HRESULT hr = handler
            ? ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK,
                __uuidof(IAudioClient), &activation, handler.Get(), operation.GetAddressOf())
            : E_OUTOFMEMORY;

        if (SUCCEEDED(hr)) {
            const DWORD wait = WaitForSingleObject(activationDone, INFINITE);
            hr = wait == WAIT_OBJECT_0 ? handler->result() : HRESULT_FROM_WIN32(GetLastError());
            if (SUCCEEDED(hr)) client = handler->client();
        }
        CloseHandle(activationDone);
        if (FAILED(hr) || !client) return FAILED(hr) ? hr : E_NOINTERFACE;

        WAVEFORMATEX* rawFormat = nullptr;
        hr = client->GetMixFormat(&rawFormat);
        if (FAILED(hr)) return hr;
        const std::unique_ptr<WAVEFORMATEX, decltype(&CoTaskMemFree)> format(rawFormat, CoTaskMemFree);
        if (!format) return E_POINTER;

        sampleRate = format->nSamplesPerSec;
        channels = format->nChannels;
        bitsPerSample = format->wBitsPerSample;
        blockAlign = format->nBlockAlign;

        if (format->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) {
            floatingPoint = true;
        } else if (format->wFormatTag == WAVE_FORMAT_PCM) {
            floatingPoint = false;
        } else if (format->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
                   format->cbSize >= sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX)) {
            const auto* extended = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(format.get());
            if (extended->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT)
                floatingPoint = true;
            else if (extended->SubFormat == KSDATAFORMAT_SUBTYPE_PCM)
                floatingPoint = false;
            else
                return AUDCLNT_E_UNSUPPORTED_FORMAT;
        } else {
            return AUDCLNT_E_UNSUPPORTED_FORMAT;
        }

        if (sampleRate == 0 || channels == 0 || blockAlign == 0 ||
            bitsPerSample == 0 || (bitsPerSample % 8) != 0)
            return E_INVALIDARG;

        const UINT16 bytesPerSample = bitsPerSample / 8;
        if (blockAlign < channels * bytesPerSample) return E_INVALIDARG;

        if (floatingPoint) {
            if (bitsPerSample != 32 && bitsPerSample != 64) return AUDCLNT_E_UNSUPPORTED_FORMAT;
        } else if (bitsPerSample != 8 && bitsPerSample != 16 &&
                   bitsPerSample != 24 && bitsPerSample != 32) {
            return AUDCLNT_E_UNSUPPORTED_FORMAT;
        }

        sampleReady = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!sampleReady) return HRESULT_FROM_WIN32(GetLastError());

        const DWORD flags = AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
        hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 0, 0, format.get(), nullptr);
        if (SUCCEEDED(hr)) hr = client->SetEventHandle(sampleReady);
        if (SUCCEEDED(hr)) hr = client->GetService(IID_PPV_ARGS(capture.GetAddressOf()));
        if (SUCCEEDED(hr)) hr = client->Start();
        return hr;
    }

    [[nodiscard]] float decode(const BYTE* sample) const noexcept {
        if (floatingPoint) {
            if (bitsPerSample == 32) {
                float value = 0.0f;
                std::memcpy(&value, sample, sizeof(value));
                return std::isfinite(value) ? std::clamp(value, -1.0f, 1.0f) : 0.0f;
            }
            double value = 0.0;
            std::memcpy(&value, sample, sizeof(value));
            return std::isfinite(value)
                ? static_cast<float>(std::clamp(value, -1.0, 1.0)) : 0.0f;
        }

        switch (bitsPerSample) {
            case 8:
                return (static_cast<float>(*sample) - 128.0f) / 128.0f;
            case 16: {
                std::int16_t value = 0;
                std::memcpy(&value, sample, sizeof(value));
                return static_cast<float>(value) / 32768.0f;
            }
            case 24: {
                std::int32_t value = static_cast<std::int32_t>(sample[0]) |
                    (static_cast<std::int32_t>(sample[1]) << 8) |
                    (static_cast<std::int32_t>(sample[2]) << 16);
                if ((value & 0x00800000) != 0) value |= static_cast<std::int32_t>(0xFF000000);
                return static_cast<float>(value) / 8388608.0f;
            }
            case 32: {
                std::int32_t value = 0;
                std::memcpy(&value, sample, sizeof(value));
                return static_cast<float>(static_cast<double>(value) / 2147483648.0);
            }
            default:
                return 0.0f;
        }
    }
};

void publishSpectrum(const std::array<float, kFftSize>& input, double sampleRate,
                     std::array<float, AudioVisualizer::bandCount>& smoothed,
                     std::array<std::atomic<float>, AudioVisualizer::bandCount>& output) {
    std::array<double, kFftSize> real{};
    std::array<double, kFftSize> imag{};

    double windowSum = 0.0;
    for (std::size_t i = 0; i < kFftSize; ++i) {
        const double window = 0.5 - 0.5 * std::cos(2.0 * kPi * static_cast<double>(i) /
                                                   static_cast<double>(kFftSize - 1));
        real[i] = static_cast<double>(input[i]) * window;
        windowSum += window;
    }

    for (std::size_t i = 1, j = 0; i < kFftSize; ++i) {
        std::size_t bit = kFftSize >> 1;
        for (; (j & bit) != 0; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            std::swap(real[i], real[j]);
            std::swap(imag[i], imag[j]);
        }
    }

    for (std::size_t length = 2; length <= kFftSize; length <<= 1) {
        const double angle = -2.0 * kPi / static_cast<double>(length);
        const double stepReal = std::cos(angle);
        const double stepImag = std::sin(angle);
        for (std::size_t base = 0; base < kFftSize; base += length) {
            double twiddleReal = 1.0;
            double twiddleImag = 0.0;
            const std::size_t half = length >> 1;
            for (std::size_t j = 0; j < half; ++j) {
                const auto even = base + j;
                const auto odd = even + half;
                const double oddReal = real[odd] * twiddleReal - imag[odd] * twiddleImag;
                const double oddImag = real[odd] * twiddleImag + imag[odd] * twiddleReal;
                real[odd] = real[even] - oddReal;
                imag[odd] = imag[even] - oddImag;
                real[even] += oddReal;
                imag[even] += oddImag;

                const double nextReal = twiddleReal * stepReal - twiddleImag * stepImag;
                twiddleImag = twiddleReal * stepImag + twiddleImag * stepReal;
                twiddleReal = nextReal;
            }
        }
    }

    constexpr double minFrequency = 28.0;
    const double binWidth = sampleRate / static_cast<double>(kFftSize);
    const double maxFrequency = std::min(18000.0, sampleRate * 0.48);
    for (std::size_t band = 0; band < AudioVisualizer::bandCount; ++band) {
        const double low = minFrequency * std::pow(maxFrequency / minFrequency,
            static_cast<double>(band) / AudioVisualizer::bandCount);
        const double high = minFrequency * std::pow(maxFrequency / minFrequency,
            static_cast<double>(band + 1) / AudioVisualizer::bandCount);
        const auto first = std::max<std::size_t>(1,
            static_cast<std::size_t>(std::ceil(low / binWidth)));
        const auto last = std::min<std::size_t>(kFftSize / 2 - 1,
            static_cast<std::size_t>(std::floor(high / binWidth)));

        double peak = 0.0;
        if (first <= last) {
            for (std::size_t bin = first; bin <= last; ++bin) {
                const double magnitude = 2.0 * std::hypot(real[bin], imag[bin]) / windowSum;
                peak = std::max(peak, magnitude);
            }
        }

        const double decibels = 20.0 * std::log10(peak + 1.0e-6);
        const float target = static_cast<float>(std::clamp((decibels + 60.0) / 54.0, 0.0, 1.0));
        const float previous = smoothed[band];
        const float value = target > previous
            ? previous * 0.24f + target * 0.76f
            : previous * 0.82f + target * 0.18f;
        smoothed[band] = value;
        output[band].store(value, std::memory_order_relaxed);
    }
}

} // namespace

AudioVisualizer::AudioVisualizer(const Diagnostics& log) : log_(log) {
    wakeEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!wakeEvent_) {
        log_.code(L"Create visualizer wake event", GetLastError());
        return;
    }
    try {
        worker_ = std::jthread([this](std::stop_token stop) { run(stop); });
    } catch (const std::system_error& error) {
        log_.code(L"Start visualizer worker", static_cast<unsigned long>(error.code().value()));
    }
}

AudioVisualizer::~AudioVisualizer() {
    active_.store(false, std::memory_order_relaxed);
    if (worker_.joinable()) {
        worker_.request_stop();
        if (wakeEvent_) SetEvent(wakeEvent_);
        worker_.join();
    }
    if (wakeEvent_) CloseHandle(wakeEvent_);
}

void AudioVisualizer::setActive(bool active) noexcept {
    const bool previous = active_.exchange(active, std::memory_order_relaxed);
    if (previous != active && wakeEvent_) SetEvent(wakeEvent_);
    if (!active) clearLevels();
}

std::array<float, AudioVisualizer::bandCount> AudioVisualizer::levels() const noexcept {
    std::array<float, bandCount> result{};
    for (std::size_t i = 0; i < bandCount; ++i)
        result[i] = levels_[i].load(std::memory_order_relaxed);
    return result;
}

void AudioVisualizer::clearLevels() noexcept {
    for (auto& level : levels_) level.store(0.0f, std::memory_order_relaxed);
}

void AudioVisualizer::run(std::stop_token stop) {
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(com) && com != RPC_E_CHANGED_MODE) {
        log_.code(L"Initialize visualizer COM apartment", static_cast<unsigned long>(com));
        return;
    }
    const bool uninitializeCom = SUCCEEDED(com);
    log_.write(L"Visualizer worker ready.");

    std::array<float, kFftSize> samples{};
    std::array<float, bandCount> smoothed{};
    std::size_t filled = 0;
    HRESULT lastFailure = E_PENDING;
    bool loggedFirstPacket = false;

    while (!stop.stop_requested()) {
        if (!active_.load(std::memory_order_relaxed)) {
            clearLevels();
            ResetEvent(wakeEvent_);
            if (active_.load(std::memory_order_relaxed)) continue;
            WaitForSingleObject(wakeEvent_, INFINITE);
            continue;
        }

        ResetEvent(wakeEvent_);
        if (!active_.load(std::memory_order_relaxed)) continue;

        CaptureSession session;
        HRESULT hr = session.open();
        if (FAILED(hr)) {
            if (hr != lastFailure)
                log_.code(L"Open process-only audio capture", static_cast<unsigned long>(hr));
            lastFailure = hr;
            clearLevels();
            WaitForSingleObject(wakeEvent_, 750);
            continue;
        }

        if (lastFailure != S_OK) log_.write(L"Process-only audio capture is active.");
        lastFailure = S_OK;
        loggedFirstPacket = false;
        samples.fill(0.0f);
        smoothed.fill(0.0f);
        filled = 0;

        log_.write(L"Visualizer capture format: " + std::to_wstring(session.sampleRate) +
            L" Hz, " + std::to_wstring(session.channels) + L" channels, " +
            std::to_wstring(session.bitsPerSample) + (session.floatingPoint ? L"-bit float." : L"-bit PCM."));

        while (!stop.stop_requested() && active_.load(std::memory_order_relaxed)) {
            HANDLE events[] = {wakeEvent_, session.sampleReady};
            const DWORD wait = WaitForMultipleObjects(2, events, FALSE, 500);
            if (wait == WAIT_OBJECT_0) break;
            if (wait == WAIT_TIMEOUT) continue;
            if (wait != WAIT_OBJECT_0 + 1) {
                hr = wait == WAIT_FAILED ? HRESULT_FROM_WIN32(GetLastError()) : E_FAIL;
                break;
            }

            UINT32 packetFrames = 0;
            hr = session.capture->GetNextPacketSize(&packetFrames);
            while (SUCCEEDED(hr) && packetFrames > 0) {
                BYTE* data = nullptr;
                UINT32 frames = 0;
                DWORD flags = 0;
                hr = session.capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr);
                if (FAILED(hr)) break;

                if (!loggedFirstPacket) {
                    log_.write(L"Visualizer received its first WASAPI audio packet.");
                    loggedFirstPacket = true;
                }

                const bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0 || !data;
                const UINT16 bytesPerSample = session.bitsPerSample / 8;
                for (UINT32 frame = 0; frame < frames; ++frame) {
                    float mono = 0.0f;
                    if (!silent) {
                        const BYTE* frameData = data + static_cast<std::size_t>(frame) * session.blockAlign;
                        for (UINT16 channel = 0; channel < session.channels; ++channel) {
                            mono += session.decode(frameData + static_cast<std::size_t>(channel) * bytesPerSample);
                        }
                        mono /= static_cast<float>(session.channels);
                    }
                    samples[filled++] = mono;
                    if (filled == kFftSize) {
                        publishSpectrum(samples, static_cast<double>(session.sampleRate), smoothed, levels_);
                        filled = 0;
                    }
                }

                hr = session.capture->ReleaseBuffer(frames);
                if (FAILED(hr)) break;
                hr = session.capture->GetNextPacketSize(&packetFrames);
            }
            if (FAILED(hr)) break;
        }

        if (FAILED(hr) && active_.load(std::memory_order_relaxed)) {
            if (hr != lastFailure)
                log_.code(L"Read process-only audio packet", static_cast<unsigned long>(hr));
            lastFailure = hr;
        }
        clearLevels();
    }

    if (uninitializeCom) CoUninitialize();
    log_.write(L"Visualizer worker stopped.");
}

} // namespace xpplayer
