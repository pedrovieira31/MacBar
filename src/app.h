// MacBar - barra superior + Dock estilo macOS para Windows 10/11
// Nativo Win32 + GDI+. Orientado a eventos: sem loops de polling pesados, renderiza só quando algo muda.
#pragma once
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <winsock2.h>
#include <windows.h>
#include <algorithm>
#include <cmath>
namespace Gdiplus { using std::min; using std::max; }
#include <objidl.h>
#include <gdiplus.h>
#include <shellapi.h>
#include <shlobj.h>
#include <string>
#include <vector>
#include <map>
#include <functional>
#include <cstddef>
#include <cstring>
#include <cctype>
#include <cwctype>

namespace G = Gdiplus;

#define APP_NAME L"MacBar"
#define APP_VERSION L"2.6.0"

enum : UINT {
    WM_APP_NET = WM_APP + 1,
    WM_APP_BRIGHTNESS,
    WM_APP_APPBAR,
    WM_APP_AUDIO,
    WM_APP_WIFISCAN,
    WM_APP_TRAY,
};

// ------------------------------------------------------------------ config
struct Config {
    // Geral
    bool hideTaskbar = true;
    bool blur = true;
    bool eco = true;
    int  theme = 0;            // 0 = segue o Windows, 1 = claro, 2 = escuro
    bool searchHotkey = true;  // Alt+Espaço abre a busca
    // Barra
    int  barHeight = 28;
    bool showBattery = true;
    bool showBatteryPct = true;
    bool showSeconds = false;
    bool showSound = true;
    bool showMonitor = true;
    int  monitorInterval = 2;  // segundos
    bool ownTray = true;       // ícones da bandeja na barra (host próprio)
    int  trayMax = 10;
    // Dock
    int   dockMode = 1;        // 0 = fixo, 1 = inteligente (oculta com janela maximizada), 2 = sempre ocultar
    int   dockOthers = 1;      // outros monitores: 0 = sem Dock, 1 = aparece ao encostar na borda, 2 = mesmo modo do principal
    bool  barMirror = false;   // barra superior também nos outros monitores
    int   iconSize = 48;
    float magnification = 1.6f; // 1.0 desativa
    bool  clickMinimizes = true;
    std::vector<std::wstring> pinned;
    // interno
    int origTaskbarState = -1;
};
extern Config g_cfg;
std::wstring ConfigDir();
std::wstring ConfigPath();
void LoadConfig();
void SaveConfig();
void SavePinned();

// ------------------------------------------------------------------ globals
extern HINSTANCE g_hInst;
extern float g_scale;
extern RECT g_mon;             // monitor principal (pixels)
extern bool g_fullscreen;
extern DWORD g_build;
inline int   S(float v)  { return (int)std::lround(v * g_scale); }
inline float SF(float v) { return v * g_scale; }

struct Theme {
    bool dark = false;
    G::Color barTint, text, textDim, highlight;
    G::Color dockTint, dockBorder, dockBorderOuter, dot, sep;
    G::Color labelBg, labelText;
    G::Color panelTint, panelBorder, tile, tileHover, accent, onAccent;
    G::Color menuTint, menuSep, track;
};
extern Theme g_theme;
void UpdateTheme();
void UpdateMetrics();

// ------------------------------------------------------------------ render helpers
struct Surface {
    int cw = 0, ch = 0;
    HDC dc = nullptr;
    HBITMAP bmp = nullptr, old = nullptr;
    BYTE* bits = nullptr;
    bool Ensure(int w, int h);
    void Clear(int w, int h);
    G::Bitmap* Wrap(int w, int h) { return new G::Bitmap(w, h, cw * 4, PixelFormat32bppPARGB, bits); }
    void Present(HWND hwnd, int x, int y, int w, int h);
    void PresentDirty(HWND hwnd, int x, int y, int w, int h, const RECT& dirty);
    void PresentAlpha(HWND hwnd, int x, int y, int w, int h, int alpha);
    void Free();
};
// Animação de fade (e leve deslizamento vertical) de uma janela em camadas já desenhada em `s`.
float EaseOutCubic(float t);
float EaseInOutCubic(float t);
void FadeWindow(Surface& s, HWND hwnd, int x, int y, int w, int h, bool fadeIn, int ms, int slidePx = 0);

