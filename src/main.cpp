// Ponto de entrada: inicialização, hooks de eventos, appbars, tela cheia, encerramento limpo.
#include "app.h"
#include <shellscalingapi.h>

#ifdef _MSC_VER
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "uuid.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "version.lib")
#pragma comment(lib, "wlanapi.lib")
#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "wbemuuid.lib")
#pragma comment(lib, "dxva2.lib")
#pragma comment(lib, "powrprof.lib")
#pragma comment(lib, "propsys.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "advapi32.lib")
#endif

HINSTANCE g_hInst = nullptr;
float g_scale = 1.0f;
RECT g_mon{};
bool g_fullscreen = false;
DWORD g_build = 0;
MenuBar* g_bar = nullptr;
Dock* g_dock = nullptr;
std::vector<Dock*> g_docks;
std::vector<MenuBar*> g_mirrors;
ControlCenter* g_cc = nullptr;

static HWINEVENTHOOK s_fgHook = nullptr, s_cloakHook = nullptr, s_minHook = nullptr, s_moveHook = nullptr;
static ULONG_PTR s_gdiplus = 0;
static HANDLE s_mutex = nullptr;
static bool s_quitting = false;

// ------------------------------------------------------------------ métricas
static DWORD BuildNumber() {
    typedef LONG(WINAPI* RtlGetVersionFn)(OSVERSIONINFOW*);
    auto fn = (RtlGetVersionFn)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    OSVERSIONINFOW vi{ sizeof(vi) };
    if (fn && fn(&vi) == 0) return vi.dwBuildNumber;
    return 0;
}

