// Integração com o sistema: teclado, rede, bateria, volume, brilho, tema, energia, barra de tarefas.
#include <winsock2.h>
#include <ws2tcpip.h>
#include "app.h"
#include <iphlpapi.h>
#include <netioapi.h>
#include <wlanapi.h>
#include <wbemidl.h>
#include <physicalmonitorenumerationapi.h>
#include <highlevelmonitorconfigurationapi.h>
#include <powrprof.h>

#ifndef EWX_HYBRID_SHUTDOWN
#define EWX_HYBRID_SHUTDOWN 0x00400000
#endif

// ================================================================== keyboard
static bool IsExtended(WORD vk) {
    switch (vk) {
    case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN: case VK_LWIN: case VK_RWIN:
    case VK_INSERT: case VK_DELETE: case VK_HOME: case VK_END: case VK_PRIOR: case VK_NEXT:
    case VK_MEDIA_NEXT_TRACK: case VK_MEDIA_PREV_TRACK: case VK_MEDIA_PLAY_PAUSE: case VK_MEDIA_STOP:
    case VK_VOLUME_MUTE: case VK_VOLUME_UP: case VK_VOLUME_DOWN:
        return true;
    }
    return false;
}

void SendKeys(std::initializer_list<WORD> keys) {
    std::vector<INPUT> in;
    for (WORD k : keys) {
        INPUT i{}; i.type = INPUT_KEYBOARD; i.ki.wVk = k;
        i.ki.wScan = (WORD)MapVirtualKeyW(k, MAPVK_VK_TO_VSC);
        if (IsExtended(k)) i.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
        in.push_back(i);
    }
    for (auto it = keys.end(); it != keys.begin();) {
        --it;
        INPUT i{}; i.type = INPUT_KEYBOARD; i.ki.wVk = *it;
        i.ki.wScan = (WORD)MapVirtualKeyW(*it, MAPVK_VK_TO_VSC);
        i.ki.dwFlags = KEYEVENTF_KEYUP | (IsExtended(*it) ? KEYEVENTF_EXTENDEDKEY : 0);
        in.push_back(i);
    }
    SendInput((UINT)in.size(), in.data(), sizeof(INPUT));
}

void OpenUri(const std::wstring& uri, const std::wstring& args) {
    ShellExecuteW(nullptr, nullptr, uri.c_str(), args.empty() ? nullptr : args.c_str(), nullptr, SW_SHOWNORMAL);
}

// ================================================================== battery
void GetBatteryDetail(int& pct, bool& charging, bool& ac, int& secondsLeft) {
    SYSTEM_POWER_STATUS s{};
    GetSystemPowerStatus(&s);
    pct = s.BatteryLifePercent == 255 ? -1 : s.BatteryLifePercent;
    charging = (s.BatteryFlag & 8) != 0;
    ac = s.ACLineStatus == 1;
    secondsLeft = s.BatteryLifeTime == (DWORD)-1 ? -1 : (int)s.BatteryLifeTime;
}

bool GetBattery(int& pct, bool& charging) {
    SYSTEM_POWER_STATUS s{};
    if (!GetSystemPowerStatus(&s)) return false;
    if (s.BatteryFlag == 128 || s.BatteryFlag == 255 || s.BatteryLifePercent == 255) return false;
    pct = s.BatteryLifePercent;
    charging = (s.BatteryFlag & 8) || s.ACLineStatus == 1;
    return true;
}

// ================================================================== network (event-driven)
static HANDLE s_wlan = nullptr;
static HANDLE s_ipNotify = nullptr;
static HWND s_netNotify = nullptr;

