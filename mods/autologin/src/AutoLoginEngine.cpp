#include "AutoLoginEngine.h"
#include "Vault.h"
#include "SettingsMenu.h"
#include "ModuriNav.h"
#include <safetyhook.hpp>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <vector>

namespace
{
    safetyhook::InlineHook g_hookShow;
    safetyhook::InlineHook g_hookClose;
    safetyhook::InlineHook g_hookHide;
    bool g_hooksInstalled = false;

    // SA-MP Addon (samp.asi) self-healing hook integrity tracking
    uintptr_t g_hookedAddrShow  = 0;
    uintptr_t g_hookedAddrClose = 0;
    uintptr_t g_hookedAddrHide  = 0;
    uint8_t   g_expectedShowBytes[5]  = {};
    uint8_t   g_expectedCloseBytes[5] = {};
    uint8_t   g_expectedHideBytes[5]  = {};
    DWORD     g_lastHookIntegrityTick = 0;

    // Live CDialog polling fallback (in case SA-MP Addon bypasses CDialog::Show)
    bool g_wasMemDialogActive = false;
    int  g_lastMemDialogId    = -1;

    struct ActiveLoginDialog
    {
        bool active = false;
        void* pDialog = nullptr;
        int dialogId = -1;
        int style = 0;
        DWORD showTick = 0;
        bool filled = false;
        bool submitted = false;
        bool hasAccount = false;
        std::string matchedServerKey;
        std::string dpapiHex;
        ServerSessionInfo session;
    };

    ActiveLoginDialog g_activeLogin;
    PendingCaptureInfo g_pendingCapture;
    bool g_inOurAutoSubmit = false;

    // Wrong-password loop guard
    DWORD g_lastAutoSubmitTick = 0;
    std::string g_lastAutoSubmitIdentity;
    bool g_wrongPasswordPaused = false;

    // Hotkey edge tracking for save bar
    bool g_wasCtrlSDown = false;
    bool g_wasCtrlNDown = false;

    ServerSessionInfo g_cachedSession;
    DWORD g_lastSessionTick = 0;

    std::string ToLowerClean(const char* raw)
    {
        std::string s = SampUtils::StripSampColors(raw);
        for (char& c : s)
        {
            if (c >= 'A' && c <= 'Z')
                c = static_cast<char>(c + ('a' - 'A'));
        }
        return s;
    }

    bool ContainsAny(const std::string& haystack, const char* const* needles, size_t count)
    {
        for (size_t i = 0; i < count; ++i)
        {
            if (haystack.find(needles[i]) != std::string::npos)
                return true;
        }
        return false;
    }

    bool IsLoginDialog(int style, const char* szCaption, const char* szText, const char* szButton1, const std::string& nickname)
    {
        // Only DIALOG_STYLE_INPUT (1) or DIALOG_STYLE_PASSWORD (3)
        if (style != 1 && style != 3)
            return false;

        const std::string cap  = ToLowerClean(szCaption);
        const std::string body = ToLowerClean(szText);
        const std::string btn1 = ToLowerClean(szButton1);
        const std::string all  = cap + "\n" + body;

        // Explicit negative exclusions (registration, password change, PIN/2FA, bank, email, captcha)
        static const char* const kExclude[] = {
            "register", "inregistr", "creeaz", "create account", "new account", "cont nou",
            "new password", "parola noua", "schimb", "change pass", "reset pass",
            "confirm", "re-enter", "repet", "cod pin", "pin code", "enter pin", "introdu pin",
            "security code", "authenticator", "google auth", "2fa", "two-factor",
            "e-mail", "email", "banca", "bank", "withdraw", "deposit", "transfer",
            "referral", "promo", "captcha", "secret question", "intrebare secreta",
            "safe code", "seif", "padlock", "lacat"
        };
        if (ContainsAny(all, kExclude, sizeof(kExclude) / sizeof(kExclude[0])))
            return false;

        static const char* const kLoginStrict[] = {
            "login", "log in", "logare", "autentific", "sign in", "conectare"
        };
        static const char* const kPasswordHints[] = {
            "parola", "password", "welcome back", "bine ai revenit",
            "introdu parola", "enter password", "your password", "parola contului", "parola ta"
        };

        if (style == 3) // DIALOG_STYLE_PASSWORD
        {
            if (ContainsAny(cap, kLoginStrict, sizeof(kLoginStrict) / sizeof(kLoginStrict[0])) ||
                ContainsAny(btn1, kLoginStrict, sizeof(kLoginStrict) / sizeof(kLoginStrict[0])) ||
                ContainsAny(all, kLoginStrict, sizeof(kLoginStrict) / sizeof(kLoginStrict[0])) ||
                ContainsAny(all, kPasswordHints, sizeof(kPasswordHints) / sizeof(kPasswordHints[0])))
            {
                return true;
            }
            if (!nickname.empty())
            {
                std::string nickLow = ToLowerClean(nickname.c_str());
                if (nickLow.size() >= 3 && all.find(nickLow) != std::string::npos)
                    return true;
            }
            return false;
        }

        // DIALOG_STYLE_INPUT (1): require explicit login indicator + password mention
        const bool hasLogin = ContainsAny(cap, kLoginStrict, sizeof(kLoginStrict) / sizeof(kLoginStrict[0])) ||
                              ContainsAny(btn1, kLoginStrict, sizeof(kLoginStrict) / sizeof(kLoginStrict[0]));
        const bool hasPass = ContainsAny(all, kPasswordHints, sizeof(kPasswordHints) / sizeof(kPasswordHints[0]));
        return hasLogin && hasPass;
    }

