#pragma once

#include <windows.h>
#include <string>

namespace bm {

constexpr LONG kFrameStyleBits = WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX |
                                 WS_MAXIMIZEBOX | WS_SYSMENU | WS_BORDER |
                                 WS_DLGFRAME;
constexpr LONG kFrameExStyleBits = WS_EX_DLGMODALFRAME | WS_EX_WINDOWEDGE |
                                   WS_EX_CLIENTEDGE | WS_EX_STATICEDGE;

bool GameOwnsForeground();

void ApplyBorderlessStyle(HWND window);
void ForceBringToFront(HWND window);

int GetMonitorCount();
std::string GetMonitorLabel(int index);
void GetTargetMonitorSize(int& outW, int& outH);

bool BorderlessApplied();
bool BorderlessPending();
void SetBorderlessPending(bool pending);
bool IsApplyingStyle();

bool WindowPutAway();
void SetWindowPutAway(bool putAway);

void ResetBorderlessState();

}  // namespace bm