static void WINAPI WlanCb(PWLAN_NOTIFICATION_DATA d, PVOID) {
    if (!d) return;
    if (d->NotificationSource == WLAN_NOTIFICATION_SOURCE_ACM) {
        switch (d->NotificationCode) {
        case wlan_notification_acm_connection_complete: {
            auto cd = (PWLAN_CONNECTION_NOTIFICATION_DATA)d->pData;
            bool ok = !cd || cd->wlanReasonCode == 0 /*WLAN_REASON_CODE_SUCCESS*/;
            PostMessageW(s_netNotify, WM_APP_NET, ok ? 1 : 2, 0);
            break;
        }
        case 11: /*connection_attempt_fail*/
            PostMessageW(s_netNotify, WM_APP_NET, 2, 0);
            break;
        case wlan_notification_acm_disconnected:
        case wlan_notification_acm_interface_arrival:
        case wlan_notification_acm_interface_removal:
            PostMessageW(s_netNotify, WM_APP_NET, 0, 0);
            break;
        case 7: /*scan_complete*/ case 8: /*scan_fail*/ case 18: /*network_not_available*/ case 19: /*network_available*/
            PostMessageW(s_netNotify, WM_APP_WIFISCAN, 0, 0);
            break;
        }
    } else if (d->NotificationSource == WLAN_NOTIFICATION_SOURCE_MSM &&
               d->NotificationCode == 8 /*wlan_notification_msm_signal_quality_change*/) {
        PostMessageW(s_netNotify, WM_APP_NET, 0, 0);
    }
}

static VOID NETIOAPI_API_ IpCb(PVOID, PMIB_IPINTERFACE_ROW, MIB_NOTIFICATION_TYPE) {
    PostMessageW(s_netNotify, WM_APP_NET, 0, 0);
}

void Net_Init(HWND notify) {
    s_netNotify = notify;
    DWORD ver = 0;
    if (WlanOpenHandle(2, nullptr, &ver, &s_wlan) == ERROR_SUCCESS) {
        WlanRegisterNotification(s_wlan, WLAN_NOTIFICATION_SOURCE_ACM | WLAN_NOTIFICATION_SOURCE_MSM, TRUE,
                                 (WLAN_NOTIFICATION_CALLBACK)WlanCb, nullptr, nullptr, nullptr);
    } else s_wlan = nullptr;
    NotifyIpInterfaceChange(AF_UNSPEC, (PIPINTERFACE_CHANGE_CALLBACK)IpCb, nullptr, FALSE, &s_ipNotify);
}

HANDLE Wlan_Handle() { return s_wlan; }

void Net_Shutdown() {
    if (s_ipNotify) { CancelMibChangeNotify2(s_ipNotify); s_ipNotify = nullptr; }
    if (s_wlan) { WlanRegisterNotification(s_wlan, WLAN_NOTIFICATION_SOURCE_NONE, TRUE, nullptr, nullptr, nullptr, nullptr);
                  WlanCloseHandle(s_wlan, nullptr); s_wlan = nullptr; }
}

static bool AnyWiredUp() {
    ULONG sz = 16 * 1024;
    std::vector<BYTE> buf(sz);
    ULONG flags = GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    ULONG r = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, (PIP_ADAPTER_ADDRESSES)buf.data(), &sz);
    if (r == ERROR_BUFFER_OVERFLOW) { buf.resize(sz); r = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, (PIP_ADAPTER_ADDRESSES)buf.data(), &sz); }
    if (r != NO_ERROR) return false;
    for (auto a = (PIP_ADAPTER_ADDRESSES)buf.data(); a; a = a->Next) {
        if (a->IfType == IF_TYPE_SOFTWARE_LOOPBACK || a->IfType == IF_TYPE_IEEE80211) continue;
        if (a->OperStatus != IfOperStatusUp) continue;
        if (a->FirstGatewayAddress) return true;
    }
    return false;
}

void Net_Get(int& state, int& quality, std::wstring& ssid) {
    state = 0; quality = 0; ssid.clear();
    if (s_wlan) {
        PWLAN_INTERFACE_INFO_LIST list = nullptr;
        if (WlanEnumInterfaces(s_wlan, nullptr, &list) == ERROR_SUCCESS && list) {
            for (DWORD i = 0; i < list->dwNumberOfItems; ++i) {
                auto& itf = list->InterfaceInfo[i];
                if (itf.isState != wlan_interface_state_connected) continue;
                state = 1; quality = 70;
                DWORD sz = 0; PWLAN_CONNECTION_ATTRIBUTES ca = nullptr; WLAN_OPCODE_VALUE_TYPE vt;
                if (WlanQueryInterface(s_wlan, &itf.InterfaceGuid, wlan_intf_opcode_current_connection, nullptr,
                                       &sz, (PVOID*)&ca, &vt) == ERROR_SUCCESS && ca) {
                    quality = (int)ca->wlanAssociationAttributes.wlanSignalQuality;
                    auto& s = ca->wlanAssociationAttributes.dot11Ssid;
                    if (s.uSSIDLength > 0) {
                        int n = MultiByteToWideChar(CP_UTF8, 0, (LPCCH)s.ucSSID, (int)s.uSSIDLength, nullptr, 0);
                        ssid.resize(n);
                        MultiByteToWideChar(CP_UTF8, 0, (LPCCH)s.ucSSID, (int)s.uSSIDLength, &ssid[0], n);
                    }
                    WlanFreeMemory(ca);
                }
                break;
            }
            WlanFreeMemory(list);
        }
    }
    if (state == 0 && AnyWiredUp()) state = 2;
}