struct Fonts {
    G::Font* text = nullptr;      // 13.5px
    G::Font* bold = nullptr;      // 13.5px semibold
    G::Font* small = nullptr;     // 11.5px
    G::Font* smallBold = nullptr;
    G::Font* tiny = nullptr;      // 10px
    G::Font* icon = nullptr;      // Segoe Fluent Icons / MDL2 15px
    G::Font* iconBig = nullptr;   // 22px
    G::Font* big = nullptr;       // 22px (busca)
    G::StringFormat* fmt = nullptr;
    G::StringFormat* center = nullptr;
};
extern Fonts g_fonts;
void CreateFonts();
Fonts FontsFor(float scale);   // fontes em cache por escala (monitores com DPI diferentes)
// Troca temporariamente a escala/fontes ativas para desenhar uma janela de outro monitor.
struct ScaleScope {
    float oldScale; Fonts oldFonts;
    explicit ScaleScope(float s);
    ~ScaleScope();
};
struct MonInfo { HMONITOR h = nullptr; RECT rc{}, work{}; float scale = 1.0f; bool primary = false; };
std::vector<MonInfo> Monitors();
MonInfo MonitorAt(POINT pt);
MonInfo MonitorOf(HMONITOR h);
void SetupGraphics(G::Graphics& g);
void RoundRectPath(G::GraphicsPath& p, float x, float y, float w, float h, float r);
void FillRoundRect(G::Graphics& g, const G::Color& c, float x, float y, float w, float h, float r);
void StrokeRoundRect(G::Graphics& g, const G::Color& c, float width, float x, float y, float w, float h, float r);
float TextWidth(const std::wstring& s, G::Font* f);
float FontLineHeight(G::Font* f);
std::wstring Ellipsize(const std::wstring& s, G::Font* f, float maxW);
void DrawTextAt(G::Graphics& g, const std::wstring& s, G::Font* f, const G::Color& c, float x, float cy);
void DrawTextRight(G::Graphics& g, const std::wstring& s, G::Font* f, const G::Color& c, float right, float cy);
void DrawTextCentered(G::Graphics& g, const std::wstring& s, G::Font* f, const G::Color& c, float x, float y, float w, float h);
void DrawGlyph(G::Graphics& g, wchar_t ch, G::Font* f, const G::Color& c, float cx, float cy);
void DrawWifiIcon(G::Graphics& g, const G::Color& on, const G::Color& off, float cx, float cy, int level, float k = 1.0f);
void DrawCheck(G::Graphics& g, const G::Color& c, float cx, float cy, float k = 1.0f);
void DrawChevronRight(G::Graphics& g, const G::Color& c, float cx, float cy);
void DrawChevronAngled(G::Graphics& g, const G::Color& c, float cx, float cy, float angleDeg, float k = 1.0f);
void DrawLock(G::Graphics& g, const G::Color& c, float cx, float cy);
void DrawSpeaker(G::Graphics& g, const G::Color& c, float cx, float cy, float vol, bool muted, float k = 1.0f);
void DrawSwitch(G::Graphics& g, float x, float cy, bool on, bool enabled);
void DrawSparkline(G::Graphics& g, const std::vector<float>& v, int maxN, float x, float y, float w, float h, const G::Color& c, bool fill);
G::Color WithAlpha(const G::Color& c, int a);
void EnableBlur(HWND hwnd, bool enable);
void ApplyMenuTheme();
HWND CreatePopup(const wchar_t* cls, WNDPROC proc, DWORD exStyle, HWND owner, void* self);

// ------------------------------------------------------------------ deferred / threads
void RunLater(UINT ms, std::function<void()> fn);
void InitDeferred();
void PostUi(std::function<void()> fn);      // de qualquer thread -> thread da interface
void RunAsync(std::function<void()> fn);    // thread de trabalho (MTA), criada sob demanda