    std::string MakeIdentityKey(const ServerSessionInfo& s)
    {
        std::string k = s.serverKey + "|" + s.nickname;
        for (char& c : k)
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
        return k;
    }

    void NotifyChat(const char* enText, const char* roText, DWORD color = 0xFFFF505E)
    {
        if (!Vault::Settings().chatNotifications)
            return;
        const bool ro = ModuriNav::Romanian();
        char buf[145];
        std::snprintf(buf, sizeof(buf), "[AutoLogin] {E8E8F0}%s", ro ? roText : enText);
        SampUtils::AddChatMessage(buf, color);
    }

    void OnDialogShowInternal(void* pThis, int id, int style,
                              const char* szCaption, const char* szText,
                              const char* szButton1)
    {
        g_activeLogin = ActiveLoginDialog{};
        if (id < 0)
            return;

        const ServerSessionInfo session = SampUtils::GetSessionInfo();
        if (session.valid())
        {
            g_cachedSession = session;
            g_lastSessionTick = GetTickCount();
        }

        if (!IsLoginDialog(style, szCaption, szText, szButton1, session.nickname))
            return;

        // If a login dialog re-appeared shortly after a manual submit, the password was rejected -> discard pending capture!
        if (g_pendingCapture.valid && !g_pendingCapture.readyToPrompt)
        {
            g_pendingCapture = PendingCaptureInfo{};
        }

        const DWORD now = GetTickCount();
        g_activeLogin.active   = true;
        g_activeLogin.pDialog  = pThis;
        g_activeLogin.dialogId = id;
        g_activeLogin.style    = style;
        g_activeLogin.showTick = now;
        g_activeLogin.session  = session;

        if (!Vault::Settings().enabled || !session.valid())
            return;

        std::string matchedKey;
        SavedAccount* acc = Vault::FindAccount(session.serverKey, session.ipPort, session.nickname, &matchedKey);
        if (!acc || !acc->enabled || acc->dpapiHex.empty())
            return;

        // Wrong-password loop guard: never auto-submit twice in a row within 15 seconds for the same account
        const std::string ident = MakeIdentityKey(session);
        if (g_lastAutoSubmitTick != 0 && ident == g_lastAutoSubmitIdentity && (now - g_lastAutoSubmitTick) < 15000)
        {
            g_wrongPasswordPaused = true;
            NotifyChat(
                "Login reopened - auto-submit paused. Type your password or update it in /autologin.",
                "Autentificarea s-a redeschis - auto-login oprit temporar. Introdu parola sau actualizeaz-o in /autologin.");
            SettingsMenu::ShowToast("AutoLogin paused (check password)", 2500);
            return;
        }

        g_wrongPasswordPaused = false;
        g_activeLogin.hasAccount = true;
        g_activeLogin.matchedServerKey = matchedKey;
        g_activeLogin.dpapiHex = acc->dpapiHex;
    }

