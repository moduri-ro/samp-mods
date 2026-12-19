#include "Vault.h"
#include <wincrypt.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace
{
    AutoLoginSettings g_settings;
    std::vector<SavedServer> g_servers;
    std::wstring g_iniPath;
    std::wstring g_vaultPath;
    bool g_pathsInit = false;

    void InitPaths()
    {
        if (g_pathsInit) return;
        g_pathsInit = true;

        HMODULE hMod = nullptr;
        GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&InitPaths), &hMod);

        wchar_t path[MAX_PATH] = {};
        GetModuleFileNameW(hMod, path, MAX_PATH);
        std::wstring dir(path);
        const size_t pos = dir.find_last_of(L"\\/");
        dir = (pos != std::wstring::npos) ? dir.substr(0, pos + 1) : L"";

        g_iniPath = dir + L"AutoLogin.ini";
        g_vaultPath = dir + L"AutoLogin.vault";
    }

    bool EqualsI(const std::string& a, const std::string& b)
    {
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i)
        {
            if (tolower(static_cast<unsigned char>(a[i])) != tolower(static_cast<unsigned char>(b[i])))
                return false;
        }
        return true;
    }

    std::string EscapeField(const std::string& s)
    {
        std::string out;
        out.reserve(s.size());
        for (char c : s)
        {
            if (c == '|' || c == '\r' || c == '\n')
                out.push_back(' ');
            else
                out.push_back(c);
        }
        return out;
    }

    std::vector<std::string> Split(const std::string& s, char delim)
    {
        std::vector<std::string> parts;
        size_t start = 0;
        while (start <= s.size())
        {
            size_t pos = s.find(delim, start);
            if (pos == std::string::npos)
            {
                parts.push_back(s.substr(start));
                break;
            }
            parts.push_back(s.substr(start, pos - start));
            start = pos + 1;
        }
        return parts;
    }

    std::string BytesToHex(const BYTE* data, DWORD len)
    {
        static const char* kHex = "0123456789ABCDEF";
        std::string out;
        out.reserve(len * 2);
        for (DWORD i = 0; i < len; ++i)
        {
            out.push_back(kHex[(data[i] >> 4) & 0xF]);
            out.push_back(kHex[data[i] & 0xF]);
        }
        return out;
    }

    bool HexToBytes(const std::string& hex, std::vector<BYTE>& out)
    {
        if (hex.empty() || (hex.size() % 2) != 0)
            return false;
        auto hexVal = [](char c) -> int {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'A' && c <= 'F') return c - 'A' + 10;
            if (c >= 'a' && c <= 'f') return c - 'a' + 10;
            return -1;
        };
        out.clear();
        out.reserve(hex.size() / 2);
        for (size_t i = 0; i < hex.size(); i += 2)
        {
            int hi = hexVal(hex[i]);
            int lo = hexVal(hex[i + 1]);
            if (hi < 0 || lo < 0) return false;
            out.push_back(static_cast<BYTE>((hi << 4) | lo));
        }
        return true;
    }

    void EnsureAlias(SavedServer& srv, const std::string& ipPort)
    {
        if (ipPort.empty() || EqualsI(srv.serverKey, ipPort))
            return;
        for (const auto& a : srv.aliases)
        {
            if (EqualsI(a, ipPort)) return;
        }
        srv.aliases.push_back(ipPort);
    }

    SavedServer& GetOrCreateServer(const std::string& serverKey, const std::string& displayName, const std::string& ipPort)
    {
        if (SavedServer* existing = Vault::FindServer(serverKey, ipPort))
        {
            if (!displayName.empty())
                existing->displayName = displayName;
            EnsureAlias(*existing, ipPort);
            return *existing;
        }
        SavedServer srv;
        srv.serverKey = serverKey;
        srv.displayName = !displayName.empty() ? displayName : serverKey;
        EnsureAlias(srv, ipPort);
        g_servers.push_back(std::move(srv));
        return g_servers.back();
    }
}

AutoLoginSettings& Vault::Settings()
{
    return g_settings;
}

const std::vector<SavedServer>& Vault::Servers()
{
    return g_servers;
}

namespace
{
    DATA_BLOB MakeEntropyBlob()
    {
        static const char kEntropy[] = "MODURI.RO::AutoLogin::DPAPI::v1";
        DATA_BLOB b{};
        b.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(kEntropy));
        b.cbData = static_cast<DWORD>(sizeof(kEntropy) - 1);
        return b;
    }
}

bool Vault::EncryptPassword(const std::string& plain, std::string& outHex)
{
    outHex.clear();
    if (plain.empty()) return false;

    DATA_BLOB inBlob{};
    inBlob.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(plain.data()));
    inBlob.cbData = static_cast<DWORD>(plain.size());

    DATA_BLOB entropy = MakeEntropyBlob();
    DATA_BLOB outBlob{};
    if (!CryptProtectData(&inBlob, L"MODURI.RO AutoLogin", &entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &outBlob))
        return false;

    outHex = BytesToHex(outBlob.pbData, outBlob.cbData);
    SecureZeroMemory(outBlob.pbData, outBlob.cbData);
    LocalFree(outBlob.pbData);
    return !outHex.empty();
}

