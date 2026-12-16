#include "audio/audio_visualizer.hpp"
#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <new>
#include <utility>
namespace xpplayer {
namespace {
using Microsoft::WRL::ComPtr;
constexpr std::size_t kFftSize = 1024;
constexpr double kSampleRate = 44100.0;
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
        result_ = operation ? operation->GetActivateResult(&activation, unknown.GetAddressOf()) : E_POINTER;
        if (SUCCEEDED(result_)) result_ = activation;
        if (SUCCEEDED(result_)) result_ = unknown.As(client_.GetAddressOf());
        SetEvent(completed_);
        return S_OK;
    }
    [[nodiscard]] HRESULT result() const noexcept { return result_; }
    [[nodiscard]] ComPtr<IAudioClient> client() const noexcept { return client_; }
private:
    std::atomic<ULONG> references_{1};
    HANDLE completed_ = nullptr;
    HRESULT result_ = E_PENDING;
    ComPtr<IAudioClient> client_;
};

struct CaptureSession {
    HANDLE sampleReady = nullptr;
    ComPtr<IAudioClient> client;
    ComPtr<IAudioCaptureClient> capture;
    ~CaptureSession() {
        if (client) client->Stop();
        if (sampleReady) CloseHandle(sampleReady);
    }
    bool open() {
        HANDLE activationDone = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!activationDone) return false;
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
            WaitForSingleObject(activationDone, INFINITE);
            hr = handler->result();
            if (SUCCEEDED(hr)) client = handler->client();
        }
        CloseHandle(activationDone);
        if (FAILED(hr) || !client) return false;

        WAVEFORMATEX format{};
        format.wFormatTag = WAVE_FORMAT_PCM;
        format.nChannels = 2;
        format.nSamplesPerSec = 44100;
        format.wBitsPerSample = 16;
        format.nBlockAlign = format.nChannels * format.wBitsPerSample / 8;
        format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;
        sampleReady = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!sampleReady) return false;
        const DWORD flags = AUDCLNT_STREAMFLAGS_LOOPBACK |
                            AUDCLNT_STREAMFLAGS_EVENTCALLBACK |
                            AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM;
        hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 0, 0, &format, nullptr);
        if (SUCCEEDED(hr)) hr = client->SetEventHandle(sampleReady);
        if (SUCCEEDED(hr)) hr = client->GetService(IID_PPV_ARGS(capture.GetAddressOf()));
        if (SUCCEEDED(hr)) hr = client->Start();
        return SUCCEEDED(hr);
    }
};

void publishSpectrum(const std::array<float, kFftSize>& input,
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
        const double stepReal = std::cos(angle), stepImag = std::sin(angle);
        for (std::size_t base = 0; base < kFftSize; base += length) {
            double twiddleReal = 1.0, twiddleImag = 0.0;
            const std::size_t half = length >> 1;
            for (std::size_t j = 0; j < half; ++j) {
                const auto even = base + j, odd = even + half;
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

    constexpr double minFrequency = 35.0, maxFrequency = 16000.0;
    const double binWidth = kSampleRate / static_cast<double>(kFftSize);
    for (std::size_t band = 0; band < AudioVisualizer::bandCount; ++band) {
        const double low = minFrequency * std::pow(maxFrequency / minFrequency,
            static_cast<double>(band) / AudioVisualizer::bandCount);
        const double high = minFrequency * std::pow(maxFrequency / minFrequency,
            static_cast<double>(band + 1) / AudioVisualizer::bandCount);
        const auto first = std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil(low / binWidth)));
        const auto last = std::min<std::size_t>(kFftSize / 2 - 1,
            static_cast<std::size_t>(std::floor(high / binWidth)));
        double peak = 0.0;
        for (std::size_t bin = first; bin <= std::max(first, last); ++bin) {
            const double magnitude = 2.0 * std::hypot(real[bin], imag[bin]) / windowSum;
            peak = std::max(peak, magnitude);
        }
        const double decibels = 20.0 * std::log10(peak + 1.0e-6);
        const float target = static_cast<float>(std::clamp((decibels + 54.0) / 48.0, 0.0, 1.0));
        const float previous = smoothed[band];
        const float value = target > previous
            ? previous * 0.28f + target * 0.72f
            : previous * 0.78f + target * 0.22f;
        smoothed[band] = value;
        output[band].store(value, std::memory_order_relaxed);
    }
}
} // namespace

AudioVisualizer::AudioVisualizer() {
    wakeEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (wakeEvent_) worker_ = std::jthread([this](std::stop_token stop) { run(stop); });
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
        OutputDebugStringW(L"XP Mini Player: process audio visualizer could not initialize COM.\n");
        return;
    }
    const bool uninitializeCom = SUCCEEDED(com);
    std::array<float, kFftSize> samples{};
    std::array<float, bandCount> smoothed{};
    std::size_t filled = 0;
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
        if (!session.open()) {
            clearLevels();
            WaitForSingleObject(wakeEvent_, 750);
            continue;
        }
        samples.fill(0.0f);
        smoothed.fill(0.0f);
        filled = 0;
        while (!stop.stop_requested() && active_.load(std::memory_order_relaxed)) {
            HANDLE events[] = {wakeEvent_, session.sampleReady};
            const DWORD wait = WaitForMultipleObjects(2, events, FALSE, 500);
            if (wait == WAIT_OBJECT_0) break;
            if (wait != WAIT_OBJECT_0 + 1) continue;
            UINT32 packetFrames = 0;
            HRESULT hr = session.capture->GetNextPacketSize(&packetFrames);
            while (SUCCEEDED(hr) && packetFrames > 0) {
                BYTE* data = nullptr;
                UINT32 frames = 0;
                DWORD flags = 0;
                hr = session.capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr);
                if (FAILED(hr)) break;
                if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0) {
                    for (UINT32 frame = 0; frame < frames; ++frame) {
                        samples[filled++] = 0.0f;
                        if (filled == kFftSize) {
                            publishSpectrum(samples, smoothed, levels_);
                            filled = 0;
                        }
                    }
                } else if (data) {
                    const auto* pcm = reinterpret_cast<const std::int16_t*>(data);
                    for (UINT32 frame = 0; frame < frames; ++frame) {
                        const float left = static_cast<float>(pcm[frame * 2]) / 32768.0f;
                        const float right = static_cast<float>(pcm[frame * 2 + 1]) / 32768.0f;
                        samples[filled++] = (left + right) * 0.5f;
                        if (filled == kFftSize) {
                            publishSpectrum(samples, smoothed, levels_);
                            filled = 0;
                        }
                    }
                }
                const HRESULT released = session.capture->ReleaseBuffer(frames);
                if (FAILED(released)) { hr = released; break; }
                hr = session.capture->GetNextPacketSize(&packetFrames);
            }
        }
        clearLevels();
    }
    if (uninitializeCom) CoUninitialize();
}
} // namespace xpplayer
