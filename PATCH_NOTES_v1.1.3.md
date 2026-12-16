# XP Mini Player v1.1.3 build fix

- Removed `mfmediaengine.lib` from CMake and `#pragma comment`: the Media Engine is activated via `CoCreateInstance`; the Windows SDK documents `mfmediaengine.h` as the interface header and does not provide a corresponding import library. The Media Foundation GUIDs remain linked through `mfuuid.lib`.
- Replaced the `RGB()` macro channel conversions in the stepped title-bar gradient with explicit `COLORREF` bit packing to avoid MSVC warning C4310.

This patch addresses the reported LNK1104 and the remaining C4310 warning. A Windows GUI link/run must still be confirmed in the user's Visual Studio environment.
