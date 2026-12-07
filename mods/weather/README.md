# WeatherTime (`weather_time.asi`)

Lightweight standalone weather and time-of-day override plugin for GTA: San Andreas & SA-MP (`/setw`, `/sett`, configurable in `weather_time.ini`).

## Configuration (`weather_time.ini`)
```ini
[config]
weather=-1
time=-1
cmd_weather=setw
cmd_time=sett
```

## Building
Requires Visual Studio 2022 C++ (`x86` / Win32) build tools (zero external SDK dependencies):
```bat
cd mods\weather
build.bat
```