// ================================================================== brightness (thread própria, ociosa quando não usada)
static HANDLE s_brEvent = nullptr;
static volatile LONG s_brTarget = -1;
static volatile LONG s_brRead = 0;
static HWND s_brNotify = nullptr;

struct WmiBrightness {
    IWbemServices* svc = nullptr;
    BSTR path = nullptr;
    IWbemClassObject* inParams = nullptr;
    bool tried = false, ok = false;

    bool Init() {
        if (tried) return ok;
        tried = true;
        IWbemLocator* loc = nullptr;
        if (FAILED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_IWbemLocator, (void**)&loc))) return false;
        BSTR ns = SysAllocString(L"ROOT\\WMI");
        HRESULT hr = loc->ConnectServer(ns, nullptr, nullptr, nullptr, 0, nullptr, nullptr, &svc);
        SysFreeString(ns); loc->Release();
        if (FAILED(hr)) return false;
        CoSetProxyBlanket(svc, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL,
                          RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
        ok = Read() >= 0;
        return ok;
    }
    IWbemClassObject* First(const wchar_t* q) {
        IEnumWbemClassObject* en = nullptr;
        BSTR lang = SysAllocString(L"WQL"), query = SysAllocString(q);
        HRESULT hr = svc->ExecQuery(lang, query, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &en);
        SysFreeString(lang); SysFreeString(query);
        if (FAILED(hr) || !en) return nullptr;
        IWbemClassObject* obj = nullptr; ULONG ret = 0;
        en->Next(2000, 1, &obj, &ret);
        en->Release();
        return ret ? obj : nullptr;
    }
    int Read() {
        IWbemClassObject* o = First(L"SELECT CurrentBrightness FROM WmiMonitorBrightness WHERE Active=TRUE");
        if (!o) return -1;
        VARIANT v; VariantInit(&v); int r = -1;
        if (SUCCEEDED(o->Get(L"CurrentBrightness", 0, &v, nullptr, nullptr))) {
            if (v.vt == VT_UI1) r = v.bVal; else if (v.vt == VT_I4) r = v.lVal;
        }
        VariantClear(&v); o->Release();
        return r;
    }
    void Write(int value) {
        if (!path) {
            IWbemClassObject* o = First(L"SELECT * FROM WmiMonitorBrightnessMethods WHERE Active=TRUE");
            if (!o) return;
            VARIANT v; VariantInit(&v);
            if (SUCCEEDED(o->Get(L"__PATH", 0, &v, nullptr, nullptr)) && v.vt == VT_BSTR) path = SysAllocString(v.bstrVal);
            VariantClear(&v); o->Release();
            IWbemClassObject* cls = nullptr; IWbemClassObject* def = nullptr;
            BSTR cn = SysAllocString(L"WmiMonitorBrightnessMethods");
            if (SUCCEEDED(svc->GetObject(cn, 0, nullptr, &cls, nullptr)) && cls) {
                if (SUCCEEDED(cls->GetMethod(L"WmiSetBrightness", 0, &def, nullptr)) && def) {
                    def->SpawnInstance(0, &inParams); def->Release();
                }
                cls->Release();
            }
            SysFreeString(cn);
        }
        if (!path || !inParams) return;
        VARIANT t; VariantInit(&t); t.vt = VT_I4; t.lVal = 0;
        VARIANT b; VariantInit(&b); b.vt = VT_UI1; b.bVal = (BYTE)std::clamp(value, 0, 100);
        inParams->Put(L"Timeout", 0, &t, 0);
        inParams->Put(L"Brightness", 0, &b, 0);
        BSTR mn = SysAllocString(L"WmiSetBrightness");
        svc->ExecMethod(path, mn, 0, nullptr, inParams, nullptr, nullptr);
        SysFreeString(mn);
    }
};

