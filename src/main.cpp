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
static bool IsFullscreenWindow(HWND h) {
    if (!h || IsOwnWindow(h) || IsDesktopOrShell(h)) return false;
    std::wstring c = WindowClass(h);
    if (c == L"Windows.UI.Core.CoreWindow" || c == L"XamlExplorerHostIslandWindow") return false;
    HMONITOR hm = MonitorFromWindow(h, MONITOR_DEFAULTTONULL);
    if (hm != MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY)) return false;
    RECT r; if (!GetWindowRect(h, &r)) return false;
    return r.left <= g_mon.left && r.top <= g_mon.top && r.right >= g_mon.right && r.bottom >= g_mon.bottom;
}

void UpdateFullscreen() {
    if (!g_bar || !g_dock) return;
    bool fs = IsFullscreenWindow(GetForegroundWindow());
    if (fs == g_fullscreen) return;
    g_fullscreen = fs;
    if (g_cc && fs) g_cc->Hide();
    g_bar->Show(!fs);
    g_dock->Show(!fs);
}

// ------------------------------------------------------------------ eventos do sistema
void OnForegroundChanged(HWND h) {
    if (s_quitting) return;
    Taskbar_CheckHidden(h);
    if (g_cfg.ownTray) Tray_Maintain();
    if (g_bar) g_bar->OnForeground(h);
    if (g_dock) g_dock->ScheduleSmart();
    UpdateFullscreen();
}

static void CALLBACK WinEventProc(HWINEVENTHOOK, DWORD ev, HWND h, LONG idObject, LONG idChild, DWORD, DWORD) {
    if (ev == EVENT_SYSTEM_FOREGROUND) { OnForegroundChanged(h); return; }
    if (ev == EVENT_SYSTEM_MINIMIZESTART || ev == EVENT_SYSTEM_MINIMIZEEND || ev == EVENT_SYSTEM_MOVESIZEEND) {
        if (g_dock) g_dock->ScheduleSmart();
        return;
    }
    if (idObject != OBJID_WINDOW || idChild != CHILDID_SELF || !h) return;
    if (ev == EVENT_OBJECT_CLOAKED || ev == EVENT_OBJECT_UNCLOAKED) {
        if (GetAncestor(h, GA_ROOT) == h && g_dock) { g_dock->ScheduleRescan(200); g_dock->ScheduleSmart(); }
    }
}

void ApplyAppearance() {
    UpdateTheme();
    g_bar->Render();
    g_dock->Render();
    if (g_cc->visible) g_cc->Render();
}

void ReloadAll() {
    if (Menu::IsOpen()) Menu::Close();
    UpdateMetrics();
    UpdateTheme();
    EnableBlur(g_bar->hwnd, g_cfg.blur);
    g_bar->Layout();
    // recria o Dock (com/sem desfoque usa janelas diferentes; DPI muda os ícones)
    Dock* old = g_dock;
    old->Destroy();
    g_dock = new Dock();
    g_dock->Create();
    delete old;
    if (g_cc->visible) g_cc->Hide();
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
    if (g_dock) { DeregisterShellHookWindow(g_dock->hwnd); AppBar_Remove(g_dock->hwnd, g_dock->appbar); }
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
    g_bar = new MenuBar(); g_bar->Create();
    g_dock = new Dock(); g_dock->Create();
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
