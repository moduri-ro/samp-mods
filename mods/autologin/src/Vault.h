#pragma once
#include <windows.h>
#include <string>
#include <vector>

struct AutoLoginSettings
{
    bool enabled = true;
    bool autoSubmit = true;         // true = Auto-Login (fill + submit), false = Auto-Fill only
    int  submitDelayMs = 300;       // 100..1500 ms
    bool captureOnLogin = true;     // Capture manual password & offer save bar
    bool chatNotifications = true;  // Subtle chat message on fill/login
};

struct SavedAccount
{
    std::string nickname;
    std::string dpapiHex; // Windows DPAPI ciphertext (per-Windows-user encrypted)
    bool enabled = true;
    bool neverAsk = false;
};

struct SavedServer
{
    std::string serverKey;            // Canonical key e.g. "rpg.b-zone.ro:7777" or "193.203.39.123:7777"
    std::string displayName;          // Server hostname for UI display
    std::vector<std::string> aliases; // Known resolved ip:port aliases
    std::vector<SavedAccount> accounts;
};

class Vault
{
public:
    static void Load();
    static void SaveSettings();
    static void SaveAccounts();
    static void ResetSettingsDefaults();

    static AutoLoginSettings& Settings();
    static const std::vector<SavedServer>& Servers();

    // DPAPI crypto helpers (Windows CryptProtectData / CryptUnprotectData)
    static bool EncryptPassword(const std::string& plain, std::string& outHex);
    static bool DecryptPassword(const std::string& hex, std::string& outPlain);

    // Account lookup & mutations
    static SavedServer* FindServer(const std::string& serverKey, const std::string& ipPort);
    static SavedAccount* FindAccount(const std::string& serverKey, const std::string& ipPort, const std::string& nickname, std::string* outMatchedServerKey = nullptr);
    static bool SaveAccountPlain(const std::string& serverKey, const std::string& displayName,
                                 const std::string& ipPort, const std::string& nickname,
                                 const std::string& plainPassword, bool enabled = true);
    static bool SaveAccountEncrypted(const std::string& serverKey, const std::string& displayName,
                                     const std::string& ipPort, const std::string& nickname,
                                     const std::string& dpapiHex, bool enabled = true);
    static bool SetAccountEnabled(const std::string& serverKey, const std::string& nickname, bool enabled);
    static bool SetAccountNeverAsk(const std::string& serverKey, const std::string& displayName,
                                   const std::string& ipPort, const std::string& nickname, bool neverAsk);
    static bool DeleteAccount(const std::string& serverKey, const std::string& nickname);
};