    void OnDialogCloseInternal(void* pThis, char button)
    {
        if (!g_activeLogin.active || pThis != g_activeLogin.pDialog)
            return;

        const ActiveLoginDialog closing = g_activeLogin;
        g_activeLogin = ActiveLoginDialog{};

        if (g_inOurAutoSubmit || button != 1)
            return;

        if (!Vault::Settings().captureOnLogin || !closing.session.valid())
            return;

        // If Dialogs.asi presented the opt-in "Remember password" checkbox for this dialog,
        // respect it strictly: if unchecked, do NOT read or capture the password at all.
        bool dialogsHandledCheck = false;
        bool dialogsSaveChecked = false;
        if (SampUtils::TryGetDialogsAsiAutoLoginCheck(closing.dialogId, dialogsHandledCheck, dialogsSaveChecked) &&
            dialogsHandledCheck)
        {
            if (!dialogsSaveChecked)
                return;
        }

        // Read the typed password from Dialogs.asi (if active) or SA-MP's CDXUTEditBox
        char passBuf[256] = {};
        bool gotText = SampUtils::TryGetDialogsAsiInput(passBuf, sizeof(passBuf));
        if (!gotText || passBuf[0] == '\0')
        {
            gotText = SampUtils::GetEditboxText(pThis, passBuf, sizeof(passBuf));
        }

        const size_t len = gotText ? strlen(passBuf) : 0;
        if (len == 0 || len > 128)
        {
            SecureZeroMemory(passBuf, sizeof(passBuf));
            return;
        }

        std::string typedPass(passBuf, len);
        SecureZeroMemory(passBuf, sizeof(passBuf));

        // Check if this exact password is already saved & enabled for this account
        SavedAccount* existing = Vault::FindAccount(closing.session.serverKey, closing.session.ipPort, closing.session.nickname);
        bool isUpdate = false;
        if (existing)
        {
            if (!dialogsSaveChecked && existing->neverAsk && existing->dpapiHex.empty())
            {
                SecureZeroMemory(typedPass.data(), typedPass.size());
                return;
            }
            if (!existing->dpapiHex.empty())
            {
                std::string savedPlain;
                if (Vault::DecryptPassword(existing->dpapiHex, savedPlain))
                {
                    const bool same = (savedPlain == typedPass);
                    SecureZeroMemory(savedPlain.data(), savedPlain.size());
                    if (same && existing->enabled)
                    {
                        g_wrongPasswordPaused = false;
                        SecureZeroMemory(typedPass.data(), typedPass.size());
                        return;
                    }
                    if (!same)
                        isUpdate = true;
                }
            }
        }

        std::string encHex;
        const bool ok = Vault::EncryptPassword(typedPass, encHex);
        SecureZeroMemory(typedPass.data(), typedPass.size());
        if (!ok)
            return;

        g_pendingCapture = PendingCaptureInfo{};
        g_pendingCapture.valid = true;
        g_pendingCapture.readyToPrompt = false;
        g_pendingCapture.autoSaveAfterConfirm = dialogsSaveChecked;
        g_pendingCapture.isUpdate = isUpdate;
        g_pendingCapture.captureTick = GetTickCount();
        g_pendingCapture.session = closing.session;
        g_pendingCapture.dpapiHex = std::move(encHex);
    }

    // Resolve only on dialog events. No references to the optional DLL survive shutdown.
    template<typename Fn> Fn DialogListener(const char* name)
    {
        HMODULE mod = GetModuleHandleA("Dialogs.asi");
        return mod ? reinterpret_cast<Fn>(GetProcAddress(mod, name)) : nullptr;
    }

    void __fastcall Hooked_CDialog_Show(void* pThis, void* /*edx*/, int id, int style,
                                        const char* szCaption, const char* szText,
                                        const char* szButton1, const char* szButton2, BOOL bServerside)
    {
        static thread_local bool s_inShow = false;
        if (g_hookShow)
            g_hookShow.thiscall<void>(pThis, id, style, szCaption, szText, szButton1, szButton2, bServerside);

        if (!s_inShow)
        {
            s_inShow = true;
            using Show = void(__cdecl*)(void*, int, int, const char*, const char*, const char*, const char*);
            if (auto show = DialogListener<Show>("Moduri_Dialogs_ShowV1"))
                show(pThis, id, style, szCaption, szText, szButton1, szButton2);
            OnDialogShowInternal(pThis, id, style, szCaption, szText, szButton1);
            s_inShow = false;
        }
    }