// ------------------------------------------------------------------ system
void SendKeys(std::initializer_list<WORD> keys);
void OpenUri(const std::wstring& uri, const std::wstring& args = L"");
bool GetBattery(int& pct, bool& charging);
void GetBatteryDetail(int& pct, bool& charging, bool& ac, int& secondsLeft);
void Net_Init(HWND notify);
void Net_Shutdown();
HANDLE Wlan_Handle();
void Net_Get(int& state, int& quality, std::wstring& ssid); // 0 sem rede, 1 wifi, 2 cabo
void  Brightness_RequestRead(HWND notify);
void  Brightness_Set(int v);
bool  IsDarkModeOn();
void  SetDarkMode(bool dark);
void  DoSleep();
void  DoRestart();
void  DoShutdown();
void  DoLogoff();
bool  StartupEnabled();
void  SetStartup(bool on);
void  SetEcoQoS(bool on);
HWND  ExplorerTray();
void  Taskbar_Hide();
void  Taskbar_Restore();
void  Taskbar_CheckHidden(HWND fg);
void  Taskbar_HookShow(bool on);
// modo de energia (Windows 10 1709+): 0 economia, 1 equilibrado, 2 desempenho, -1 indisponível
int   PowerMode_Get();
void  PowerMode_Set(int m);

// ------------------------------------------------------------------ áudio
void  Audio_Init(HWND notify);
void  Audio_Reacquire();
void  Audio_Shutdown();
float Volume_Get(bool* muted);
void  Volume_Set(float v);
void  Volume_ToggleMute();
struct AudioDev { std::wstring id, name; bool isDefault = false; };
std::vector<AudioDev> Audio_Devices();
void  Audio_SetDefault(const std::wstring& id);

// ------------------------------------------------------------------ rede sem fio / rádios / bluetooth
struct WifiNet {
    std::wstring ssid, profile;
    int quality = 0;
    bool secured = false, connected = false, known = false;
    int auth = 0, cipher = 0;
};
DWORD Wifi_List(std::vector<WifiNet>& out);   // 0 = ok
void  Wifi_Scan();
bool  Wifi_Connect(const WifiNet& n, const std::wstring& password);
void  Wifi_Disconnect();
std::vector<std::wstring> Wifi_Profiles();     // redes conhecidas (não exige Localização)
int   Location_State();                        // 0 desligada no sistema, 1 negada para apps da área de trabalho, 2 permitida
bool  Location_AllowDesktop();                 // liga a permissão do usuário (pedido explícito do usuário)
void  Wifi_ConnectResult(bool ok);             // resultado assíncrono da conexão (menus.cpp)
// conecta/desconecta fones e caixas Bluetooth pelo mesmo mecanismo do painel de Som do Windows.
// done(true) se o dispositivo é de áudio e o comando foi enviado.
void  Bt_AudioConnect(const std::wstring& name, bool connect, std::function<void(bool)> done);
enum RadioKind { RK_WIFI = 1, RK_BT = 3 };
int   Radio_State(int kind);                  // -1 desconhecido/sem rádio, 0 desligado, 1 ligado
void  Radio_Refresh(std::function<void()> done);
void  Radio_Set(int kind, bool on, std::function<void()> done);
struct BtDev { std::wstring name; bool connected = false; int major = 0; }; // major: 4 áudio, 5 periférico (controle/teclado/mouse)
void  Bt_Devices(std::function<void(std::vector<BtDev>)> done);

// ------------------------------------------------------------------ mídia em reprodução (SMTC do Windows)
struct MediaInfo {
    bool has = false;
    std::wstring title, artist, app, aumid;
    int status = 0;                 // 4 tocando, 5 pausado
    G::Bitmap* art = nullptr;       // capa (pertence a g_media)
};
extern MediaInfo g_media;
void Media_Refresh(std::function<void()> done);

// ------------------------------------------------------------------ monitor de recursos
struct ResData {
    float cpu = 0, ram = 0;
    ULONGLONG ramUsed = 0, ramTotal = 0;
    std::vector<float> cpuHist, ramHist;
};
extern ResData g_res;
void Monitor_Sample();
struct ProcStat { std::wstring name; float cpu = 0; ULONGLONG mem = 0; int count = 0; };
void Monitor_Processes(std::vector<ProcStat>& byCpu, std::vector<ProcStat>& byMem, int& total);