static BOOL CALLBACK MonEnum(HMONITOR m, HDC, LPRECT, LPARAM lp) { ((std::vector<HMONITOR>*)lp)->push_back(m); return TRUE; }

static int Ddc(int setValue) { // setValue < 0 => ler
    std::vector<HMONITOR> mons; EnumDisplayMonitors(nullptr, nullptr, MonEnum, (LPARAM)&mons);
    int result = -1;
    for (HMONITOR hm : mons) {
        DWORD n = 0;
        if (!GetNumberOfPhysicalMonitorsFromHMONITOR(hm, &n) || n == 0) continue;
        std::vector<PHYSICAL_MONITOR> pm(n);
        if (!GetPhysicalMonitorsFromHMONITOR(hm, n, pm.data())) continue;
        for (auto& p : pm) {
            DWORD mn = 0, cur = 0, mx = 0;
            if (GetMonitorBrightness(p.hPhysicalMonitor, &mn, &cur, &mx) && mx > mn) {
                if (setValue < 0) { if (result < 0) result = (int)((cur - mn) * 100 / (mx - mn)); }
                else { SetMonitorBrightness(p.hPhysicalMonitor, mn + (mx - mn) * (DWORD)setValue / 100); result = setValue; }
            }
        }
        DestroyPhysicalMonitors(n, pm.data());
    }
    return result;
}

static DWORD WINAPI BrightnessThread(LPVOID) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    WmiBrightness wmi;
    int mode = 0; // 0 desconhecido, 1 wmi, 2 ddc, 3 nenhum
    for (;;) {
        WaitForSingleObject(s_brEvent, INFINITE);
        if (mode == 0) {
            if (wmi.Init()) mode = 1;
            else mode = (Ddc(-1) >= 0) ? 2 : 3;
        }
        if (InterlockedExchange(&s_brRead, 0)) {
            int v = mode == 1 ? wmi.Read() : mode == 2 ? Ddc(-1) : -1;
            PostMessageW(s_brNotify, WM_APP_BRIGHTNESS, (WPARAM)(v + 1), 0);
        }
        LONG t;
        while ((t = InterlockedExchange(&s_brTarget, -1)) >= 0) {
            if (mode == 1) wmi.Write(t); else if (mode == 2) Ddc(t);
        }
    }
}

static void EnsureBrightnessThread() {
    if (s_brEvent) return;
    s_brEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HANDLE th = CreateThread(nullptr, 64 * 1024, BrightnessThread, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (th) { SetThreadPriority(th, THREAD_PRIORITY_BELOW_NORMAL); CloseHandle(th); }
}

void Brightness_RequestRead(HWND notify) {
    EnsureBrightnessThread();
    s_brNotify = notify;
    InterlockedExchange(&s_brRead, 1);
    SetEvent(s_brEvent);
}
void Brightness_Set(int v) {
    EnsureBrightnessThread();
    InterlockedExchange(&s_brTarget, std::clamp(v, 0, 100));
    SetEvent(s_brEvent);
}

// ================================================================== theme
static const wchar_t* kPersonalize = L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
bool IsDarkModeOn() {
    DWORD v = 1, sz = sizeof(v);
    RegGetValueW(HKEY_CURRENT_USER, kPersonalize, L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &v, &sz);
    return v == 0;
}
void SetDarkMode(bool dark) {
    DWORD v = dark ? 0 : 1;
    RegSetKeyValueW(HKEY_CURRENT_USER, kPersonalize, L"AppsUseLightTheme", REG_DWORD, &v, sizeof(v));
    RegSetKeyValueW(HKEY_CURRENT_USER, kPersonalize, L"SystemUsesLightTheme", REG_DWORD, &v, sizeof(v));
    DWORD_PTR r;
    SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, (LPARAM)L"ImmersiveColorSet", SMTO_ABORTIFHUNG, 200, &r);
}

