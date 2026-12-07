# fast.asi by moduri.ro

**fast.asi** is a lightweight, clean, and ultra-fast startup ASI plugin for **GTA San Andreas** and **SA-MP (San Andreas Multiplayer)**.

It extracts and refines the fast-loading mechanism from the well-known `crashes.asi` (by Whitetigerswt) and Ryosuke839's `fastloader.asi`, stripping away all unwanted side effects, telemetry, and configuration bloat.

---

## ⚡ What Does fast.asi Do?

When launching SA-MP or GTA San Andreas normally, the game forces you through:
1. Intro video sequences (Nvidia logo, Rockstar movies).
2. The legal copyright screen with a slow fade-in, display timer, and fade-out.
3. Repetitive splash screen raster redraw cycles.
4. Main menu delay loops.
5. In SA-MP: loading the singleplayer `main.scm` script unnecessarily.
6. In SA-MP: an artificial hardcoded 3-second (3000ms) connection delay timer.

**fast.asi bypasses all of this:**
Your game opens **instantly into SA-MP loading / connected** in **1–2 seconds flat**.

---

## 🛡️ Why fast.asi Instead of crashes.asi?

While `crashes.asi` included this fast-load capability, it also bundled many intrusive features that players often dislike:

| Feature | `crashes.asi` | `fast.asi` (moduri.ro) |
|---|:---:|:---:|
| **Instant Game Startup** | ✅ Yes | ✅ **Yes** |
| **Skip Intro Videos & Legal Screens** | ✅ Yes | ✅ **Yes** |
| **SA-MP 3-Second Connect Delay Removal** | ⚠️ Partial | ✅ **Yes (0.3.7-R1, R3, universal scan)** |
| **Calls Home / Internet Updates** | ❌ Yes (GitHub requests) | 🛡️ **NO (100% offline, private)** |
| **Screen Brightness / Gamma Loop** | ❌ Yes (every 500ms) | 🛡️ **NO (leaves brightness alone)** |
| **Fake Keypresses (F6 / ESC)** | ❌ Yes (annoying chat flash) | 🛡️ **NO** |
| **Disables Shadows / Clouds / FX** | ❌ Yes (downgrades graphics) | 🛡️ **NO (full graphic fidelity)** |
| **Creates cfg / readme files** | ❌ Yes (`crashes.cfg`) | 🛡️ **NO (zero file clutter)** |
| **External Dependencies** | ❌ Requires WinInet | 🛡️ **None (`KERNEL32.dll` only)** |

---

## 🔧 Technical Details & Memory Patches

- **Intro & Movies Skip**: Writes state `5` to `0xC8D4C0`, bypassing video playback directly to loading.
- **Legal Notice Fade-in**: NOPs 5 bytes at `0x748C2B` (v1.0 US) / `0x748C7B` (v1.01).
- **Legal Notice Duration**: Sets timer at `0x5909AB` to `1 ms`.
- **Legal Notice Fade-out**: Writes JMP `E9 8D 00 00 00` at `0x590A1D`.
- **Loading Delay Bypass**: Writes JMP `E9 40 01 00 00` at `0x590AF0`.
- **Raster Splash Hook**: Injects `ShowRaster_Prox` at `0x619440` to suppress redundant raster renders.
- **Start Game Hook**: Injects `StartGame_Prox` at `0x748D1A` to prepare instant SA-MP state or direct SP game load.
- **Menu Transition Hook**: Injects `ChangeMenu_Prox` at `0x573683`.
- **SA-MP Script Skip**: Writes `0xEB 0x32` at `0x468EB5` and `127` at `0x8A5A84` to prevent loading singleplayer `main.scm`.
- **SA-MP Connection Delay**:
  - SA-MP `0.3.7-R1`: Patches `dwSamp + 0x8A3E` (`cmp eax, 3000`) to `0`.
  - SA-MP `0.3.7-R3`: Patches `dwSamp + 0x85E2` to `0`.
  - Older versions (0.3z, 0.3x): Patches known offsets.
  - Universal fallback: Pattern scans for `\x3D\xB8\x0B\x00\x00` in `samp.dll`.

---

## 📥 Installation

1. Make sure you have an **ASI Loader** installed in your GTA San Andreas directory (e.g. `vorbisFile.dll` + `vorbisHooked.dll`, or `Silent's ASI Loader`).
2. Place `fast.asi` into your GTA San Andreas root folder (or inside `/modloader/fast_asi/`).
3. Launch SA-MP and connect to any server — the game will launch instantly!

---

## 🔨 Building from Source

### Requirements
- Windows 10/11
- Visual Studio C++ Build Tools (MSVC x86 32-bit compiler)

### Build Command
Simply execute:
```cmd
build.bat
```
This runs `rc.exe` for metadata branding and `cl.exe /O2 /MT /LD` to generate a 32-bit release DLL with static CRT.

---

## 📄 Credits & Acknowledgments
- **Ryosuke839**: Original fastloader implementation concept.
- **Whitetigerswt**: `gtasa_crashfix` / `crashes.asi` quickload research.
- **moduri.ro**: Clean standalone extraction, 0.3.7-R1 connection delay fix, and distribution.