    void __fastcall Hooked_CDialog_Close(void* pThis, void* /*edx*/, char button)
    {
        static thread_local bool s_inClose = false;
        if (!s_inClose)
        {
            s_inClose = true;
            if (auto close = DialogListener<void(__cdecl*)(void*, char)>("Moduri_Dialogs_CloseV1"))
                close(pThis, button);
            OnDialogCloseInternal(pThis, button);
            s_inClose = false;
        }
        if (g_hookClose)
            g_hookClose.thiscall<void>(pThis, button);
    }

    void __fastcall Hooked_CDialog_Hide(void* pThis, void* /*edx*/)
    {
        if (auto hide = DialogListener<void(__cdecl*)()>("Moduri_Dialogs_HideV1"))
            hide();
        g_activeLogin = ActiveLoginDialog{};
        if (g_hookHide)
            g_hookHide.thiscall<void>(pThis);
    }

    bool SafeRead5Bytes(uintptr_t addr, uint8_t out[5])
    {
        __try
        {
            memcpy(out, reinterpret_cast<const void*>(addr), 5);
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return false;
        }
    }

    bool IsJumpIntoSampAddon(uintptr_t addr, const uint8_t curBytes[5])
    {
        if (curBytes[0] != 0xE9)
            return false;
        int32_t rel = 0;
        memcpy(&rel, curBytes + 1, 4);
        const uintptr_t jmpTarget = addr + 5 + rel;
        HMODULE hOwner = nullptr;
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCSTR>(jmpTarget), &hOwner) && hOwner)
        {
            HMODULE hSampAddon = GetModuleHandleA("samp.asi");
            return (hSampAddon && hOwner == hSampAddon);
        }
        return false;
    }

    void SelfHealDialogHook(uintptr_t addr, uint8_t expected[5], safetyhook::InlineHook& hook, void* detour)
    {
        if (!addr) return;
        uint8_t curBytes[5] = {};
        if (!SafeRead5Bytes(addr, curBytes) || memcmp(curBytes, expected, 5) == 0)
            return;

        if (IsJumpIntoSampAddon(addr, curBytes))
        {
            // SA-MP Addon (samp.asi) overwrote the prologue with its own raw JMP -> re-chain cleanly on top!
            static std::vector<safetyhook::InlineHook> s_retiredHooks;
            auto newHook = safetyhook::create_inline(reinterpret_cast<void*>(addr), detour);
            if (newHook)
            {
                s_retiredHooks.push_back(std::move(hook));
                hook = std::move(newHook);
                SafeRead5Bytes(addr, expected);
            }
        }
        else
        {
            // Another plugin (e.g. Dialogs.asi) chained cleanly on top of us -> accept new bytes
            memcpy(expected, curBytes, 5);
        }
    }

    void EnsureDialogHooks()
    {
        if (!SampUtils::IsSampInitialized())
            return;

        if (g_hooksInstalled)
        {
            const DWORD now = GetTickCount();
            if ((now - g_lastHookIntegrityTick) >= 250)
            {
                g_lastHookIntegrityTick = now;
                SelfHealDialogHook(g_hookedAddrShow,  g_expectedShowBytes,  g_hookShow,  reinterpret_cast<void*>(&Hooked_CDialog_Show));
                SelfHealDialogHook(g_hookedAddrClose, g_expectedCloseBytes, g_hookClose, reinterpret_cast<void*>(&Hooked_CDialog_Close));
                SelfHealDialogHook(g_hookedAddrHide,  g_expectedHideBytes,  g_hookHide,  reinterpret_cast<void*>(&Hooked_CDialog_Hide));
            }
            return;
        }

        const uintptr_t addrShow  = SampUtils::GetDialogShowAddr();
        const uintptr_t addrClose = SampUtils::GetDialogCloseAddr();
        const uintptr_t addrHide  = SampUtils::GetDialogHideAddr();
        if (!addrShow || !addrClose)
            return;

        if (!g_hookShow)
            g_hookShow = safetyhook::create_inline(reinterpret_cast<void*>(addrShow), Hooked_CDialog_Show);
        if (!g_hookClose)
            g_hookClose = safetyhook::create_inline(reinterpret_cast<void*>(addrClose), Hooked_CDialog_Close);
        if (addrHide && !g_hookHide)
            g_hookHide = safetyhook::create_inline(reinterpret_cast<void*>(addrHide), Hooked_CDialog_Hide);

        g_hookedAddrShow  = addrShow;
        g_hookedAddrClose = addrClose;
        g_hookedAddrHide  = addrHide;
        SafeRead5Bytes(addrShow,  g_expectedShowBytes);
        SafeRead5Bytes(addrClose, g_expectedCloseBytes);
        if (addrHide) SafeRead5Bytes(addrHide, g_expectedHideBytes);
        g_lastHookIntegrityTick = GetTickCount();

        g_hooksInstalled = g_hookShow && g_hookClose && (!addrHide || g_hookHide);
    }

    void ApplyFill(void* pDialog, const std::string& plain)
    {
        SampUtils::SetEditboxText(pDialog, plain.c_str());
        SampUtils::TrySetDialogsAsiInput(plain.c_str());
    }
}

