// Wi-Fi (lista, conectar, desconectar), rádios Wi-Fi/Bluetooth (WinRT Windows.Devices.Radios via vtable)
// e dispositivos Bluetooth pareados. Operações lentas rodam na thread de trabalho.
#include "app.h"
#include <wlanapi.h>
#include <bluetoothapis.h>

// ================================================================== Wi-Fi
static GUID s_ifGuid{};
static bool s_hasIf = false;

static std::wstring Utf8(const char* s, int n) {
    int w = MultiByteToWideChar(CP_UTF8, 0, s, n, nullptr, 0);
    std::wstring r(w, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, n, &r[0], w);
    return r;
}

static bool FirstInterface(GUID& g) {
    HANDLE h = Wlan_Handle();
    if (!h) return false;
    PWLAN_INTERFACE_INFO_LIST list = nullptr;
    if (WlanEnumInterfaces(h, nullptr, &list) != ERROR_SUCCESS || !list) return false;
    bool ok = list->dwNumberOfItems > 0;
    if (ok) g = list->InterfaceInfo[0].InterfaceGuid;
    WlanFreeMemory(list);
    return ok;
}

DWORD Wifi_List(std::vector<WifiNet>& out) {
    out.clear();
    HANDLE h = Wlan_Handle();
    if (!h) return ERROR_NOT_SUPPORTED;
    if (!FirstInterface(s_ifGuid)) return ERROR_NOT_FOUND;
    s_hasIf = true;
    PWLAN_AVAILABLE_NETWORK_LIST nl = nullptr;
    DWORD r = WlanGetAvailableNetworkList(h, &s_ifGuid, 0, nullptr, &nl);
    if (r != ERROR_SUCCESS || !nl) return r ? r : ERROR_NOT_FOUND;
    for (DWORD i = 0; i < nl->dwNumberOfItems; ++i) {
        auto& a = nl->Network[i];
        if (a.dot11Ssid.uSSIDLength == 0) continue; // rede oculta
        WifiNet n;
        n.ssid = Utf8((const char*)a.dot11Ssid.ucSSID, (int)a.dot11Ssid.uSSIDLength);
        n.quality = (int)a.wlanSignalQuality;
        n.secured = a.bSecurityEnabled != FALSE;
        n.connected = (a.dwFlags & 0x1 /*CONNECTED*/) != 0;
        n.known = (a.dwFlags & 0x2 /*HAS_PROFILE*/) != 0;
        n.profile = a.strProfileName;
        n.auth = (int)a.dot11DefaultAuthAlgorithm;
        n.cipher = (int)a.dot11DefaultCipherAlgorithm;
        auto it = std::find_if(out.begin(), out.end(), [&](const WifiNet& x) { return x.ssid == n.ssid; });
        if (it == out.end()) out.push_back(n);
        else {
            it->quality = std::max(it->quality, n.quality);
            it->connected |= n.connected;
            if (n.known && it->profile.empty()) { it->known = true; it->profile = n.profile; }
        }
    }
    WlanFreeMemory(nl);
    std::sort(out.begin(), out.end(), [](const WifiNet& a, const WifiNet& b) {
        if (a.connected != b.connected) return a.connected;
        if (a.known != b.known) return a.known;
        return a.quality > b.quality;
    });
    return ERROR_SUCCESS;
}

void Wifi_Scan() {
    HANDLE h = Wlan_Handle();
    GUID g;
    if (h && FirstInterface(g)) WlanScan(h, &g, nullptr, nullptr, nullptr);
}

static std::wstring XmlEsc(const std::wstring& s) {
    std::wstring r;
    for (wchar_t c : s) {
        switch (c) {
        case L'&': r += L"&amp;"; break; case L'<': r += L"&lt;"; break; case L'>': r += L"&gt;"; break;
        case L'"': r += L"&quot;"; break; case L'\'': r += L"&apos;"; break; default: r += c;
        }
    }
    return r;
}