bool Vault::DecryptPassword(const std::string& hex, std::string& outPlain)
{
    outPlain.clear();
    std::vector<BYTE> raw;
    if (!HexToBytes(hex, raw) || raw.empty())
        return false;

    DATA_BLOB inBlob{};
    inBlob.pbData = raw.data();
    inBlob.cbData = static_cast<DWORD>(raw.size());

    DATA_BLOB entropy = MakeEntropyBlob();
    DATA_BLOB outBlob{};
    if (!CryptUnprotectData(&inBlob, nullptr, &entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &outBlob))
    {
        // Backward-compatible fallback for vault entries created before entropy was added
        if (!CryptUnprotectData(&inBlob, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &outBlob))
            return false;
    }

    outPlain.assign(reinterpret_cast<const char*>(outBlob.pbData), outBlob.cbData);
    SecureZeroMemory(outBlob.pbData, outBlob.cbData);
    LocalFree(outBlob.pbData);
    return !outPlain.empty();
}

void Vault::Load()
{
    InitPaths();

    // 1. Load settings from AutoLogin.ini
    g_settings.enabled            = GetPrivateProfileIntW(L"AutoLogin", L"Enabled", 1, g_iniPath.c_str()) != 0;
    g_settings.autoSubmit         = GetPrivateProfileIntW(L"AutoLogin", L"AutoSubmit", 1, g_iniPath.c_str()) != 0;
    g_settings.submitDelayMs      = std::clamp(static_cast<int>(GetPrivateProfileIntW(L"AutoLogin", L"SubmitDelayMs", 300, g_iniPath.c_str())), 100, 1500);
    g_settings.captureOnLogin     = GetPrivateProfileIntW(L"AutoLogin", L"CaptureOnLogin", 1, g_iniPath.c_str()) != 0;
    g_settings.chatNotifications  = GetPrivateProfileIntW(L"AutoLogin", L"ChatNotifications", 1, g_iniPath.c_str()) != 0;

    if (GetFileAttributesW(g_iniPath.c_str()) == INVALID_FILE_ATTRIBUTES)
        SaveSettings();

    // 2. Load encrypted accounts from AutoLogin.vault
    g_servers.clear();
    std::ifstream in(g_vaultPath.c_str(), std::ios::binary);
    if (!in.is_open())
        return;

    SavedServer* curServer = nullptr;
    std::string line;
    while (std::getline(in, line))
    {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.empty() || line[0] == '#')
            continue;

        if (line.rfind("S|", 0) == 0)
        {
            auto parts = Split(line, '|');
            if (parts.size() >= 3 && !parts[1].empty())
            {
                SavedServer srv;
                srv.serverKey = parts[1];
                srv.displayName = parts[2].empty() ? parts[1] : parts[2];
                if (parts.size() >= 4 && !parts[3].empty())
                {
                    auto als = Split(parts[3], ',');
                    for (const auto& a : als)
                        if (!a.empty()) srv.aliases.push_back(a);
                }
                g_servers.push_back(std::move(srv));
                curServer = &g_servers.back();
            }
        }
        else if (line.rfind("A|", 0) == 0 && curServer)
        {
            auto parts = Split(line, '|');
            if (parts.size() >= 5 && !parts[1].empty())
            {
                SavedAccount acc;
                acc.nickname = parts[1];
                acc.enabled  = (parts[2] == "1");
                acc.neverAsk = (parts[3] == "1");
                acc.dpapiHex = parts[4];
                curServer->accounts.push_back(std::move(acc));
            }
        }
    }
}

void Vault::SaveSettings()
{
    InitPaths();
    auto writeInt = [](const wchar_t* key, int val) {
        WritePrivateProfileStringW(L"AutoLogin", key, std::to_wstring(val).c_str(), g_iniPath.c_str());
    };
    writeInt(L"Enabled", g_settings.enabled ? 1 : 0);
    writeInt(L"AutoSubmit", g_settings.autoSubmit ? 1 : 0);
    writeInt(L"SubmitDelayMs", std::clamp(g_settings.submitDelayMs, 100, 1500));
    writeInt(L"CaptureOnLogin", g_settings.captureOnLogin ? 1 : 0);
    writeInt(L"ChatNotifications", g_settings.chatNotifications ? 1 : 0);
}

