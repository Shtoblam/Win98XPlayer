#include "platform/diagnostics.hpp"
#include "storage/player_storage.hpp"

#include <windows.h>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace xpplayer {

Diagnostics::Diagnostics(std::filesystem::path path) : path_(std::move(path)) {}

void Diagnostics::write(std::wstring_view message) const noexcept {
    try {
        SYSTEMTIME now{};
        GetLocalTime(&now);
        std::wostringstream line;
        line << std::setfill(L'0') << now.wYear << L'-' << std::setw(2) << now.wMonth << L'-'
             << std::setw(2) << now.wDay << L' ' << std::setw(2) << now.wHour << L':'
             << std::setw(2) << now.wMinute << L':' << std::setw(2) << now.wSecond
             << L"  " << message << L"\r\n";
        const auto text = line.str();
        OutputDebugStringW(text.c_str());
        if (path_.empty()) return;
        std::error_code error;
        const auto size = std::filesystem::file_size(path_, error);
        const auto mode = !error && size > 1024 * 1024 ? std::ios::trunc : std::ios::app;
        std::ofstream file(path_, std::ios::binary | mode);
        file << toUtf8(text);
        file.close();
        if (!file) OutputDebugStringW(L"XP Mini Player: could not write diagnostics.\n");
    } catch (...) {
        OutputDebugStringW(L"XP Mini Player: could not format diagnostics.\n");
    }
}

void Diagnostics::code(std::wstring_view operation, unsigned long value) const noexcept {
    try {
        std::wostringstream message;
        message << operation << L" (0x" << std::uppercase << std::hex << value << L')';
        write(message.str());
    } catch (...) {
        OutputDebugStringW(L"XP Mini Player: could not format diagnostic code.\n");
    }
}

} // namespace xpplayer