// ================================================================== power
static void EnableShutdownPriv() {
    HANDLE tok;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &tok)) return;
    TOKEN_PRIVILEGES tp{}; tp.PrivilegeCount = 1;
    LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &tp.Privileges[0].Luid);
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    AdjustTokenPrivileges(tok, FALSE, &tp, 0, nullptr, nullptr);
    CloseHandle(tok);
}
void DoSleep()    { EnableShutdownPriv(); SetSuspendState(FALSE, FALSE, FALSE); }
void DoRestart()  { EnableShutdownPriv(); ExitWindowsEx(EWX_REBOOT, SHTDN_REASON_MAJOR_OTHER | SHTDN_REASON_FLAG_PLANNED); }
void DoShutdown() { EnableShutdownPriv(); ExitWindowsEx(EWX_POWEROFF | EWX_HYBRID_SHUTDOWN, SHTDN_REASON_MAJOR_OTHER | SHTDN_REASON_FLAG_PLANNED); }
void DoLogoff()   { ExitWindowsEx(EWX_LOGOFF, 0); }

// ================================================================== startup
static const wchar_t* kRun = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
bool StartupEnabled() {
    return RegGetValueW(HKEY_CURRENT_USER, kRun, APP_NAME, RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
}
void SetStartup(bool on) {
    if (on) {
        wchar_t exe[MAX_PATH]; GetModuleFileNameW(nullptr, exe, MAX_PATH);
        std::wstring v = L"\""; v += exe; v += L"\"";
        RegSetKeyValueW(HKEY_CURRENT_USER, kRun, APP_NAME, REG_SZ, v.c_str(), (DWORD)((v.size() + 1) * 2));
    } else {
        RegDeleteKeyValueW(HKEY_CURRENT_USER, kRun, APP_NAME);
    }
}

// ================================================================== EcoQoS (Windows 11): roda em núcleos de eficiência
void SetEcoQoS(bool on) {
    struct PPTS { ULONG Version, ControlMask, StateMask; };
    typedef BOOL(WINAPI* SPI)(HANDLE, int, LPVOID, DWORD);
    auto fn = (SPI)(void*)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessInformation");
    if (!fn) return;
    PPTS s{ 1, 1, on ? 1u : 0u }; // PROCESS_POWER_THROTTLING_EXECUTION_SPEED
    fn(GetCurrentProcess(), 4 /*ProcessPowerThrottling*/, &s, sizeof(s));
}

// ================================================================== taskbar
// A barra do Explorer (nunca a nossa janela "Shell_TrayWnd" do host de bandeja)
HWND ExplorerTray() {
    HWND h = nullptr;
    while ((h = FindWindowExW(nullptr, h, L"Shell_TrayWnd", nullptr)))
        if (!Tray_IsOurs(h)) return h;
    return nullptr;
}

static bool s_tbHidden = false;

static void ForEachTaskbar(const std::function<void(HWND)>& fn) {
    if (HWND tb = ExplorerTray()) fn(tb);
    HWND h = nullptr;
    while ((h = FindWindowExW(nullptr, h, L"Shell_SecondaryTrayWnd", nullptr))) fn(h);
}

static void SendAppBarState(HWND tb, LPARAM state) {
    APPBARDATA abd{ sizeof(abd) }; abd.hWnd = tb; abd.lParam = state;
    SHAppBarMessage(ABM_SETSTATE, &abd);
}

void Taskbar_Hide() {
    HWND tb = ExplorerTray();
    if (!tb) return;
    if (g_cfg.origTaskbarState < 0) {
        APPBARDATA abd{ sizeof(abd) }; abd.hWnd = tb;
        g_cfg.origTaskbarState = (int)SHAppBarMessage(ABM_GETSTATE, &abd);
        WritePrivateProfileStringW(L"Interno", L"EstadoOriginalBarraTarefas",
                                   std::to_wstring(g_cfg.origTaskbarState).c_str(), ConfigPath().c_str());
    }
    SendAppBarState(tb, ABS_AUTOHIDE);
    ForEachTaskbar([](HWND h) { ShowWindow(h, SW_HIDE); });
    s_tbHidden = true;
    Taskbar_HookShow(true);
}

void Taskbar_Restore() {
    Taskbar_HookShow(false);
    HWND tb = ExplorerTray();
    if (tb) {
        SendAppBarState(tb, g_cfg.origTaskbarState >= 0 ? g_cfg.origTaskbarState : ABS_ALWAYSONTOP);
        ForEachTaskbar([](HWND h) { ShowWindow(h, SW_SHOWNA); });
    }
    WritePrivateProfileStringW(L"Interno", L"EstadoOriginalBarraTarefas", nullptr, ConfigPath().c_str());
    g_cfg.origTaskbarState = -1;
    s_tbHidden = false;
}

static bool IsShellUi(HWND h) {
    static const wchar_t* cls[] = { L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd", L"NotifyIconOverflowWindow",
        L"TopLevelWindowForOverflowXamlIsland", L"Windows.UI.Core.CoreWindow", L"Xaml_WindowedPopupClass",
        L"#32768", L"XamlExplorerHostIslandWindow", L"Shell_InputSwitchTopLevelWindow", L"ControlCenterWindow" };
    std::wstring c = WindowClass(h);
    for (auto s : cls) if (c == s) return true;
    return false;
}

// O Windows 11 reexibe a barra (modo "ocultar automaticamente") quando o mouse encosta na borda inferior.
// Um gancho de eventos restrito ao processo do Explorer avisa no instante em que ela aparece, e a escondemos de novo.
static HWINEVENTHOOK s_tbShowHook = nullptr;

static void CALLBACK TaskbarShowProc(HWINEVENTHOOK, DWORD, HWND h, LONG obj, LONG child, DWORD, DWORD) {
    if (!s_tbHidden || obj != OBJID_WINDOW || child != CHILDID_SELF || !h) return;
    wchar_t cls[64]; if (!GetClassNameW(h, cls, 64)) return;
    if (wcscmp(cls, L"Shell_TrayWnd") != 0 && wcscmp(cls, L"Shell_SecondaryTrayWnd") != 0) return;
    if (Tray_IsOurs(h)) return;
    HWND fg = GetForegroundWindow();
    if (fg && fg != h && IsShellUi(fg)) return; // menu Iniciar/busca abertos: escondemos quando fecharem
    ShowWindowAsync(h, SW_HIDE);
}

void Taskbar_HookShow(bool on) {
    if (s_tbShowHook) { UnhookWinEvent(s_tbShowHook); s_tbShowHook = nullptr; }
    if (!on) return;
    HWND tb = ExplorerTray();
    if (!tb) return;
    DWORD pid = 0; GetWindowThreadProcessId(tb, &pid);
    s_tbShowHook = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW, nullptr, TaskbarShowProc, pid, 0, WINEVENT_OUTOFCONTEXT);
}