bool Wifi_Connect(const WifiNet& n, const std::wstring& password) {
    HANDLE h = Wlan_Handle();
    if (!h || !FirstInterface(s_ifGuid)) return false;
    std::wstring profile = n.profile;
    if (profile.empty()) {
        // cria um perfil para a rede (como o Windows faz ao conectar pela primeira vez)
        int u8 = WideCharToMultiByte(CP_UTF8, 0, n.ssid.c_str(), (int)n.ssid.size(), nullptr, 0, nullptr, nullptr);
        std::string raw(u8, '\0');
        WideCharToMultiByte(CP_UTF8, 0, n.ssid.c_str(), (int)n.ssid.size(), &raw[0], u8, nullptr, nullptr);
        std::wstring hex;
        for (unsigned char c : raw) { wchar_t b[3]; swprintf(b, 3, L"%02X", c); hex += b; }
        std::wstring auth, enc;
        switch (n.auth) {
        case 1: auth = L"open"; enc = L"none"; break;
        case 4: auth = L"WPAPSK"; break;
        case 7: auth = L"WPA2PSK"; break;
        case 9: auth = L"WPA3SAE"; break;
        default:
            if (!n.secured) { auth = L"open"; enc = L"none"; }
            else return false; // corporativas (802.1X): use as configurações do Windows
        }
        if (enc.empty()) enc = (n.cipher == 2) ? L"TKIP" : L"AES";
        std::wstring xml =
            L"<?xml version=\"1.0\"?>\n<WLANProfile xmlns=\"http://www.microsoft.com/networking/WLAN/profile/v1\">"
            L"<name>" + XmlEsc(n.ssid) + L"</name>"
            L"<SSIDConfig><SSID><hex>" + hex + L"</hex><name>" + XmlEsc(n.ssid) + L"</name></SSID></SSIDConfig>"
            L"<connectionType>ESS</connectionType><connectionMode>auto</connectionMode>"
            L"<MSM><security><authEncryption><authentication>" + auth + L"</authentication><encryption>" + enc +
            L"</encryption><useOneX>false</useOneX></authEncryption>";
        if (auth != L"open")
            xml += L"<sharedKey><keyType>passPhrase</keyType><protected>false</protected><keyMaterial>" + XmlEsc(password) + L"</keyMaterial></sharedKey>";
        xml += L"</security></MSM></WLANProfile>";
        DWORD reason = 0;
        if (WlanSetProfile(h, &s_ifGuid, 0, xml.c_str(), nullptr, TRUE, nullptr, &reason) != ERROR_SUCCESS) return false;
        profile = n.ssid;
    }
    WLAN_CONNECTION_PARAMETERS cp{};
    cp.wlanConnectionMode = wlan_connection_mode_profile;
    cp.strProfile = profile.c_str();
    cp.dot11BssType = dot11_BSS_type_infrastructure;
    return WlanConnect(h, &s_ifGuid, &cp, nullptr) == ERROR_SUCCESS;
}

void Wifi_Disconnect() {
    HANDLE h = Wlan_Handle();
    if (h && FirstInterface(s_ifGuid)) WlanDisconnect(h, &s_ifGuid, nullptr);
}

std::vector<std::wstring> Wifi_Profiles() {
    std::vector<std::wstring> out;
    HANDLE h = Wlan_Handle();
    if (!h || !FirstInterface(s_ifGuid)) return out;
    PWLAN_PROFILE_INFO_LIST pl = nullptr;
    if (WlanGetProfileList(h, &s_ifGuid, nullptr, &pl) == ERROR_SUCCESS && pl) {
        for (DWORD i = 0; i < pl->dwNumberOfItems; ++i) out.push_back(pl->ProfileInfo[i].strProfileName);
        WlanFreeMemory(pl);
    }
    return out;
}

// ================================================================== permissão de Localização (Windows 11 24H2+ exige para listar redes)
static const wchar_t* kLoc = L"Software\\Microsoft\\Windows\\CurrentVersion\\CapabilityAccessManager\\ConsentStore\\location";

static std::wstring RegStr(HKEY root, const std::wstring& key, const wchar_t* name) {
    wchar_t buf[64] = {}; DWORD sz = sizeof(buf);
    if (RegGetValueW(root, key.c_str(), name, RRF_RT_REG_SZ, nullptr, buf, &sz) == ERROR_SUCCESS) return buf;
    return L"";
}