// ------------------------------------------------------------------ bandeja (host próprio de Shell_NotifyIcon)
struct TrayIcon {
    HWND hwnd = nullptr; UINT uid = 0; GUID guid{}; bool hasGuid = false;
    UINT cbMsg = 0; UINT version = 0;
    HICON hicon = nullptr; bool ownsIcon = false; G::Bitmap* bmp = nullptr;
    std::wstring tip; bool hidden = false;
    DWORD pid = 0;
    RECT rc{};          // posição atual na barra (tela)
    std::wstring exe;   // nome do executável (minúsculo)
    int promoted = -1;  // 1 visível na barra do Windows, 0 oculto (em "ícones ocultos"), -1 desconhecido
    bool dead = false;  // removido pelo app; a memória só é liberada depois (menus e a barra podem ainda apontar para ele)
    ULONGLONG deadAt = 0;
};
void Tray_Init();
void Tray_Shutdown();
bool Tray_Maintain();                      // reafirma prioridade e remove ícones órfãos (true = o Explorer tinha tomado a frente)
std::vector<TrayIcon*> Tray_Visible();
void Tray_Click(TrayIcon* ic, bool right, POINT anchor);
void Tray_SetGeometry(const RECT& bar, const RECT& area); // onde a barra e a bandeja estão (respostas aos apps)
bool Tray_IsOurs(HWND h);
bool Tray_IgnoreTaskbarCreated();
void Tray_Rebroadcast();

// ------------------------------------------------------------------ apps
struct WinInfo {
    HWND hwnd = nullptr;
    DWORD pid = 0;
    std::wstring exePath, exeName, aumid;
};
std::vector<WinInfo> EnumAppWindows();
bool GetWindowInfoEx(HWND h, WinInfo& out);
std::wstring WindowAppId(HWND h);   // AUMID gravado na própria janela (vazio se não houver)
std::wstring GetAppDisplayName(const std::wstring& exePath, const std::wstring& aumid);
G::Bitmap* LoadIconBitmap(const std::wstring& parsing, int size);
G::Bitmap* LoadRecycleBinIcon(int size, bool& full);
G::Bitmap* IconToBitmap(HICON hi, int size);
std::wstring ResolveLnk(const std::wstring& lnk);
std::wstring FileNameLower(const std::wstring& path);
std::wstring ToLower(std::wstring s);
bool IsOwnWindow(HWND h);
void ActivateWindow(HWND h);
std::wstring WindowTitle(HWND h);
std::wstring WindowClass(HWND h);
bool IsDesktopOrShell(HWND h);
bool IsCloaked(HWND h);

// ------------------------------------------------------------------ menu suspenso estilo macOS
namespace Menu {
struct Row {
    enum Type { Item, Sep, Header, Toggle, Slider, Info, Graph, Calendar } type = Item;
    int id = 0;
    std::wstring text, right, sub;
    bool checked = false, enabled = true, on = false, keepOpen = false, lock = false, bold = false;
    bool passive = false;           // a ação abre algo de outro app (menu/janela): o menu fica visível e só fecha ao clicar fora
    wchar_t glyph = 0;
    int wifi = -1;                  // 0..3 barras
    G::Bitmap* bmp = nullptr;       // não pertence à linha
    float value = 0;                // slider 0..1
    int year = 0, month = 0;        // calendário
    std::vector<float> graph; G::Color color;
    std::vector<Row> children;
    std::function<void(Row&)> act;
    std::function<void(Row&)> actRight;   // botão direito (ex.: menu de opções do ícone da bandeja)
};
using Builder = std::function<std::vector<Row>()>;
enum Flags { BAR = 1, UP = 2, CENTER = 4, SIDE = 8 }; // SIDE: abre ao lado do âncora (à esquerda; à direita se faltar espaço)
enum { SWITCH_NEXT = -100, SWITCH_PREV = -101 };
int  Track(Builder b, RECT anchor, int flags, float minWidthDip = 0, int* switchTo = nullptr);
void Rebuild();
bool IsOpen();
void Close();
extern std::function<int(POINT)> BarHit;   // item da barra com menu sob o ponto (-1 = nenhum)
extern int BarCurrent;
extern std::function<bool(POINT)> BarPass; // clique em item da barra que não é menu (ícone da bandeja, busca...): passa adiante
extern bool ClosedByEsc;   // o último menu foi fechado com Esc (o painel de origem continua aberto)

Row Item(const std::wstring& text, std::function<void(Row&)> act = nullptr, const std::wstring& right = L"");
Row Sep();
Row Header(const std::wstring& text, const std::wstring& right = L"");
Row Toggle(const std::wstring& text, bool on, std::function<void(Row&)> act);
Row Slider(float value, wchar_t glyph, std::function<void(Row&)> act);
Row Info(const std::wstring& text, const std::wstring& right = L"", const std::wstring& sub = L"");
Row Sub(const std::wstring& text, std::vector<Row> children);
}

