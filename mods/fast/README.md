# fast.asi by moduri.ro

**fast.asi** shortens SA-MP connection and reconnect delays, keeps world streaming active while the client waits, and speeds up exit with `/q`.

GTA San Andreas plays its normal startup sequence. The SA-MP speedups apply during connection and spawn.

---

## 📥 Installation

1. Make sure you have an **ASI Loader** installed in your GTA San Andreas directory (e.g. `vorbisFile.dll` + `vorbisHooked.dll`, or `Silent's ASI Loader`).
2. Place `fast.asi` into your GTA San Andreas root folder (or inside `/modloader/fast_asi/`).
3. Launch SA-MP and connect to a server.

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
