# Cruise Control

Press = while driving at 5 km/h or more. Press it again, brake or use the handbrake to cancel. You steer.

- Hold speed adjusts the accelerator to approach the selected speed. Hills can change the actual speed.
- Hold throttle keeps the accelerator down like holding W.
- Auto cruise sets a new target each time you release W. Enabling it hides the indicator until you turn the indicator back on.
- /cruisemod opens settings. With ModManager installed, use /mods > More settings > Cruise Control.
- /run moves forward on foot for up to 30 seconds. Press W to stop. It also stops on focus loss or blocked movement.

Cruise can stay active on Alt+Tab if the game keeps running. Stay at the controls. Impact and stall detection cannot prevent every collision. Check server rules before using these features.

Install an ASI Loader and copy CruiseControl.asi and CruiseControl.ini beside gta_sa.exe. Remove old ccontrol scripts first.

Build Release for Win32 with PLUGIN_SDK_DIR set. Keep the sibling scoreboard/src directory for shared SA-MP and menu helpers. The control tests are in tests/control.cpp.

[Download and installation](https://moduri.ro/cruise-control/en/)
