# Dialogs (`Dialogs.asi`)

Modern Dark OLED redesign for all GTA: San Andreas & SA-MP (`0.3.7-R1`–`R5`, `0.3.DL-R1`) dialogs built with C++, DirectX 9, and Plugin-SDK.

## Features
- **All SA-MP Dialog Styles**: MsgBox, Input, Password (with reveal toggle), List, Tablist, and Tablist Headers with crisp embedded `Inter` typography.
- **Instant `Ctrl+F` Search**: Filter items in real time inside any list or tablist dialog.
- **Remember Selection & Input**: Restores previous list index and input text automatically where appropriate.
- **In-Game Settings Menu (`/dialogs` / `/mods` or header gear icon)**: Customize theme, accent color, font size, and opacity, auto-saved to `Dialogs.ini`.

## Installation (Pre-built)
1. Download the latest release from [moduri.ro/dialoguri](https://moduri.ro/dialoguri/).
2. Place `Dialogs.asi` and `Dialogs.ini` in your GTA: San Andreas folder or ModLoader folder.

## Building
Build `Dialogs.vcxproj` in **`Release | Win32`** with `PLUGIN_SDK_DIR` pointing to your Plugin-SDK installation.