extern "C" __declspec(dllexport) bool __cdecl Moduri_AutoLogin_EnsureDialogEventsV1()
{
    EnsureDialogHooks();
    return g_hooksInstalled;
}

void AutoLoginEngine::Initialize()
{
    EnsureDialogHooks();
}

void AutoLoginEngine::Shutdown()
{
    g_hookShow.reset();
    g_hookClose.reset();
    g_hookHide.reset();
    g_hooksInstalled = false;
    g_activeLogin = ActiveLoginDialog{};
    g_pendingCapture = PendingCaptureInfo{};
}

void AutoLoginEngine::Tick()
{
    EnsureDialogHooks();

    const DWORD now = GetTickCount();

    // Refresh cached session info periodically
    if (g_lastSessionTick == 0 || (now - g_lastSessionTick) >= 2000)
    {
        g_lastSessionTick = now;
        ServerSessionInfo s = SampUtils::GetSessionInfo();
        if (s.valid())
        {
            if (g_cachedSession.valid() && MakeIdentityKey(s) != MakeIdentityKey(g_cachedSession))
            {
                // Switched account or reconnected to another server -> reset retry guard
                g_wrongPasswordPaused = false;
                g_lastAutoSubmitTick = 0;
            }
            g_cachedSession = std::move(s);
        }
    }

    // 0. Fallback CDialog memory observer (handles SA-MP Addon / samp.asi even if CDialog::Show was bypassed)
    {
        void* pMemDlg = nullptr;
        int memId = -1, memStyle = 0;
        std::string memCap, memText;
        const bool memActive = SampUtils::ReadActiveDialogInfo(pMemDlg, memId, memStyle, memCap, memText);
        if (memActive)
        {
            if ((!g_wasMemDialogActive || memId != g_lastMemDialogId) &&
                (!g_activeLogin.active || g_activeLogin.dialogId != memId))
            {
                OnDialogShowInternal(pMemDlg, memId, memStyle, memCap.c_str(), memText.c_str(), "");
            }
            g_wasMemDialogActive = true;
            g_lastMemDialogId = memId;
        }
        else
        {
            g_wasMemDialogActive = false;
            g_lastMemDialogId = -1;
        }
    }

    // 1. Handle active login dialog Auto-Fill / Auto-Submit
    if (g_activeLogin.active && g_activeLogin.hasAccount && Vault::Settings().enabled)
    {
        if (!SampUtils::IsDialogActive() || SampUtils::GetCurrentDialogId() != g_activeLogin.dialogId)
        {
            g_activeLogin = ActiveLoginDialog{};
        }
        else
        {
            const DWORD elapsed = now - g_activeLogin.showTick;

            // Step A: Fill password after 60ms settle so Dialogs.asi / stock DXUT / samp.asi are ready
            if (!g_activeLogin.filled && elapsed >= 60)
            {
                std::string plain;
                if (Vault::DecryptPassword(g_activeLogin.dpapiHex, plain))
                {
                    ApplyFill(g_activeLogin.pDialog, plain);
                    SecureZeroMemory(plain.data(), plain.size());
                    g_activeLogin.filled = true;

                    if (!Vault::Settings().autoSubmit)
                    {
                        NotifyChat("Password auto-filled. Press Enter to log in.",
                                   "Parola completata automat. Apasa Enter pentru autentificare.");
                        SettingsMenu::ShowToast("Password filled", 1400);
                    }
                }
                else
                {
                    g_activeLogin.hasAccount = false;
                }
            }

            // Step B: Auto-Submit if enabled after configured delay
            const DWORD delayMs = static_cast<DWORD>(std::clamp(Vault::Settings().submitDelayMs, 100, 1500));
            if (g_activeLogin.filled && !g_activeLogin.submitted && Vault::Settings().autoSubmit && elapsed >= delayMs)
            {
                std::string plain;
                if (Vault::DecryptPassword(g_activeLogin.dpapiHex, plain))
                {
                    ApplyFill(g_activeLogin.pDialog, plain);
                    SecureZeroMemory(plain.data(), plain.size());

                    g_activeLogin.submitted = true;
                    g_lastAutoSubmitTick = now;
                    g_lastAutoSubmitIdentity = MakeIdentityKey(g_activeLogin.session);

                    void* pDlg = g_activeLogin.pDialog;
                    const std::string nick = g_activeLogin.session.nickname;
                    const uintptr_t closeAddr = SampUtils::GetDialogCloseAddr();
                    if (closeAddr && pDlg)
                    {
                        g_inOurAutoSubmit = true;
                        reinterpret_cast<void(__thiscall*)(void*, char)>(closeAddr)(pDlg, 1);
                        g_inOurAutoSubmit = false;

                        char msgEn[128], msgRo[128];
                        std::snprintf(msgEn, sizeof(msgEn), "Logged in as %s.", nick.c_str());
                        std::snprintf(msgRo, sizeof(msgRo), "Autentificat automat ca %s.", nick.c_str());
                        NotifyChat(msgEn, msgRo);
                        SettingsMenu::ShowToast("AutoLogin OK", 1400);
                    }
                }
                g_activeLogin = ActiveLoginDialog{};
            }
        }
    }

    // 2. Promote pending captured password after 2.5s of no re-opened login dialog (login succeeded!)
    if (g_pendingCapture.valid && !g_pendingCapture.readyToPrompt)
    {
        if (now - g_pendingCapture.captureTick >= 2500)
        {
            if (g_pendingCapture.autoSaveAfterConfirm)
            {
                // User already opted in via Dialogs.asi "Remember password" checkbox -> save immediately
                AcceptPendingCapture();
                return;
            }
            g_pendingCapture.readyToPrompt = true;
            g_pendingCapture.promptStartTick = now;
        }
    }

    // 3. Handle save bar expiration (18s) & hotkeys (Ctrl+S = Save, Ctrl+N = Never)
    if (g_pendingCapture.valid && g_pendingCapture.readyToPrompt)
    {
        if (now - g_pendingCapture.promptStartTick >= 18000)
        {
            g_pendingCapture = PendingCaptureInfo{};
            return;
        }

        const bool fg = []() {
            DWORD pid = 0;
            GetWindowThreadProcessId(GetForegroundWindow(), &pid);
            return pid == GetCurrentProcessId();
        }();
        const bool ctrlDown = fg && ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0);
        const bool ctrlS = ctrlDown && ((GetAsyncKeyState('S') & 0x8000) != 0);
        const bool ctrlN = ctrlDown && ((GetAsyncKeyState('N') & 0x8000) != 0);
        const bool pressedS = ctrlS && !g_wasCtrlSDown;
        const bool pressedN = ctrlN && !g_wasCtrlNDown;
        g_wasCtrlSDown = ctrlS;
        g_wasCtrlNDown = ctrlN;

        if (!SampUtils::IsInputActive() && !SettingsMenu::IsOpen())
        {
            if (pressedS)
            {
                AcceptPendingCapture();
            }
            else if (pressedN)
            {
                RejectPendingCapture(true);
            }
        }
    }
    else
    {
        g_wasCtrlSDown = false;
        g_wasCtrlNDown = false;
    }
}

