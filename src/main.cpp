#include "app/application.hpp"
#include "ui/player_window.hpp"

#include <mfapi.h>
#include <objbase.h>

namespace {

struct ComRuntime {
    HRESULT status = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ~ComRuntime() { if (SUCCEEDED(status)) CoUninitialize(); }
};

struct MediaRuntime {
    HRESULT status = MFStartup(MF_VERSION, MFSTARTUP_FULL);
    ~MediaRuntime() {
        if (SUCCEEDED(status) && FAILED(MFShutdown()))
            OutputDebugStringW(L"XP Mini Player: MFShutdown failed.\n");
    }
};

struct GraphicsRuntime {
    ULONG_PTR token = 0;
    Gdiplus::Status status;
    GraphicsRuntime() {
        const Gdiplus::GdiplusStartupInput input;
        status = Gdiplus::GdiplusStartup(&token, &input, nullptr);
    }
    ~GraphicsRuntime() { if (status == Gdiplus::Ok) Gdiplus::GdiplusShutdown(token); }
};

int startupError(const wchar_t* message) {
    MessageBoxW(nullptr, message, L"XP Mini Player", MB_OK | MB_ICONERROR);
    return 1;
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand) {
    const ComRuntime com;
    if (FAILED(com.status)) return startupError(L"Could not initialize COM.");
    const MediaRuntime media;
    if (FAILED(media.status)) return startupError(L"Could not initialize Windows Media Foundation.");
    const GraphicsRuntime graphics;
    if (graphics.status != Gdiplus::Ok) return startupError(L"Could not initialize GDI+.");
    try {
        xpplayer::Application app;
        xpplayer::ui::PlayerWindow window(app);
        return window.run(instance, showCommand);
    } catch (const std::exception& error) {
        OutputDebugStringA(error.what());
        return startupError(L"An unexpected error stopped XP Mini Player.");
    }
}