// ------------------------------------------------------------------ janelas de texto (senha Wi-Fi, busca)
// pré-visualização de janelas do Dock
class Dock;
void Preview_Show(Dock* dock, int item, std::function<std::vector<HWND>()> source, RECT anchor, G::Bitmap* icon, const std::wstring& app);
Dock* Preview_Dock();
void Preview_Hide();
bool Preview_Visible();
int  Preview_Item();
void Preview_KeepAlive();
void Preview_ScheduleHide(UINT ms);
void Preview_Refresh();

void PromptPassword(const std::wstring& ssid, std::function<void(const std::wstring&)> onOk);
void Search_Toggle();
void Search_Hotkey(bool on);

// ------------------------------------------------------------------ components
class MenuBar {
public:
    bool primary = true;        // a barra principal é a "dona" do estado; as dos outros monitores são espelhos
    MonInfo mon;                // monitor desta barra
    float scale = 1.0f;
    bool fullscreen = false;    // espelhos: app em tela cheia neste monitor (a principal usa g_fullscreen)
    HWND hwnd = nullptr;
    Surface surf;
    int x = 0, y = 0, w = 0, h = 0;
    HWND fg = nullptr;
    WinInfo fgInfo;
    std::wstring appName;
    HMENU fgMenu = nullptr;
    std::vector<std::wstring> titles;
    bool genericMenus = true;

    enum Kind { K_LOGO, K_APP, K_MENU, K_TRAYMORE, K_RES, K_SOUND, K_NET, K_BATT, K_CLOCK, K_SEARCH, K_CC, K_TRAYICON, K_BT };
    struct Hit { Kind kind; int index; RECT rc; };
    std::vector<Hit> hits;
    int openHit = -1;
    std::vector<TrayIcon*> trayShown, trayOverflow;

    bool appbar = false;
    int batt = 0; bool charging = false; bool hasBatt = false;
    int net = 0, netQ = 0; std::wstring ssid;
    float vol = 0; bool muted = false;

    void Create();
    void Layout();
    void Render();
    void OnForeground(HWND h);
    void RefreshStatus();
    void ArmClock();
    void ArmMonitor();
    void RenderMonitorOnly();
    int  HitTest(POINT screenPt);
    int  HitDropdown(POINT screenPt);
    void OpenMenuAt(int hit);
    int  OpenDropdown(Kind k, RECT anchor, int flags = 0);  // de fora da barra (ex.: Central de Controle)
    void Show(bool show);
    LRESULT Handle(UINT m, WPARAM wp, LPARAM lp);
    bool IsDropdownKind(Kind k) const { return k != K_TRAYICON && k != K_SEARCH && k != K_CC; }
};

// construtores de menus (menus.cpp)
Menu::Builder BuildSystemMenu();
Menu::Builder BuildAppMenu();
Menu::Builder BuildAppMenus(int index);
Menu::Builder BuildWifiMenu();
Menu::Builder BuildBluetoothMenu();
Menu::Builder BuildSoundMenu();
Menu::Builder BuildBatteryMenu();
Menu::Builder BuildClockMenu();
Menu::Builder BuildResourceMenu();
Menu::Builder BuildTrayOverflowMenu();
Menu::Builder BuildPrefsMenu();
void OpenPrefs();
int OpenPrefsAt(const RECT* anchor, int flags);
extern bool g_resMenuOpen;
void Resource_Tick();

struct DockItem {
    std::wstring name, launch, exeName, aumid, pinSpec;
    bool pinned = false;
    bool trash = false, separator = false, folder = false;
    std::vector<HWND> wins;
    G::Bitmap* icon = nullptr;
    bool iconTried = false;
    ULONGLONG bounceStart = 0;
    float lx = 0, lw = 0, size = 0;
    ULONGLONG bornTick = 0;   // app recém-aberto: o ícone "cresce" no Dock
};