// Chamado em toda troca de janela em primeiro plano: mantém a barra do Windows oculta.
void Taskbar_CheckHidden(HWND fg) {
    if (!s_tbHidden) return;
    if (fg && IsShellUi(fg)) return; // menu Iniciar/flyouts do sistema abertos
    ForEachTaskbar([](HWND h) { if (IsWindowVisible(h)) ShowWindow(h, SW_HIDE); });
}

// ================================================================== modo de energia (sobreposições do plano Equilibrado)
static const GUID kPowerModes[3] = {
    { 0x961cc777, 0x2547, 0x4f9d, { 0x81, 0x74, 0x7d, 0x86, 0x18, 0x1b, 0x8a, 0x7a } }, // melhor eficiência
    { 0x00000000, 0x0000, 0x0000, { 0, 0, 0, 0, 0, 0, 0, 0 } },                          // equilibrado
    { 0xded574b5, 0x45a0, 0x4f42, { 0x87, 0x37, 0x46, 0x34, 0x5c, 0x09, 0xc2, 0x38 } }, // melhor desempenho
};
typedef DWORD(WINAPI* PGetOverlay)(GUID*);
typedef DWORD(WINAPI* PSetOverlay)(GUID);
static HMODULE PowrProf() { static HMODULE m = LoadLibraryExW(L"powrprof.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32); return m; }

int PowerMode_Get() {
    auto fn = (PGetOverlay)(void*)GetProcAddress(PowrProf(), "PowerGetEffectiveOverlayScheme");
    if (!fn) return -1;
    GUID g{};
    if (fn(&g) != ERROR_SUCCESS) return -1;
    for (int i = 0; i < 3; ++i) if (IsEqualGUID(g, kPowerModes[i])) return i;
    return 1;
}
void PowerMode_Set(int m) {
    auto fn = (PSetOverlay)(void*)GetProcAddress(PowrProf(), "PowerSetActiveOverlayScheme");
    if (!fn || m < 0 || m > 2) return;
    fn(kPowerModes[m]);
}