bool AutoLoginEngine::HasPendingPrompt()
{
    return g_pendingCapture.valid && g_pendingCapture.readyToPrompt;
}

const PendingCaptureInfo& AutoLoginEngine::GetPendingCapture()
{
    return g_pendingCapture;
}

bool AutoLoginEngine::AcceptPendingCapture()
{
    if (!g_pendingCapture.valid)
        return false;

    const bool saved = Vault::SaveAccountEncrypted(
        g_pendingCapture.session.serverKey,
        g_pendingCapture.session.displayName,
        g_pendingCapture.session.ipPort,
        g_pendingCapture.session.nickname,
        g_pendingCapture.dpapiHex,
        true);

    const std::string nick = g_pendingCapture.session.nickname;
    g_pendingCapture = PendingCaptureInfo{};
    g_wrongPasswordPaused = false;

    if (saved)
    {
        char en[140], ro[140];
        std::snprintf(en, sizeof(en), "Password saved encrypted for %s. For more info use /autologin.", nick.c_str());
        std::snprintf(ro, sizeof(ro), "Parola salvata criptat pentru %s. Pentru detalii foloseste /autologin.", nick.c_str());
        NotifyChat(en, ro);
        SettingsMenu::ShowToast("Saved", 1400);
    }
    return saved;
}

