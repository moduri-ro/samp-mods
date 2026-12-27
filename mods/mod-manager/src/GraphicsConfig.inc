// Included inside SettingsMenu.cpp's anonymous namespace. The editor, renderer
// pipelines and seasonal settings are intentionally outside these profiles.
namespace GraphicsConfig
{
    struct State
    {
        bool available = false;
        bool shadows = true, lights = true, beams = true, smaa = true, hdr = true;
        int resolution = 2048, vehicle = 100;
        int preset() const;
    };

    void applyPreset(State& s, int index)
    {
        if (index < 0 || index > 2) return;
        const bool available = s.available;
        s = State{};
        s.available = available;
        if (index == 0) {
            s.resolution = 1024;
            s.shadows = s.beams = s.smaa = false;
        } else if (index == 2) {
            s.resolution = 4096;
        }
    }

    int State::preset() const
    {
        if (available) {
            for (int i = 0; i < 3; ++i) {
                State profile;
                applyPreset(profile, i);
                if (shadows == profile.shadows && lights == profile.lights &&
                    beams == profile.beams && smaa == profile.smaa && hdr == profile.hdr &&
                    resolution == profile.resolution && vehicle == profile.vehicle)
                    return i;
            }
        }
        return 3;
    }

    // Keep the readable and writable keys in one allowlist. Vehicle intensity
    // uses a decimal multiplier in Proper Shaders and whole percent in the UI.
    struct Setting { const wchar_t* file; const char* section; const char* key; };
    constexpr Setting keys[] = {
        {L"ProperShaders - Lighting.ini", "Shadows", "Enabled"},
        {L"ProperShaders - Lighting.ini", "Shadows", "Resolution"},
        {L"ProperShaders - Base.ini", "DeferredRenderer", "DeferredLights"},
        {L"ProperShaders - Lights.ini", "DeferredLights", "VehicleLightsIntensity"},
        {L"ProperShaders - Fog.ini", "VolumetricLights", "Enabled"},
        {L"ProperShaders - PostFX.ini", "SMAA", "Enabled"},
        {L"ProperShaders - PostFX.ini", "SimulateHDR", "Enabled"}
    };
    constexpr int keyCount = sizeof(keys) / sizeof(keys[0]);

    State load()
    {
        const auto dir = GetProperShadersSettingsDirW();
        if (dir.empty()) return {};
        std::string values[keyCount];
        for (int i = 0; i < keyCount; ++i) {
            const auto& k = keys[i];
            values[i] = ReadProperShadersIniValue(dir + k.file, k.section, k.key, "");
            if (values[i].empty()) return {};
        }
        for (int i : {0, 2, 4, 5, 6})
            if (values[i] != "0" && values[i] != "1") return {};
        State s;
        s.shadows = values[0] == "1";
        s.resolution = atoi(values[1].c_str());
        if (s.resolution != 1024 && s.resolution != 2048 &&
            s.resolution != 4096 && s.resolution != 8192) return {};
        s.lights = values[2] == "1";
        char* end = nullptr;
        double intensity = strtod(values[3].c_str(), &end);
        if (*end || !std::isfinite(intensity) || intensity < 0 || intensity > 5) return {};
        s.vehicle = int(std::lround(intensity * 100));
        s.beams = values[4] == "1";
        s.smaa = values[5] == "1";
        s.hdr = values[6] == "1";
        s.available = true;
        return s;
    }

    bool save(State& s)
    {
        const State before = load();
        const bool validResolution = s.resolution == 1024 || s.resolution == 2048 ||
            s.resolution == 4096 || (s.resolution == 8192 && before.resolution == 8192);
        if (!before.available || !s.available || s.vehicle < 0 || s.vehicle > 500 || !validResolution) {
            s = before;
            return false;
        }
        const auto dir = GetProperShadersSettingsDirW();
        const int from[keyCount] = {before.shadows, before.resolution, before.lights,
            before.vehicle, before.beams, before.smaa, before.hdr};
        const int to[keyCount] = {s.shadows, s.resolution, s.lights, s.vehicle, s.beams, s.smaa, s.hdr};
        std::string previous[keyCount];
        for (int i = 0; i < keyCount; ++i) {
            if (from[i] == to[i]) continue;
            const auto& k = keys[i];
            const auto path = dir + k.file;
            previous[i] = ReadProperShadersIniValue(path, k.section, k.key, "");
            char value[24];
            if (i == 3) sprintf_s(value, "%d.%02d", s.vehicle / 100, s.vehicle % 100);
            else sprintf_s(value, "%d", to[i]);
            if (!previous[i].empty() && UpdateProperShadersIniKey(path, k.section, k.key, value) &&
                ReadProperShadersIniValue(path, k.section, k.key, "") == value) continue;

            // A preset spans several files. Undo earlier writes on failure,
            // then report the actual state even if the rollback failed.
            for (int j = i; j >= 0; --j) {
                if (previous[j].empty()) continue;
                const auto& old = keys[j];
                UpdateProperShadersIniKey(dir + old.file, old.section, old.key, previous[j].c_str());
            }
            s = load();
            return false;
        }
        s = load();
        return s.available;
    }
}