void UpdateMetrics() {
    HMONITOR hm = MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{ sizeof(mi) }; GetMonitorInfoW(hm, &mi);
    g_mon = mi.rcMonitor;
    UINT dx = 96, dy = 96;
    typedef HRESULT(WINAPI* GDFM)(HMONITOR, int, UINT*, UINT*);
    static HMODULE shcore = LoadLibraryExW(L"shcore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    auto fn = shcore ? (GDFM)(void*)GetProcAddress(shcore, "GetDpiForMonitor") : nullptr;
    if (!fn || FAILED(fn(hm, 0 /*MDT_EFFECTIVE_DPI*/, &dx, &dy))) {
        HDC dc = GetDC(nullptr); dx = GetDeviceCaps(dc, LOGPIXELSX); ReleaseDC(nullptr, dc);
    }
    g_scale = dx / 96.0f;
    CreateFonts();
}

// ------------------------------------------------------------------ appbars
static std::map<HWND, RECT> s_abRects;

void AppBar_Set(HWND h, UINT edge, RECT rc, bool& reg) {
    APPBARDATA abd{ sizeof(abd) };
    abd.hWnd = h;
    if (!reg) {
        abd.uCallbackMessage = WM_APP_APPBAR;
        if (!SHAppBarMessage(ABM_NEW, &abd)) return;
        reg = true;
        s_abRects.erase(h);
    }
    auto it = s_abRects.find(h);
    if (it != s_abRects.end() && EqualRect(&it->second, &rc)) return;
    abd.uEdge = edge;
    abd.rc = rc;
    SHAppBarMessage(ABM_QUERYPOS, &abd);
    // mantém nossa altura fixa mesmo que o sistema ajuste a posição
    if (edge == ABE_TOP) abd.rc.bottom = abd.rc.top + (rc.bottom - rc.top);
    else abd.rc.top = abd.rc.bottom - (rc.bottom - rc.top);
    SHAppBarMessage(ABM_SETPOS, &abd);
    s_abRects[h] = rc;
}

void AppBar_Remove(HWND h, bool& reg) {
    if (!reg) return;
    APPBARDATA abd{ sizeof(abd) }; abd.hWnd = h;
    SHAppBarMessage(ABM_REMOVE, &abd);
    reg = false;
    s_abRects.erase(h);
}

// ------------------------------------------------------------------ tela cheia
// Monitor ocupado por um app em tela cheia (jogo, vídeo, apresentação) — ou nullptr.
static HMONITOR FullscreenMonitor(HWND h) {
    if (!h || IsOwnWindow(h) || IsDesktopOrShell(h)) return nullptr;
    std::wstring c = WindowClass(h);
    if (c == L"Windows.UI.Core.CoreWindow" || c == L"XamlExplorerHostIslandWindow") return nullptr;
    HMONITOR hm = MonitorFromWindow(h, MONITOR_DEFAULTTONULL);
    if (!hm) return nullptr;
    MONITORINFO mi{ sizeof(mi) }; if (!GetMonitorInfoW(hm, &mi)) return nullptr;
    RECT r; if (!GetWindowRect(h, &r)) return nullptr;
    const RECT& m = mi.rcMonitor;
    return (r.left <= m.left && r.top <= m.top && r.right >= m.right && r.bottom >= m.bottom) ? hm : nullptr;
}

// Tela cheia: a barra superior fica escondida, mas desce ao encostar o ponteiro no topo do monitor
// (e some de novo quando o ponteiro sai e nenhum menu está aberto), como no macOS.
static UINT_PTR s_barPoll = 0;
static void RevealPoll(MenuBar* mb, bool isFs, const POINT& pt) {
    if (!isFs) return;
    const RECT& r = mb->mon.rc;
    bool inMon = pt.x >= r.left && pt.x < r.right;
    bool atTop = inMon && pt.y >= r.top - 1 && pt.y <= r.top + 1;
    bool onBar = inMon && pt.y >= r.top && pt.y < r.top + mb->h + 4;
    bool vis = IsWindowVisible(mb->hwnd) != FALSE;
    if (!vis && atTop) {
        SetWindowPos(mb->hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        mb->Show(true);
    } else if (vis && !onBar && !Menu::IsOpen() && !(g_cc && g_cc->visible)) mb->Show(false);
}
static VOID CALLBACK BarPollProc(HWND, UINT, UINT_PTR, DWORD) {
    POINT pt; GetCursorPos(&pt);
    if (g_bar) RevealPoll(g_bar, g_fullscreen, pt);
    for (auto mb : g_mirrors) RevealPoll(mb, mb->fullscreen, pt);
}
static void UpdateBarPoll() {
    bool any = g_fullscreen;
    for (auto mb : g_mirrors) any = any || mb->fullscreen;
    if (any && !s_barPoll) s_barPoll = SetTimer(nullptr, 0, 100, BarPollProc);
    else if (!any && s_barPoll) { KillTimer(nullptr, s_barPoll); s_barPoll = 0; }
}

void UpdateFullscreen() {
    if (!g_bar || g_docks.empty()) return;
    HMONITOR fsMon = FullscreenMonitor(GetForegroundWindow());
    bool fs = fsMon && fsMon == g_bar->mon.h;
    if (fs != g_fullscreen) {
        g_fullscreen = fs;
        if (g_cc && fs) g_cc->Hide();
        g_bar->Show(!fs);
    }
    for (auto mb : g_mirrors) {
        bool f = fsMon && fsMon == mb->mon.h;
        if (f != mb->fullscreen) { mb->fullscreen = f; mb->Show(!f); }
    }
    for (auto d : g_docks) {
        bool f = fsMon && fsMon == d->mon.h;
        if (f != d->fullscreen) { d->fullscreen = f; d->OnFullscreenChanged(); }
    }
    UpdateBarPoll();
}

// ------------------------------------------------------------------ monitores
// Um Dock por monitor (o dos secundários aparece ao encostar o ponteiro na borda inferior, por padrão)
// e, se ativado, uma cópia da barra superior nos demais monitores.
static void CreateViews() {
    auto mons = Monitors(); // principal primeiro
    g_bar->mon = mons[0];
    g_dock = new Dock(); g_dock->primary = true; g_dock->mon = mons[0];
    g_docks.push_back(g_dock);
    g_dock->Create();
    for (size_t i = 1; i < mons.size(); ++i) {
        if (g_cfg.barMirror) {
            auto mb = new MenuBar(); mb->primary = false; mb->mon = mons[i];
            g_mirrors.push_back(mb);
            mb->Create();
        }
        if (g_cfg.dockOthers != 0) {
            auto d = new Dock(); d->primary = false; d->mon = mons[i];
            g_docks.push_back(d);
            d->Create();
        }
    }
}

static void DestroyViews() {
    if (Preview_Visible()) Preview_Hide();
    if (g_cc) g_cc->owner = g_bar;
    for (auto d : g_docks) d->Destroy();
    for (auto mb : g_mirrors) { AppBar_Remove(mb->hwnd, mb->appbar); DestroyWindow(mb->hwnd); }
    // apaga depois de destruir as janelas (callbacks pendentes ainda podem consultar as listas)
    auto docks = std::move(g_docks); auto mirrors = std::move(g_mirrors);
    g_docks.clear(); g_mirrors.clear(); g_dock = nullptr;
    for (auto d : docks) delete d;
    for (auto mb : mirrors) delete mb;
}

// ------------------------------------------------------------------ eventos do sistema
void OnForegroundChanged(HWND h) {
    if (s_quitting) return;
    Taskbar_CheckHidden(h);
    if (g_cfg.ownTray) Tray_Maintain();
    if (g_bar) g_bar->OnForeground(h);
    for (auto d : g_docks) d->ScheduleSmart();
    UpdateFullscreen();
}

static void CALLBACK WinEventProc(HWINEVENTHOOK, DWORD ev, HWND h, LONG idObject, LONG idChild, DWORD, DWORD) {
    if (ev == EVENT_SYSTEM_FOREGROUND) { OnForegroundChanged(h); return; }
    if (ev == EVENT_SYSTEM_MINIMIZESTART || ev == EVENT_SYSTEM_MINIMIZEEND || ev == EVENT_SYSTEM_MOVESIZEEND) {
        for (auto d : g_docks) d->ScheduleSmart();
        return;
    }
    if (idObject != OBJID_WINDOW || idChild != CHILDID_SELF || !h) return;
    if (ev == EVENT_OBJECT_CLOAKED || ev == EVENT_OBJECT_UNCLOAKED) {
        if (GetAncestor(h, GA_ROOT) == h) for (auto d : g_docks) { d->ScheduleRescan(200); d->ScheduleSmart(); }
    }
}

void ApplyAppearance() {
    UpdateTheme();
    g_bar->Render();
    for (auto d : g_docks) d->Render();
    if (g_cc->visible) g_cc->Render();
}

void ReloadAll() {
    if (Menu::IsOpen()) Menu::Close();
    UpdateMetrics();
    UpdateTheme();
    if (g_cc->visible) g_cc->Hide();
    // recria Docks e espelhos (monitores podem ter mudado; com/sem desfoque usa janelas diferentes; DPI muda os ícones)
    DestroyViews();
    g_fullscreen = false;
    EnableBlur(g_bar->hwnd, g_cfg.blur);
    CreateViews();
    g_bar->Layout();
    g_bar->Show(true);
    if (g_cfg.hideTaskbar) Taskbar_Hide();
}

bool ConfirmBox(const wchar_t* text) {
    return MessageBoxW(nullptr, text, APP_NAME, MB_YESNO | MB_ICONQUESTION | MB_TOPMOST | MB_SETFOREGROUND) == IDYES;
}

void AboutBox() {
    std::wstring s = L"MacBar " APP_VERSION L"\n\nBarra superior e Dock estilo macOS para Windows.\n"
                     L"Nativo (Win32 + GDI+), orientado a eventos.\n\n"
                     L"Configurações: " + ConfigPath();
    MessageBoxW(nullptr, s.c_str(), APP_NAME, MB_OK | MB_ICONINFORMATION | MB_TOPMOST | MB_SETFOREGROUND);
}

static void Cleanup() {
    if (s_quitting) return;
    s_quitting = true;
    if (s_fgHook) UnhookWinEvent(s_fgHook);
    if (s_cloakHook) UnhookWinEvent(s_cloakHook);
    if (s_minHook) UnhookWinEvent(s_minHook);
    if (s_moveHook) UnhookWinEvent(s_moveHook);
    Search_Hotkey(false);
    Tray_Shutdown();
    for (auto d : g_docks) { if (d->primary) DeregisterShellHookWindow(d->hwnd); AppBar_Remove(d->hwnd, d->appbar); }
    for (auto mb : g_mirrors) AppBar_Remove(mb->hwnd, mb->appbar);
    if (Menu::IsOpen()) Menu::Close();
    if (g_bar) AppBar_Remove(g_bar->hwnd, g_bar->appbar);
    Net_Shutdown();
    Audio_Shutdown();
    if (g_cfg.hideTaskbar || g_cfg.origTaskbarState >= 0) Taskbar_Restore();
}

void QuitApp() {
    Cleanup();
    PostQuitMessage(0);
}

static LONG WINAPI CrashHandler(EXCEPTION_POINTERS*) {
    // nunca deixe o usuário sem barra de tarefas
    Taskbar_Restore();
    return EXCEPTION_CONTINUE_SEARCH;
}

static BOOL WINAPI ConsoleHandler(DWORD) { Cleanup(); return FALSE; }

// ------------------------------------------------------------------ entrada
int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR cmd, int) {
    g_hInst = hInst;
    g_build = BuildNumber();
    std::wstring args = cmd ? cmd : L"";

    // DPI por monitor (v2) — o manifesto também declara, isto é um reforço
    typedef BOOL(WINAPI* SPDAC)(HANDLE);
    if (auto fn = (SPDAC)(void*)GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDpiAwarenessContext"))
        fn((HANDLE)-4);
    else SetProcessDPIAware();

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    LoadConfig();

    if (args.find(L"--restore") != std::wstring::npos) { // modo de recuperação
        Taskbar_Restore();
        MessageBoxW(nullptr, L"Barra de tarefas do Windows restaurada.", APP_NAME, MB_OK | MB_ICONINFORMATION);
        return 0;
    }

    s_mutex = CreateMutexW(nullptr, TRUE, L"Local\\MacBar.SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        MessageBoxW(nullptr, L"O MacBar já está em execução.\nUse o menu do logo (canto superior esquerdo) para sair ou configurar.",
                    APP_NAME, MB_OK | MB_ICONINFORMATION);
        return 0;
    }

    SetUnhandledExceptionFilter(CrashHandler);
    SetConsoleCtrlHandler(ConsoleHandler, TRUE);
    SetProcessShutdownParameters(0x3FF, 0);

    G::GdiplusStartupInput gsi;
    G::GdiplusStartup(&s_gdiplus, &gsi, nullptr);

    if (g_cfg.eco) SetEcoQoS(true);
    InitDeferred();
    UpdateMetrics();
    UpdateTheme();

    if (g_cfg.hideTaskbar) Taskbar_Hide();
    else if (g_cfg.origTaskbarState >= 0) Taskbar_Restore(); // sobra de uma execução interrompida

    g_cc = new ControlCenter(); g_cc->Create();
    g_bar = new MenuBar(); g_bar->mon = Monitors()[0]; g_bar->Create();
    CreateViews();
    g_bar->OnForeground(GetForegroundWindow());
    if (g_cfg.ownTray) Tray_Init();

    s_fgHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, WinEventProc, 0, 0,
                               WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    s_cloakHook = SetWinEventHook(EVENT_OBJECT_CLOAKED, EVENT_OBJECT_UNCLOAKED, nullptr, WinEventProc, 0, 0,
                                  WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    // eventos raros e globais usados pelo Dock inteligente (minimizar/restaurar, fim de mover/redimensionar)
    s_minHook = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND, nullptr, WinEventProc, 0, 0,
                                WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    s_moveHook = SetWinEventHook(EVENT_SYSTEM_MOVESIZEEND, EVENT_SYSTEM_MOVESIZEEND, nullptr, WinEventProc, 0, 0,
                                 WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);

    // depois de inicializar, devolve ao sistema as páginas usadas só na carga
    RunLater(4000, [] { SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1); });

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    Cleanup();
    G::GdiplusShutdown(s_gdiplus);
    CoUninitialize();
    if (s_mutex) CloseHandle(s_mutex);
    return 0;
}