class Dock {
public:
    bool primary = true;      // Dock do monitor principal (os demais aparecem ao encostar na borda, por padrão)
    MonInfo mon;
    float scale = 1.0f;
    bool fullscreen = false;  // app em tela cheia neste monitor
    HWND topWin = nullptr;    // janela do topo avaliada por último (modo inteligente)
    RECT workArea{};
    int  Mode() const { return primary ? g_cfg.dockMode : (g_cfg.dockOthers == 2 ? g_cfg.dockMode : 2); }
    void ApplyMode();
    HWND hwnd = nullptr;      // ícones (layered, recebe input)
    HWND bg = nullptr;        // blur de fundo
    HWND edge = nullptr;      // gatilho de revelar
    Surface surf, bgSurf;
    std::vector<DockItem> items;
    bool hover = false;
    float mouseX = 0;
    float mag = 0;            // 0..1
    float hideT = 0;          // 0 visível .. 1 oculto
    bool  wantHidden = false;
    bool  peek = false;       // revelado pela borda
    bool  maxCovered = false; // janela maximizada no topo (modo inteligente)
    int   hoverItem = -1;
    bool  animating = false;
    ULONGLONG lastRender = 0;
    LARGE_INTEGER lastTick{};
    bool appbar = false;
    bool trashFull = false;
    int  pressItem = -1;      // item sob o botão esquerdo (arrastar para reordenar/remover)
    bool dragging = false;
    POINT pressPt{};
    bool scanned = false;     // primeira varredura concluída (itens novos depois dela animam a entrada)
    bool menuOpen = false;
    RECT winRc{};
    RECT bgRc{};

    void Create();
    void Destroy();
    void Layout();
    void BuildFromConfig();
    void Rescan();
    void ScheduleRescan(UINT ms = 120);
    void ScheduleSmart(UINT ms = 60);
    void EvaluateSmart();
    void EvaluateSmartInit();
    void OnPreviewHidden();
    void ShowPreviewFor(int i);
    void UpdateHidden();
    void Render();
    void RequestRender();
    void StartAnim();
    void ReloadIcons();
    void Show(bool show);
    void OnFullscreenChanged();
    void RaiseEdge();
    static void SetMode(int mode); // vale para os Docks de todos os monitores
    bool HideCondition() const;
    LRESULT Handle(UINT m, WPARAM wp, LPARAM lp);
    LRESULT HandleEdge(UINT m, WPARAM wp, LPARAM lp);
private:
    int  ItemAt(float sx, float sy);
    void Click(int i);
    void ContextMenu(int i);
    void LaunchItem(DockItem& it);
    void EnsureIcon(DockItem& it);
    void SyncPinned();
    void ComputeLayout(float& bgL, float& bgW, float& bgTop, float& bgBottom);
};

class ControlCenter {
public:
    HWND hwnd = nullptr;
    Surface surf;
    int x = 0, y = 0, w = 0, h = 0;
    bool visible = false;
    ULONGLONG hiddenAt = 0;
    float vol = 0.5f; bool muted = false;
    int bright = -2;
    int net = 0, netQ = 0; std::wstring ssid;
    bool dark = false;
    int hoverEl = -1, dragEl = -1, pressEl = -1;
    struct El { int id; float x, y, w, h; };
    std::vector<El> els;

    // submenu (Wi-Fi/Bluetooth) aberto ao lado do painel: o painel continua aberto até clicar fora
    bool subOpen = false;
    int  flyShown = -1;         // pílula cuja seta está animando
    bool flyOpen = false;
    float flyT = 0;             // 0 fechado .. 1 aberto (rotação da seta)
    ULONGLONG flyTick = 0;
    void OpenFlyout(int el, int kind);
    MenuBar* owner = nullptr;   // barra (monitor) onde o painel abriu
    float scale = 1.0f;
    void Create();
    void Toggle(MenuBar* from = nullptr);
    void ShowPanel();
    void Hide();
    void Render();
    LRESULT Handle(UINT m, WPARAM wp, LPARAM lp);
private:
    int  ElAt(int px, int py);
    void Activate(int id, int px, int py);
    void SliderSet(int id, int px);
    bool barsAnim = false;
    void UpdateBarsTimer();
    void RenderBars();
    RECT ElScreenRect(int id);
};

extern MenuBar* g_bar;
extern std::vector<MenuBar*> g_mirrors;   // barras espelhadas (opcional)
extern std::vector<Dock*> g_docks;        // um Dock por monitor (g_dock = o do monitor principal)
extern Dock* g_dock;
extern ControlCenter* g_cc;
void AppBar_Set(HWND h, UINT edge, RECT rc, bool& reg);
void AppBar_Remove(HWND h, bool& reg);
std::vector<HWND> WindowsOfApp(const WinInfo& ref);
bool ConfirmBox(const wchar_t* text);
void AboutBox();
void QuitApp();
void ReloadAll();
void ApplyAppearance();
void OnForegroundChanged(HWND h);
void UpdateFullscreen();
