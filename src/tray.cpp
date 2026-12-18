// Host próprio da área de notificação.
// Os apps chamam Shell_NotifyIcon, que procura a janela "Shell_TrayWnd" e envia WM_COPYDATA.
// Criamos a nossa "Shell_TrayWnd" acima da do Explorer: recebemos os ícones, desenhamos na barra
// e repassamos tudo ao Explorer (que continua com o estado correto e mostra as notificações).
// Perguntas sobre a posição da barra de tarefas (GetWindowRect da "Shell_TrayWnd", ABM_GETTASKBARPOS,
// Shell_NotifyIconGetRect) são respondidas com a NOSSA barra no topo: assim os menus e janelas que os apps
// abrem a partir da bandeja aparecem embaixo da barra, e não na borda inferior onde ficava a do Windows.
#include "app.h"

namespace {
struct NID32 { // formato "32 bits" que o shell32 envia (handles como DWORD)
    DWORD cbSize; DWORD hWnd; UINT uID; UINT uFlags; UINT uCallbackMessage; DWORD hIcon;
    WCHAR szTip[128]; DWORD dwState; DWORD dwStateMask; WCHAR szInfo[256]; UINT uVersion;
    WCHAR szInfoTitle[64]; DWORD dwInfoFlags; GUID guidItem; DWORD hBalloonIcon;
};
struct TRAYDATA { DWORD dwSignature; DWORD dwMessage; NID32 nid; };
struct APPBARDATA3264 { DWORD cbSize; DWORD hWnd; UINT uCallbackMessage; UINT uEdge; RECT rc; DWORD64 lParam; };
struct TRAYAPPBARDATA { APPBARDATA3264 abd; DWORD dwMessage; DWORD hSharedMemory; DWORD dwProcessId; };
struct ICONIDENT { DWORD dwMagic; DWORD dwMessage; DWORD cbSize; DWORD dwPadding; DWORD64 hWnd; UINT uID; GUID guidItem; };
const DWORD kMagic = 0x34753423;

HWND s_tray = nullptr, s_notify = nullptr;
std::vector<TrayIcon*> s_icons;
// Itens removidos ficam guardados alguns segundos antes de liberar a memória: um menu aberto
// ou a barra podem ainda ter o ponteiro/bitmap (liberar na hora derrubava o MacBar).
std::vector<TrayIcon*> s_grave;
std::vector<std::pair<G::Bitmap*, ULONGLONG>> s_oldBmps;
RECT s_barRc{}, s_areaRc{};
ULONGLONG s_broadcastAt = 0;
int s_bmpSize = 0;

HWND H32(DWORD v) { return (HWND)(LONG_PTR)(LONG)v; }

TrayIcon* Find(const NID32& n) {
    bool g = (n.uFlags & NIF_GUID) != 0;
    for (auto ic : s_icons) {
        if (g && ic->hasGuid && IsEqualGUID(ic->guid, n.guidItem)) return ic;
        if (!g && ic->hwnd == H32(n.hWnd) && ic->uid == n.uID) return ic;
    }
    return nullptr;
}

void RetireBmp(G::Bitmap*& b) {
    if (b) s_oldBmps.push_back({ b, GetTickCount64() });
    b = nullptr;
}

void Remove(TrayIcon* ic) {
    s_icons.erase(std::remove(s_icons.begin(), s_icons.end(), ic), s_icons.end());
    if (ic->hicon && ic->ownsIcon) DestroyIcon(ic->hicon);
    ic->hicon = nullptr; ic->ownsIcon = false;
    ic->dead = true; ic->deadAt = GetTickCount64();
    s_grave.push_back(ic); // o bitmap continua com ele até a liberação
}

void FreeIcon(TrayIcon* ic) { delete ic->bmp; delete ic; }

// Libera o que foi removido há mais de alguns segundos, nunca com um menu aberto.
void Sweep(bool all) {
    if (!all && Menu::IsOpen()) return;
    ULONGLONG now = GetTickCount64();
    for (size_t i = 0; i < s_grave.size();) {
        if (all || now - s_grave[i]->deadAt > 5000) { FreeIcon(s_grave[i]); s_grave.erase(s_grave.begin() + i); }
        else ++i;
    }
    for (size_t i = 0; i < s_oldBmps.size();) {
        if (all || now - s_oldBmps[i].second > 5000) { delete s_oldBmps[i].first; s_oldBmps.erase(s_oldBmps.begin() + i); }
        else ++i;
    }
}

void Fill(TrayIcon* ic, const NID32& n, DWORD avail) {
    ic->hwnd = H32(n.hWnd);
    ic->uid = n.uID;
    if (n.uFlags & NIF_GUID) { ic->guid = n.guidItem; ic->hasGuid = true; }
    if (n.uFlags & NIF_MESSAGE) ic->cbMsg = n.uCallbackMessage;
    if (n.uFlags & NIF_ICON) {
        if (ic->hicon && ic->ownsIcon) DestroyIcon(ic->hicon);
        HICON src = (HICON)(LONG_PTR)(LONG)n.hIcon;
        HICON copy = src ? CopyIcon(src) : nullptr;
        ic->hicon = copy ? copy : src; // se a cópia falhar, usa o handle do app enquanto ele existir
        ic->ownsIcon = copy != nullptr;
        RetireBmp(ic->bmp); // pode estar na tela num menu aberto

    }
    if ((n.uFlags & NIF_TIP) && avail >= offsetof(NID32, dwState)) {
        WCHAR tip[129]; memcpy(tip, n.szTip, sizeof(n.szTip)); tip[128] = 0;
        ic->tip = tip;
    }
    if ((n.uFlags & NIF_STATE) && avail >= offsetof(NID32, szInfo)) {
        if (n.dwStateMask & NIS_HIDDEN) ic->hidden = (n.dwState & NIS_HIDDEN) != 0;
    }
    DWORD pid = 0; GetWindowThreadProcessId(ic->hwnd, &pid);
    if (pid != ic->pid || ic->exe.empty()) {
        ic->pid = pid;
        ic->exe.clear();
        if (HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
            wchar_t buf[1024]; DWORD n = 1024;
            if (QueryFullProcessImageNameW(hp, 0, buf, &n)) ic->exe = FileNameLower(std::wstring(buf, n));
            CloseHandle(hp);
        }
    }
}

// Windows 11 guarda em "Control Panel\NotifyIconSettings" quais ícones ficam visíveis (IsPromoted) ou ocultos.
// Usamos a mesma escolha: os visíveis vão direto na barra, os demais no menu de ícones ocultos.
std::map<std::wstring, int> s_promoted;
bool s_promotedDirty = true;

void LoadPromoted() {
    s_promoted.clear();
    HKEY root;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Control Panel\\NotifyIconSettings", 0, KEY_READ, &root) != ERROR_SUCCESS) return;
    wchar_t name[128];
    for (DWORD i = 0;; ++i) {
        DWORD nl = 128;
        if (RegEnumKeyExW(root, i, name, &nl, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        wchar_t path[1024] = {}; DWORD ps = sizeof(path);
        DWORD prom = 0, ds = sizeof(prom);
        if (RegGetValueW(root, name, L"ExecutablePath", RRF_RT_REG_SZ, nullptr, path, &ps) != ERROR_SUCCESS) continue;
        bool has = RegGetValueW(root, name, L"IsPromoted", RRF_RT_REG_DWORD, nullptr, &prom, &ds) == ERROR_SUCCESS;
        std::wstring exe = FileNameLower(path);
        int v = has ? (prom ? 1 : 0) : 0;
        auto it = s_promoted.find(exe);
        if (it == s_promoted.end() || v > it->second) s_promoted[exe] = v;
    }
    RegCloseKey(root);
}

BOOL HandleNotify(DWORD msg, const NID32& n, DWORD avail) {
    TrayIcon* ic = Find(n);
    BOOL r = TRUE;
    switch (msg) {
    case NIM_ADD:
        if (!ic) { ic = new TrayIcon(); s_icons.push_back(ic); }
        Fill(ic, n, avail);
        break;
    case NIM_MODIFY:
        if (!ic) { r = FALSE; break; }
        Fill(ic, n, avail);
        break;
    case NIM_DELETE:
        if (ic) Remove(ic); else r = FALSE;
        break;
    case NIM_SETVERSION:
        if (ic && avail >= offsetof(NID32, szInfoTitle)) ic->version = n.uVersion;
        r = n.uVersion <= 4;
        break;
    default: break;
    }
    s_promotedDirty = true;
    if (g_bar && g_bar->hwnd) PostMessageW(g_bar->hwnd, WM_APP_TRAY, 0, 0);
    return r;
}

LRESULT Forward(UINT m, WPARAM wp, LPARAM lp) {
    HWND ex = ExplorerTray();
    if (!ex) return 0;
    if (!InSendMessage()) { if (m != WM_COPYDATA) PostMessageW(ex, m, wp, lp); return 0; }
    DWORD_PTR r = 0;
    SendMessageTimeoutW(ex, m, wp, lp, SMTO_ABORTIFHUNG, 1500, &r);
    return (LRESULT)r;
}

// ABM_GETTASKBARPOS: o Explorer escreve a posição da barra dele (embaixo, escondida) na memória
// compartilhada do app que perguntou; trocamos pela nossa barra no topo.
void PatchTaskbarPos(DWORD hShared, DWORD pid) {
    typedef void*(WINAPI * LockFn)(HANDLE, DWORD);
    typedef BOOL(WINAPI * UnlockFn)(void*);
    static HMODULE shl = LoadLibraryExW(L"shlwapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    static LockFn lock = shl ? (LockFn)(void*)GetProcAddress(shl, "SHLockShared") : nullptr;
    static UnlockFn unlock = shl ? (UnlockFn)(void*)GetProcAddress(shl, "SHUnlockShared") : nullptr;
    if (shl && !lock) lock = (LockFn)(void*)GetProcAddress(shl, MAKEINTRESOURCEA(8));
    if (shl && !unlock) unlock = (UnlockFn)(void*)GetProcAddress(shl, MAKEINTRESOURCEA(9));
    if (!lock || !unlock) return;
    auto d = (APPBARDATA3264*)lock((HANDLE)(ULONG_PTR)hShared, pid);
    if (!d) return;
    d->uEdge = ABE_TOP;
    d->rc = s_barRc;
    unlock(d);
}

LRESULT CALLBACK TrayProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_COPYDATA && lp) {
        auto cds = (COPYDATASTRUCT*)lp;
        if (cds->dwData == 1 && cds->lpData && cds->cbData >= 8 + offsetof(NID32, szTip)) {
            auto d = (TRAYDATA*)cds->lpData;
            if (d->dwSignature == kMagic || d->dwMessage <= NIM_SETVERSION) {
                NID32 n{}; memcpy(&n, &d->nid, std::min<size_t>(sizeof(n), cds->cbData - 8));
                BOOL r = HandleNotify(d->dwMessage, n, cds->cbData - 8);
                Forward(m, wp, lp); // Explorer mantém o estado e exibe as notificações
                return r;
            }
        }
        if (cds->dwData == 3 && cds->lpData && cds->cbData >= sizeof(ICONIDENT)) { // Shell_NotifyIconGetRect
            auto id = (ICONIDENT*)cds->lpData;
            if (id->dwMagic == kMagic) {
                for (auto ic : s_icons) {
                    bool match = (ic->hasGuid && IsEqualGUID(ic->guid, id->guidItem)) ||
                                 (ic->hwnd == (HWND)(ULONG_PTR)id->hWnd && ic->uid == id->uID);
                    if (!match) continue;
                    // ícone na barra: a posição dele; ícone oculto: a área da bandeja (nunca a barra do Windows)
                    RECT r = ic->rc.right > ic->rc.left ? ic->rc : s_areaRc;
                    if (r.right <= r.left) break;
                    if (id->dwMessage == 1) return MAKELONG(r.left, r.top);
                    if (id->dwMessage == 2) return MAKELONG(r.right, r.bottom);
                }
            }
        }
        if (cds->dwData == 0 && cds->lpData && cds->cbData >= sizeof(APPBARDATA3264) + 12) {
            auto ab = (TRAYAPPBARDATA*)cds->lpData;
            if (ab->dwMessage == ABM_GETTASKBARPOS && ab->hSharedMemory && s_barRc.right > s_barRc.left) {
                LRESULT r = Forward(m, wp, lp);
                PatchTaskbarPos(ab->hSharedMemory, ab->dwProcessId);
                return r ? r : TRUE;
            }
        }
        return Forward(m, wp, lp); // AppBars (dwData 0) e o resto continuam com o Explorer
    }
    if ((m >= WM_USER && m < 0xC000) || m == WM_COMMAND) return Forward(m, wp, lp); // mensagens registradas (ex.: TaskbarCreated) não são repassadas
    return DefWindowProcW(h, m, wp, lp);
}
} // namespace

bool Tray_IsOurs(HWND h) { return h && h == s_tray; }
bool Tray_IgnoreTaskbarCreated() { return GetTickCount64() - s_broadcastAt < 6000; }

static void Broadcast() {
    static UINT msg = RegisterWindowMessageW(L"TaskbarCreated");
    s_broadcastAt = GetTickCount64();
    PostMessageW(HWND_BROADCAST, msg, 0, 0); // os apps reenviam seus ícones (agora para nós)
}

void Tray_Init() {
    if (s_tray) return;
    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = TrayProc; wc.hInstance = g_hInst; wc.lpszClassName = L"Shell_TrayWnd";
    RegisterClassExW(&wc);
    // a janela fica invisível, mas o retângulo dela é o da nossa barra: há apps que posicionam os menus
    // com GetWindowRect("Shell_TrayWnd") / da filha "TrayNotifyWnd"
    RECT r = s_barRc;
    if (r.right <= r.left && g_bar) r = RECT{ g_bar->x, g_bar->y, g_bar->x + g_bar->w, g_bar->y + g_bar->h };
    s_tray = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, wc.lpszClassName, L"", WS_POPUP,
                             r.left, r.top, r.right - r.left, r.bottom - r.top, nullptr, nullptr, g_hInst, nullptr);
    WNDCLASSEXW wn{ sizeof(wn) };
    wn.lpfnWndProc = DefWindowProcW; wn.hInstance = g_hInst; wn.lpszClassName = L"TrayNotifyWnd";
    RegisterClassExW(&wn);
    s_notify = CreateWindowExW(0, wn.lpszClassName, L"", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, s_tray, nullptr, g_hInst, nullptr);
    if (s_areaRc.right > s_areaRc.left) { RECT b = s_barRc, a = s_areaRc; s_barRc = RECT{}; Tray_SetGeometry(b, a); }
    ChangeWindowMessageFilterEx(s_tray, WM_COPYDATA, MSGFLT_ALLOW, nullptr);
    SetWindowPos(s_tray, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    RunLater(300, [] { Broadcast(); });
}

void Tray_Rebroadcast() { if (s_tray) { Tray_Maintain(); Broadcast(); } }
void Tray_RefreshPromoted() { s_promotedDirty = true; }

void Tray_Shutdown() {
    if (s_tray) { DestroyWindow(s_tray); s_tray = s_notify = nullptr; }
    while (!s_icons.empty()) Remove(s_icons.back());
    if (!Menu::IsOpen()) Sweep(true); // com um menu aberto, a limpeza fica para depois
}

void Tray_SetGeometry(const RECT& bar, const RECT& area) {
    static RECT applied{};
    bool same = EqualRect(&bar, &s_barRc) && EqualRect(&area, &s_areaRc) && EqualRect(&area, &applied);
    s_barRc = bar; s_areaRc = area;
    if (!s_tray || same) return; // chamado a cada desenho da barra: só mexe nas janelas quando algo mudou
    applied = area;
    RECT cur; GetWindowRect(s_tray, &cur);
    if (!EqualRect(&cur, &bar))
        SetWindowPos(s_tray, nullptr, bar.left, bar.top, bar.right - bar.left, bar.bottom - bar.top, SWP_NOZORDER | SWP_NOACTIVATE);
    if (s_notify)
        SetWindowPos(s_notify, nullptr, area.left - bar.left, area.top - bar.top, area.right - area.left, area.bottom - area.top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
}

bool Tray_Maintain() {
    if (!s_tray) return false;
    // a nossa janela precisa continuar sendo a primeira "Shell_TrayWnd" encontrada pelos apps
    bool lost = FindWindowW(L"Shell_TrayWnd", nullptr) != s_tray;
    if (lost) {
        SetWindowPos(s_tray, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        // atualizações que foram para o Explorer nesse intervalo: pede aos apps que reenviem (no máximo a cada 20 s)
        if (GetTickCount64() - s_broadcastAt > 20000) RunLater(300, [] { Broadcast(); });
    }
    bool changed = false;
    for (size_t i = 0; i < s_icons.size();) {
        if (!IsWindow(s_icons[i]->hwnd)) { Remove(s_icons[i]); changed = true; } // app fechou sem remover o ícone
        else ++i;
    }
    if (changed && g_bar) PostMessageW(g_bar->hwnd, WM_APP_TRAY, 0, 0);
    return lost;
}

std::vector<TrayIcon*> Tray_Visible() {
    std::vector<TrayIcon*> v;
    int size = S(16);
    Sweep(false);
    if (size != s_bmpSize) { for (auto ic : s_icons) RetireBmp(ic->bmp); s_bmpSize = size; }
    if (s_promotedDirty) { LoadPromoted(); s_promotedDirty = false; }
    for (auto ic : s_icons) {
        if (ic->hidden || !ic->hicon) continue;
        auto pr = s_promoted.find(ic->exe);
        ic->promoted = (pr == s_promoted.end() || ic->exe.empty()) ? -1 : pr->second;
        if (!ic->bmp) ic->bmp = IconToBitmap(ic->hicon, size);
        if (ic->bmp) v.push_back(ic);
    }
    return v;
}

void Tray_Click(TrayIcon* ic, bool right, POINT anchor) {
    if (!ic || ic->dead || !IsWindow(ic->hwnd)) return;
    AllowSetForegroundWindow(ic->pid); // o app precisa ir para frente para abrir o próprio menu
    auto send = [&](UINT msg) {
        WPARAM w; LPARAM l;
        if (ic->version >= 4) { w = MAKEWPARAM(anchor.x, anchor.y); l = MAKELPARAM(msg, ic->uid); }
        else { w = ic->uid; l = msg; }
        PostMessageW(ic->hwnd, ic->cbMsg, w, l); // postada: GetMessagePos() do app = ponteiro de agora (onde o usuário clicou)
    };
    if (!ic->cbMsg) return;
    send(right ? WM_RBUTTONDOWN : WM_LBUTTONDOWN);
    send(right ? WM_RBUTTONUP : WM_LBUTTONUP);
    if (ic->version >= 3) send(right ? WM_CONTEXTMENU : NIN_SELECT);
}