void AutoLoginEngine::RejectPendingCapture(bool neverAskAgain)
{
    if (!g_pendingCapture.valid)
        return;

    if (neverAskAgain && !g_pendingCapture.isUpdate)
    {
        Vault::SetAccountNeverAsk(
            g_pendingCapture.session.serverKey,
            g_pendingCapture.session.displayName,
            g_pendingCapture.session.ipPort,
            g_pendingCapture.session.nickname,
            true);
        SettingsMenu::ShowToast("Won't ask for this account", 1400);
    }
    else
    {
        SettingsMenu::ShowToast("Dismissed", 1000);
    }
    g_pendingCapture = PendingCaptureInfo{};
}

void AutoLoginEngine::ClearWrongPasswordPause()
{
    g_wrongPasswordPaused = false;
    g_lastAutoSubmitTick = 0;
}

bool AutoLoginEngine::IsWrongPasswordPaused()
{
    return g_wrongPasswordPaused;
}

ServerSessionInfo AutoLoginEngine::GetSession()
{
    if (!g_cachedSession.valid())
    {
        g_cachedSession = SampUtils::GetSessionInfo();
        g_lastSessionTick = GetTickCount();
    }
    return g_cachedSession;
}

bool AutoLoginEngine::QueryDialogCheckbox(int dialogId, int style, const char* szCaption,
                                          const char* szText, const char* szButton1, bool* outIsUpdate)
{
    if (outIsUpdate) *outIsUpdate = false;
    if (dialogId < 0) return false;

    const auto& cfg = Vault::Settings();
    if (!cfg.enabled || !cfg.captureOnLogin)
        return false;

    const ServerSessionInfo session = SampUtils::GetSessionInfo();
    if (!session.valid())
        return false;

    if (!IsLoginDialog(style, szCaption, szText, szButton1, session.nickname))
        return false;

    const DWORD now = GetTickCount();
    const bool willPauseWrongPass = g_wrongPasswordPaused ||
        (g_lastAutoSubmitTick != 0 && MakeIdentityKey(session) == g_lastAutoSubmitIdentity && (now - g_lastAutoSubmitTick) < 15000);

    SavedAccount* acc = Vault::FindAccount(session.serverKey, session.ipPort, session.nickname);
    if (acc && !acc->dpapiHex.empty() && acc->enabled && !willPauseWrongPass)
    {
        // Already saved & active (AutoLogin will fill/submit automatically) -> no checkbox needed
        return false;
    }

    if (outIsUpdate)
        *outIsUpdate = (acc != nullptr && !acc->dpapiHex.empty());
    return true;
}

extern "C" __declspec(dllexport) bool __cdecl Moduri_AutoLogin_QueryDialogCheckbox(
    int dialogId, int style, const char* szCaption, const char* szText, const char* szButton1,
    bool* outIsUpdate)
{
    return AutoLoginEngine::QueryDialogCheckbox(dialogId, style, szCaption, szText, szButton1, outIsUpdate);
}
