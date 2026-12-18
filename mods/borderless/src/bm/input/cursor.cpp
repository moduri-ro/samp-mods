#include "input/cursor.h"

#include "core/hook.h"
#include "window/borderless.h"

#include <windows.h>

namespace bm {
namespace {

using SetCursorPosFn = BOOL (WINAPI*)(int x, int y);

SetCursorPosFn g_originalSetCursorPos = nullptr;
bool g_cursorClipped = false;

BOOL WINAPI HookedSetCursorPos(int x, int y) {
    if (!GameOwnsForeground()) {
        return TRUE;
    }
    return g_originalSetCursorPos(x, y);
}

}  // namespace

void ReleaseCursorClip() {
    if (g_cursorClipped) {
        ClipCursor(nullptr);
        g_cursorClipped = false;
    }
}

void UpdateCursorClip(HWND window) {
    if (!window || !IsWindow(window) || IsIconic(window) ||
        !IsWindowVisible(window) || WindowPutAway() || !GameOwnsForeground()) {
        ReleaseCursorClip();
        return;
    }

    RECT rc{};
    if (!GetClientRect(window, &rc)) {
        return;
    }
    POINT tl{rc.left, rc.top};
    POINT br{rc.right, rc.bottom};
    if (!ClientToScreen(window, &tl) || !ClientToScreen(window, &br)) {
        return;
    }
    RECT clip{tl.x, tl.y, br.x, br.y};
    if (clip.right <= clip.left || clip.bottom <= clip.top) {
        return;
    }

    RECT current{};
    if (!g_cursorClipped || !GetClipCursor(&current) ||
        current.left != clip.left || current.top != clip.top ||
        current.right != clip.right || current.bottom != clip.bottom) {
        if (ClipCursor(&clip)) {
            g_cursorClipped = true;
        }
    }
}

void HookSetCursorPos() {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (!user32) {
        return;
    }
    InstallExportHook(user32, "SetCursorPos",
                      reinterpret_cast<void*>(&HookedSetCursorPos),
                      reinterpret_cast<void**>(&g_originalSetCursorPos));
}

}  // namespace bm