int Location_State() {
    if (RegStr(HKEY_LOCAL_MACHINE, kLoc, L"Value") == L"Deny") return 0;
    if (RegStr(HKEY_CURRENT_USER, kLoc, L"Value") == L"Deny") return 1;
    if (RegStr(HKEY_CURRENT_USER, std::wstring(kLoc) + L"\\NonPackaged", L"Value") == L"Deny") return 1;
    return 2;
}

bool Location_AllowDesktop() {
    const wchar_t* allow = L"Allow";
    DWORD sz = (DWORD)((wcslen(allow) + 1) * sizeof(wchar_t));
    RegSetKeyValueW(HKEY_CURRENT_USER, kLoc, L"Value", REG_SZ, allow, sz);
    RegSetKeyValueW(HKEY_CURRENT_USER, (std::wstring(kLoc) + L"\\NonPackaged").c_str(), L"Value", REG_SZ, allow, sz);
    return RegStr(HKEY_LOCAL_MACHINE, kLoc, L"Value") != L"Deny";
}

// ================================================================== rádios (Windows.Devices.Radios, ABI WinRT sem cabeçalhos)
namespace {
typedef struct HSTRING__* HSTR;
typedef HRESULT(WINAPI* RoGetActivationFactoryFn)(HSTR, REFIID, void**);
typedef HRESULT(WINAPI* WindowsCreateStringFn)(PCWSTR, UINT32, HSTR*);
typedef HRESULT(WINAPI* WindowsDeleteStringFn)(HSTR);

const GUID IID_IRadioStatics = { 0x5FB6A12E, 0x67CB, 0x46AE, { 0xAA, 0xE9, 0x65, 0x91, 0x9F, 0x86, 0xEF, 0xF4 } };
const GUID IID_IAsyncInfo_ = { 0x00000036, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };

template <typename... A> HRESULT VCall(void* obj, int slot, A... a) {
    typedef HRESULT(STDMETHODCALLTYPE * F)(void*, A...);
    return ((F)((*(void***)obj)[slot]))(obj, a...);
}
void VRel(void* o) { if (o) ((IUnknown*)o)->Release(); }

bool Await(void* op, int timeoutMs) {
    IUnknown* info = nullptr;
    if (FAILED(((IUnknown*)op)->QueryInterface(IID_IAsyncInfo_, (void**)&info)) || !info) return false;
    int st = 0;
    for (int t = 0; t < timeoutMs; t += 10) { VCall(info, 7, &st); if (st != 0) break; Sleep(10); }
    info->Release();
    return st == 1;
}

void* Statics() {
    static HMODULE cb = LoadLibraryExW(L"combase.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!cb) return nullptr;
    auto getAf = (RoGetActivationFactoryFn)(void*)GetProcAddress(cb, "RoGetActivationFactory");
    auto mk = (WindowsCreateStringFn)(void*)GetProcAddress(cb, "WindowsCreateString");
    auto del = (WindowsDeleteStringFn)(void*)GetProcAddress(cb, "WindowsDeleteString");
    if (!getAf || !mk || !del) return nullptr;
    const wchar_t* name = L"Windows.Devices.Radios.Radio";
    HSTR hs = nullptr;
    if (FAILED(mk(name, (UINT32)wcslen(name), &hs))) return nullptr;
    void* f = nullptr;
    getAf(hs, IID_IRadioStatics, &f);
    del(hs);
    return f;
}

std::vector<void*> Radios(void* statics) {
    std::vector<void*> out;
    void* op = nullptr;
    if (FAILED(VCall(statics, 6, &op)) || !op) return out;          // GetRadiosAsync
    if (Await(op, 4000)) {
        void* vec = nullptr;
        VCall(op, 8, &vec);                                              // GetResults
        if (vec) {
            UINT n = 0; VCall(vec, 7, &n);                               // get_Size
            for (UINT i = 0; i < n; ++i) { void* r = nullptr; VCall(vec, 6, i, &r); if (r) out.push_back(r); } // GetAt
            VRel(vec);
        }
    }
    VRel(op);
    return out;
}

int s_wifiState = -1, s_btState = -1;

void ReadStates(int& wifi, int& bt) {
    wifi = bt = -1;
    void* st = Statics();
    if (!st) return;
    for (void* r : Radios(st)) {
        int kind = 0, state = 0;
        VCall(r, 11, &kind);   // get_Kind
        VCall(r, 9, &state);   // get_State: 1 ligado, 2 desligado, 3 desativado
        int v = state == 1 ? 1 : (state == 2 || state == 3) ? 0 : -1;
        if (kind == RK_WIFI && wifi != 1) wifi = v;
        if (kind == RK_BT && bt != 1) bt = v;
        VRel(r);
    }
    VRel(st);
}
} // namespace

int Radio_State(int kind) { return kind == RK_WIFI ? s_wifiState : s_btState; }

void Radio_Refresh(std::function<void()> done) {
    RunAsync([done]() {
        int w, b; ReadStates(w, b);
        PostUi([w, b, done]() { s_wifiState = w; s_btState = b; if (done) done(); });
    });
}

void Radio_Set(int kind, bool on, std::function<void()> done) {
    // otimista: a interface reflete a mudança na hora
    if (kind == RK_WIFI) s_wifiState = on ? 1 : 0; else s_btState = on ? 1 : 0;
    RunAsync([kind, on, done]() {
        void* st = Statics();
        if (st) {
            void* acc = nullptr;
            if (SUCCEEDED(VCall(st, 9, &acc)) && acc) { Await(acc, 4000); VRel(acc); } // RequestAccessAsync
            for (void* r : Radios(st)) {
                int k = 0; VCall(r, 11, &k);
                if (k == kind) {
                    void* op = nullptr;
                    if (SUCCEEDED(VCall(r, 6, on ? 1 : 2, &op)) && op) { Await(op, 5000); VRel(op); } // SetStateAsync
                }
                VRel(r);
            }
            VRel(st);
        }
        int w, b; ReadStates(w, b);
        PostUi([w, b, done]() { s_wifiState = w; s_btState = b; if (done) done(); });
    });
}

// ================================================================== Bluetooth: dispositivos pareados
void Bt_Devices(std::function<void(std::vector<BtDev>)> done) {
    RunAsync([done]() {
        std::vector<BtDev> out;
        HMODULE m = LoadLibraryExW(L"BluetoothApis.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!m) m = LoadLibraryExW(L"bthprops.cpl", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        typedef HBLUETOOTH_DEVICE_FIND(WINAPI * FF)(const BLUETOOTH_DEVICE_SEARCH_PARAMS*, BLUETOOTH_DEVICE_INFO*);
        typedef BOOL(WINAPI * FN)(HBLUETOOTH_DEVICE_FIND, BLUETOOTH_DEVICE_INFO*);
        typedef BOOL(WINAPI * FC)(HBLUETOOTH_DEVICE_FIND);
        auto ff = m ? (FF)(void*)GetProcAddress(m, "BluetoothFindFirstDevice") : nullptr;
        auto fn = m ? (FN)(void*)GetProcAddress(m, "BluetoothFindNextDevice") : nullptr;
        auto fc = m ? (FC)(void*)GetProcAddress(m, "BluetoothFindDeviceClose") : nullptr;
        if (ff && fn && fc) {
            BLUETOOTH_DEVICE_SEARCH_PARAMS sp{ sizeof(sp) };
            sp.fReturnAuthenticated = TRUE; sp.fReturnRemembered = TRUE; sp.fReturnConnected = TRUE;
            sp.fReturnUnknown = FALSE; sp.fIssueInquiry = FALSE; sp.cTimeoutMultiplier = 0;
            BLUETOOTH_DEVICE_INFO di{ sizeof(di) };
            HBLUETOOTH_DEVICE_FIND f = ff(&sp, &di);
            if (f) {
                do {
                    std::wstring name = di.szName;
                    if (!name.empty() && std::none_of(out.begin(), out.end(), [&](const BtDev& d) { return d.name == name; }))
                        out.push_back({ name, di.fConnected != FALSE, (int)((di.ulClassofDevice >> 8) & 0x1F) });
                    di = BLUETOOTH_DEVICE_INFO{ sizeof(di) };
                } while (fn(f, &di));
                fc(f);
            }
        }
        std::sort(out.begin(), out.end(), [](const BtDev& a, const BtDev& b) { return a.connected > b.connected; });
        PostUi([out, done]() { if (done) done(out); });
    });
}
