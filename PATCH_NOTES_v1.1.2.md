# XP Mini Player v1.1.2 — MSVC compile fixes

This update addresses the diagnostics reported by MSVC 14.52 in Visual Studio 2026:

- **C2110 at the Artwork details row:** begin the concatenation with `std::wstring`, so the operation is `std::wstring + const wchar_t*` rather than pointer arithmetic between two string literals.
- **C2672 / C2737 at menu popup positions:** convert `RECT::left` (`LONG`) to `int` before calling `std::clamp`. The calculation now lives in `menuPopupX()` and is shared by drawing and mouse hit-testing.
- **C4310 in the stepped gradient:** convert each calculated color channel explicitly to `BYTE` before passing it to the Win32 `RGB` macro.

The previous `clientHeight` LONG/int issue remains fixed as well.

## Build

Open this folder in Visual Studio using **File → Open → Folder**, allow CMake configure to finish, then choose **Build → Build All**. The batch build script is not required.

The portable core tests pass under both GCC and Clang in the development environment. The Win32 GUI target still needs to be compiled and run on Windows; that part cannot be verified in the Linux environment used to prepare this archive.
