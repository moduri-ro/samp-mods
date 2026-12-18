#pragma once

#include <windows.h>

namespace bm {

// The game keeps warping the cursor to the window centre every frame. In
// borderless mode that steals the pointer from whatever the user switched to,
// so the calls are dropped while another process owns the foreground.
void HookSetCursorPos();

// Confines the hardware cursor to the game window's client area while it owns
// the foreground (prevents multi-monitor escape and windowed focus loss), and
// releases it immediately on Alt+Tab / focus loss.
void UpdateCursorClip(HWND window);
void ReleaseCursorClip();

}  // namespace bm
