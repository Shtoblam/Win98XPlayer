#include "ui/file_dialogs.hpp"

#include <shobjidl.h>
#include <wrl/client.h>
#include <iterator>
#include <memory>

namespace xpplayer::ui {
using Microsoft::WRL::ComPtr;

namespace {

HRESULT filePath(IShellItem* item, std::wstring& path) {
    PWSTR pointer = nullptr;
    const auto hr = item->GetDisplayName(SIGDN_FILESYSPATH, &pointer);
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> value(pointer, CoTaskMemFree);
    if (SUCCEEDED(hr) && value) path = value.get();
    return hr;
}

HRESULT show(IFileDialog* dialog, HWND owner) {
    const auto hr = dialog->Show(owner);
    return hr == HRESULT_FROM_WIN32(ERROR_CANCELLED) ? S_FALSE : hr;
}

HRESULT resultPath(IFileDialog* dialog, std::wstring& path) {
    ComPtr<IShellItem> item;
    const auto hr = dialog->GetResult(item.GetAddressOf());
    return FAILED(hr) ? hr : filePath(item.Get(), path);
}

constexpr COMDLG_FILTERSPEC audioFilters[] = {
    {L"Supported audio", L"*.m4a;*.mp4;*.mp3;*.aac;*.wav;*.wma;*.flac;*.ogg;*.opus;*.aiff;*.aif"},
    {L"All files", L"*.*"}
};
constexpr COMDLG_FILTERSPEC playlistFilters[] = {
    {L"Playlist files", L"*.m3u;*.m3u8"}, {L"All files", L"*.*"}
};
constexpr COMDLG_FILTERSPEC imageFilters[] = {
    {L"Image files", L"*.jpg;*.jpeg;*.png;*.bmp;*.gif"}, {L"All files", L"*.*"}
};

} // namespace

HRESULT openPaths(HWND owner, OpenKind kind, std::vector<std::wstring>& paths) {
    ComPtr<IFileOpenDialog> dialog;
    auto hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                               IID_PPV_ARGS(dialog.GetAddressOf()));
    if (FAILED(hr)) return hr;

    FILEOPENDIALOGOPTIONS options{};
    hr = dialog->GetOptions(&options);
    if (FAILED(hr)) return hr;
    options |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR;
    const wchar_t* title = L"Open audio tracks";
    const COMDLG_FILTERSPEC* filters = nullptr;
    switch (kind) {
        case OpenKind::Audio:
            options |= FOS_FILEMUSTEXIST | FOS_ALLOWMULTISELECT;
            filters = audioFilters;
            break;
        case OpenKind::Folder:
            options |= FOS_PICKFOLDERS;
            title = L"Add audio from folder";
            break;
        case OpenKind::Playlist:
            options |= FOS_FILEMUSTEXIST;
            filters = playlistFilters;
            title = L"Open playlist";
            break;
        case OpenKind::Artwork:
            options |= FOS_FILEMUSTEXIST;
            filters = imageFilters;
            title = L"Choose album artwork";
            break;
    }
    hr = dialog->SetOptions(options);
    if (SUCCEEDED(hr) && filters) hr = dialog->SetFileTypes(2, filters);
    if (SUCCEEDED(hr)) hr = dialog->SetTitle(title);
    if (FAILED(hr)) return hr;
    hr = show(dialog.Get(), owner);
    if (hr != S_OK) return hr;

    if (kind != OpenKind::Audio) {
        std::wstring path;
        hr = resultPath(dialog.Get(), path);
        if (SUCCEEDED(hr) && !path.empty()) paths.push_back(std::move(path));
        return FAILED(hr) ? hr : (paths.empty() ? S_FALSE : S_OK);
    }

    ComPtr<IShellItemArray> results;
    hr = dialog->GetResults(results.GetAddressOf());
    if (FAILED(hr)) return hr;
    DWORD count = 0;
    hr = results->GetCount(&count);
    if (FAILED(hr)) return hr;
    for (DWORD i = 0; i < count; ++i) {
        ComPtr<IShellItem> item;
        hr = results->GetItemAt(i, item.GetAddressOf());
        if (FAILED(hr)) return hr;
        std::wstring path;
        hr = filePath(item.Get(), path);
        if (FAILED(hr)) return hr;
        if (!path.empty()) paths.push_back(std::move(path));
    }
    return paths.empty() ? S_FALSE : S_OK;
}

HRESULT savePlaylistPath(HWND owner, std::wstring& path) {
    ComPtr<IFileSaveDialog> dialog;
    auto hr = CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER,
                               IID_PPV_ARGS(dialog.GetAddressOf()));
    if (FAILED(hr)) return hr;
    FILEOPENDIALOGOPTIONS options{};
    hr = dialog->GetOptions(&options);
    if (SUCCEEDED(hr)) hr = dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR);
    constexpr COMDLG_FILTERSPEC filters[] = {{L"M3U8 playlist", L"*.m3u8"}, {L"M3U playlist", L"*.m3u"}};
    if (SUCCEEDED(hr)) hr = dialog->SetFileTypes(static_cast<UINT>(std::size(filters)), filters);
    if (SUCCEEDED(hr)) hr = dialog->SetDefaultExtension(L"m3u8");
    if (SUCCEEDED(hr)) hr = dialog->SetFileName(L"My playlist.m3u8");
    if (SUCCEEDED(hr)) hr = dialog->SetTitle(L"Save playlist");
    if (FAILED(hr)) return hr;
    hr = show(dialog.Get(), owner);
    if (hr != S_OK) return hr;
    hr = resultPath(dialog.Get(), path);
    return FAILED(hr) ? hr : (path.empty() ? S_FALSE : S_OK);
}

} // namespace xpplayer::ui