void Vault::SaveAccounts()
{
    InitPaths();
    const std::wstring tmpPath = g_vaultPath + L".tmp";
    std::ofstream out(tmpPath.c_str(), std::ios::binary | std::ios::trunc);
    if (!out.is_open())
        return;

    out << "# MODURI.RO AutoLogin Vault (Windows DPAPI encrypted per-user)\r\n";
    for (const auto& srv : g_servers)
    {
        if (srv.accounts.empty()) continue;
        std::string aliasJoined;
        for (size_t i = 0; i < srv.aliases.size(); ++i)
        {
            if (i > 0) aliasJoined.push_back(',');
            aliasJoined += EscapeField(srv.aliases[i]);
        }
        out << "S|" << EscapeField(srv.serverKey) << "|" << EscapeField(srv.displayName) << "|" << aliasJoined << "\r\n";
        for (const auto& acc : srv.accounts)
        {
            out << "A|" << EscapeField(acc.nickname)
                << "|" << (acc.enabled ? "1" : "0")
                << "|" << (acc.neverAsk ? "1" : "0")
                << "|" << acc.dpapiHex << "\r\n";
        }
    }
    out.close();
    MoveFileExW(tmpPath.c_str(), g_vaultPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

void Vault::ResetSettingsDefaults()
{
    g_settings = AutoLoginSettings{};
    SaveSettings();
}

SavedServer* Vault::FindServer(const std::string& serverKey, const std::string& ipPort)
{
    for (auto& srv : g_servers)
    {
        if (!serverKey.empty() && EqualsI(srv.serverKey, serverKey))
            return &srv;
    }
    if (!ipPort.empty())
    {
        for (auto& srv : g_servers)
        {
            if (EqualsI(srv.serverKey, ipPort))
                return &srv;
            for (const auto& a : srv.aliases)
            {
                if (EqualsI(a, ipPort))
                    return &srv;
            }
        }
    }
    if (!serverKey.empty())
    {
        for (auto& srv : g_servers)
        {
            for (const auto& a : srv.aliases)
            {
                if (EqualsI(a, serverKey))
                    return &srv;
            }
        }
    }
    return nullptr;
}

SavedAccount* Vault::FindAccount(const std::string& serverKey, const std::string& ipPort,
                                 const std::string& nickname, std::string* outMatchedServerKey)
{
    if (nickname.empty()) return nullptr;
    SavedServer* srv = FindServer(serverKey, ipPort);
    if (!srv) return nullptr;
    if (outMatchedServerKey) *outMatchedServerKey = srv->serverKey;
    for (auto& acc : srv->accounts)
    {
        if (EqualsI(acc.nickname, nickname))
            return &acc;
    }
    return nullptr;
}

bool Vault::SaveAccountEncrypted(const std::string& serverKey, const std::string& displayName,
                                 const std::string& ipPort, const std::string& nickname,
                                 const std::string& dpapiHex, bool enabled)
{
    if (serverKey.empty() || nickname.empty() || dpapiHex.empty())
        return false;

    SavedServer& srv = GetOrCreateServer(serverKey, displayName, ipPort);
    for (auto& acc : srv.accounts)
    {
        if (EqualsI(acc.nickname, nickname))
        {
            acc.nickname = nickname;
            acc.dpapiHex = dpapiHex;
            acc.enabled = enabled;
            acc.neverAsk = false;
            SaveAccounts();
            return true;
        }
    }

    SavedAccount acc;
    acc.nickname = nickname;
    acc.dpapiHex = dpapiHex;
    acc.enabled = enabled;
    acc.neverAsk = false;
    srv.accounts.push_back(std::move(acc));
    SaveAccounts();
    return true;
}

bool Vault::SaveAccountPlain(const std::string& serverKey, const std::string& displayName,
                             const std::string& ipPort, const std::string& nickname,
                             const std::string& plainPassword, bool enabled)
{
    std::string hex;
    if (!EncryptPassword(plainPassword, hex))
        return false;
    return SaveAccountEncrypted(serverKey, displayName, ipPort, nickname, hex, enabled);
}

bool Vault::SetAccountEnabled(const std::string& serverKey, const std::string& nickname, bool enabled)
{
    SavedAccount* acc = FindAccount(serverKey, "", nickname);
    if (!acc) return false;
    acc->enabled = enabled;
    SaveAccounts();
    return true;
}

bool Vault::SetAccountNeverAsk(const std::string& serverKey, const std::string& displayName,
                               const std::string& ipPort, const std::string& nickname, bool neverAsk)
{
    if (serverKey.empty() || nickname.empty()) return false;
    SavedServer& srv = GetOrCreateServer(serverKey, displayName, ipPort);
    for (auto& acc : srv.accounts)
    {
        if (EqualsI(acc.nickname, nickname))
        {
            acc.neverAsk = neverAsk;
            SaveAccounts();
            return true;
        }
    }
    SavedAccount acc;
    acc.nickname = nickname;
    acc.enabled = false;
    acc.neverAsk = neverAsk;
    srv.accounts.push_back(std::move(acc));
    SaveAccounts();
    return true;
}

bool Vault::DeleteAccount(const std::string& serverKey, const std::string& nickname)
{
    for (auto it = g_servers.begin(); it != g_servers.end(); ++it)
    {
        if (!EqualsI(it->serverKey, serverKey)) continue;
        for (auto ait = it->accounts.begin(); ait != it->accounts.end(); ++ait)
        {
            if (EqualsI(ait->nickname, nickname))
            {
                it->accounts.erase(ait);
                if (it->accounts.empty())
                    g_servers.erase(it);
                SaveAccounts();
                return true;
            }
        }
    }
    return false;
}
