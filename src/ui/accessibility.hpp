#pragma once

#include <windows.h>

namespace xpplayer::ui {

class PlayerWindow;
LRESULT accessibleObject(PlayerWindow& window, WPARAM wParam);
constexpr UINT kAccessibleAction = WM_APP + 32;

} // namespace xpplayer::ui
