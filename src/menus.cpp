// Conteúdo de cada menu suspenso. Cada "Builder" é chamado ao abrir e sempre que o menu precisa se atualizar.
#include "app.h"

using Menu::Row;
bool g_resMenuOpen = false;

static std::wstring Pct(float v) { return std::to_wstring((int)std::lround(v * 100)) + L"%"; }
static std::wstring Gb(ULONGLONG b) {
    wchar_t s[32]; double g = b / (1024.0 * 1024.0 * 1024.0);
    if (g >= 10) swprintf(s, 32, L"%.0f GB", g); else swprintf(s, 32, L"%.1f GB", g);
    std::wstring r = s; std::replace(r.begin(), r.end(), L'.', L',');
    return r;
}
static std::wstring Mb(ULONGLONG b) {
    if (b >= 1024ull * 1024 * 1024) return Gb(b);
    return std::to_wstring((unsigned)(b / (1024 * 1024))) + L" MB";
}
static void After(std::function<void()> fn) { RunLater(30, std::move(fn)); }

// ------------------------------------------------------------------ menu do logo
Menu::Builder BuildSystemMenu() {
    return [] {
        std::vector<Row> r;
        r.push_back(Menu::Item(L"Sobre este PC", [](Row&) { OpenUri(L"ms-settings:about"); }));
        r.push_back(Menu::Sep());
        r.push_back(Menu::Item(L"Configurações do Sistema...", [](Row&) { OpenUri(L"ms-settings:"); }));
        r.push_back(Menu::Item(L"Microsoft Store...", [](Row&) { OpenUri(L"ms-windows-store:"); }));
        r.push_back(Menu::Sep());
        r.push_back(Menu::Item(L"Preferências do MacBar...", [](Row&) { After(OpenPrefs); }));
        r.push_back(Menu::Sep());
        r.push_back(Menu::Item(L"Forçar encerramento...", [](Row&) { OpenUri(L"taskmgr.exe"); }, L"Ctrl+Shift+Esc"));
        r.push_back(Menu::Sep());
        r.push_back(Menu::Item(L"Repouso", [](Row&) { RunLater(400, [] { DoSleep(); }); }));
        r.push_back(Menu::Item(L"Reiniciar...", [](Row&) { if (ConfirmBox(L"Deseja reiniciar o computador agora?")) DoRestart(); }));
        r.push_back(Menu::Item(L"Desligar...", [](Row&) { if (ConfirmBox(L"Deseja desligar o computador agora?")) DoShutdown(); }));
        r.push_back(Menu::Sep());
        r.push_back(Menu::Item(L"Bloquear tela", [](Row&) { LockWorkStation(); }, L"Win+L"));
        r.push_back(Menu::Item(L"Encerrar sessão...", [](Row&) { if (ConfirmBox(L"Deseja encerrar a sessão? Apps abertos serão fechados.")) DoLogoff(); }));
        return r;
    };
}

// ------------------------------------------------------------------ menu do app ativo
Menu::Builder BuildAppMenu() {
    return [] {
        std::vector<Row> r;
        MenuBar* b = g_bar;
        bool has = b->fg && !IsDesktopOrShell(b->fg);
        WinInfo fi = b->fgInfo; HWND fg = b->fg; std::wstring n = b->appName;
        Row about = Menu::Item(L"Sobre o " + n, [fi](Row&) { SHObjectProperties(nullptr, SHOP_FILEPATH, fi.exePath.c_str(), L"Detalhes"); });
        about.enabled = !fi.exePath.empty();
        r.push_back(about);
        r.push_back(Menu::Sep());
        Row hide = Menu::Item(L"Ocultar " + n, [fi](Row&) { for (HWND w : WindowsOfApp(fi)) ShowWindowAsync(w, SW_MINIMIZE); });
        hide.enabled = has; r.push_back(hide);
        r.push_back(Menu::Item(L"Ocultar os outros", [fi, fg](Row&) {
            auto mine = WindowsOfApp(fi);
            for (auto& wi : EnumAppWindows())
                if (std::find(mine.begin(), mine.end(), wi.hwnd) == mine.end()) ShowWindowAsync(wi.hwnd, SW_MINIMIZE);
            if (fg && IsWindow(fg)) ActivateWindow(fg);
        }));
        r.push_back(Menu::Item(L"Mostrar todos", [fg](Row&) {
            for (auto& wi : EnumAppWindows()) if (IsIconic(wi.hwnd)) ShowWindowAsync(wi.hwnd, SW_SHOWNOACTIVATE);
            if (fg && IsWindow(fg)) ActivateWindow(fg);
        }));
        r.push_back(Menu::Sep());
        Row quit = Menu::Item(L"Encerrar " + n, [fi](Row&) { for (HWND w : WindowsOfApp(fi)) PostMessageW(w, WM_SYSCOMMAND, SC_CLOSE, 0); });
        quit.enabled = has; r.push_back(quit);
        Row kill = Menu::Item(L"Forçar encerramento", [fi, n](Row&) {
            std::wstring q = L"Forçar o encerramento de " + n + L"? Alterações não salvas serão perdidas.";
            if (fi.pid && ConfirmBox(q.c_str()))
                if (HANDLE hp = OpenProcess(PROCESS_TERMINATE, FALSE, fi.pid)) { TerminateProcess(hp, 1); CloseHandle(hp); }
        });
        kill.enabled = has; r.push_back(kill);
        return r;
    };
}

// ------------------------------------------------------------------ menus do app (reais ou genéricos)
namespace {
enum Special { SP_NONE, SP_CLOSE, SP_MIN, SP_ZOOM, SP_ALLFRONT, SP_ABOUT };
struct GenItem { const wchar_t* label; const wchar_t* keys; WORD k[4]; int special; };
#define SEPI { nullptr, nullptr, {0}, 0 }
const GenItem kFile[] = {
    { L"Nova janela", L"Ctrl+N", { VK_CONTROL, 'N' }, 0 }, { L"Nova guia", L"Ctrl+T", { VK_CONTROL, 'T' }, 0 },
    { L"Abrir...", L"Ctrl+O", { VK_CONTROL, 'O' }, 0 }, SEPI,
    { L"Salvar", L"Ctrl+S", { VK_CONTROL, 'S' }, 0 }, { L"Salvar como...", L"Ctrl+Shift+S", { VK_CONTROL, VK_SHIFT, 'S' }, 0 },
    { L"Imprimir...", L"Ctrl+P", { VK_CONTROL, 'P' }, 0 }, SEPI,
    { L"Fechar guia", L"Ctrl+W", { VK_CONTROL, 'W' }, 0 }, { L"Fechar janela", L"Alt+F4", { 0 }, SP_CLOSE },
};
const GenItem kEdit[] = {
    { L"Desfazer", L"Ctrl+Z", { VK_CONTROL, 'Z' }, 0 }, { L"Refazer", L"Ctrl+Y", { VK_CONTROL, 'Y' }, 0 }, SEPI,
    { L"Recortar", L"Ctrl+X", { VK_CONTROL, 'X' }, 0 }, { L"Copiar", L"Ctrl+C", { VK_CONTROL, 'C' }, 0 },
    { L"Colar", L"Ctrl+V", { VK_CONTROL, 'V' }, 0 }, { L"Colar sem formatação", L"Ctrl+Shift+V", { VK_CONTROL, VK_SHIFT, 'V' }, 0 },
    { L"Selecionar tudo", L"Ctrl+A", { VK_CONTROL, 'A' }, 0 }, SEPI,
    { L"Localizar...", L"Ctrl+F", { VK_CONTROL, 'F' }, 0 }, { L"Substituir...", L"Ctrl+H", { VK_CONTROL, 'H' }, 0 }, SEPI,
    { L"Área de transferência", L"Win+V", { VK_LWIN, 'V' }, 0 }, { L"Emoji e símbolos", L"Win+.", { VK_LWIN, VK_OEM_PERIOD }, 0 },
};
const GenItem kView[] = {
    { L"Tela cheia", L"F11", { VK_F11 }, 0 }, SEPI,
    { L"Ampliar", L"Ctrl++", { VK_CONTROL, VK_OEM_PLUS }, 0 }, { L"Reduzir", L"Ctrl+-", { VK_CONTROL, VK_OEM_MINUS }, 0 },
    { L"Tamanho real", L"Ctrl+0", { VK_CONTROL, '0' }, 0 }, SEPI, { L"Atualizar", L"F5", { VK_F5 }, 0 },
};
const GenItem kWindow[] = {
    { L"Minimizar", L"Win+↓", { 0 }, SP_MIN }, { L"Zoom (maximizar/restaurar)", nullptr, { 0 }, SP_ZOOM }, SEPI,
    { L"Encaixar à esquerda", L"Win+←", { VK_LWIN, VK_LEFT }, 0 }, { L"Encaixar à direita", L"Win+→", { VK_LWIN, VK_RIGHT }, 0 },
    { L"Mover para outro monitor", L"Win+Shift+→", { VK_LWIN, VK_SHIFT, VK_RIGHT }, 0 },
    { L"Visão de tarefas", L"Win+Tab", { VK_LWIN, VK_TAB }, 0 }, SEPI,
    { L"Trazer todas para a frente", nullptr, { 0 }, SP_ALLFRONT },
};
const GenItem kHelp[] = { { L"Ajuda do app", L"F1", { VK_F1 }, 0 }, { L"Sobre o MacBar", nullptr, { 0 }, SP_ABOUT } };
struct GenMenu { const GenItem* items; int count; };
const GenMenu kGen[] = {
    { kFile, (int)(sizeof(kFile) / sizeof(*kFile)) }, { kEdit, (int)(sizeof(kEdit) / sizeof(*kEdit)) },
    { kView, (int)(sizeof(kView) / sizeof(*kView)) }, { kWindow, (int)(sizeof(kWindow) / sizeof(*kWindow)) },
    { kHelp, (int)(sizeof(kHelp) / sizeof(*kHelp)) },
};

void SendTo(HWND target, std::vector<WORD> keys) {
    if (target && IsWindow(target)) ActivateWindow(target);
    RunLater(60, [keys]() {
        std::vector<INPUT> in;
        for (WORD k : keys) { INPUT i{}; i.type = INPUT_KEYBOARD; i.ki.wVk = k; in.push_back(i); }
        for (auto it = keys.rbegin(); it != keys.rend(); ++it) { INPUT i{}; i.type = INPUT_KEYBOARD; i.ki.wVk = *it; i.ki.dwFlags = KEYEVENTF_KEYUP; in.push_back(i); }
        for (auto& i : in) {
            WORD k = i.ki.wVk;
            if (k == VK_LEFT || k == VK_RIGHT || k == VK_UP || k == VK_DOWN || k == VK_LWIN) i.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
            i.ki.wScan = (WORD)MapVirtualKeyW(k, MAPVK_VK_TO_VSC);
        }
        SendInput((UINT)in.size(), in.data(), sizeof(INPUT));
    });
}

std::vector<Row> CopyMenu(HMENU src, HWND target, int depth) {
    std::vector<Row> out;
    int n = GetMenuItemCount(src);
    bool lastSep = true;
    for (int i = 0; i < n; ++i) {
        wchar_t buf[260] = {};
        MENUITEMINFOW mi{ sizeof(mi) };
        mi.fMask = MIIM_FTYPE | MIIM_STATE | MIIM_ID | MIIM_SUBMENU | MIIM_STRING;
        mi.dwTypeData = buf; mi.cch = 259;
        if (!GetMenuItemInfoW(src, i, TRUE, &mi)) continue;
        if (mi.fType & MFT_SEPARATOR) { if (!lastSep) out.push_back(Menu::Sep()); lastSep = true; continue; }
        std::wstring raw = buf;
        if (raw.empty()) continue;
        std::wstring text, keys;
        size_t tab = raw.find(L'\t');
        if (tab != std::wstring::npos) { keys = raw.substr(tab + 1); raw = raw.substr(0, tab); }
        for (size_t k = 0; k < raw.size(); ++k) { if (raw[k] == L'&') { if (k + 1 < raw.size() && raw[k + 1] == L'&') { text += L'&'; ++k; } continue; } text += raw[k]; }
        Row r;
        if (mi.hSubMenu) {
            if (depth > 6) continue;
            DWORD_PTR res;
            SendMessageTimeoutW(target, WM_INITMENUPOPUP, (WPARAM)mi.hSubMenu, MAKELPARAM(i, FALSE), SMTO_ABORTIFHUNG, 150, &res);
            r = Menu::Sub(text, CopyMenu(mi.hSubMenu, target, depth + 1));
        } else {
            UINT id = mi.wID;
            r = Menu::Item(text, [target, id](Row&) {
                if (!IsWindow(target)) return;
                ActivateWindow(target);
                if (id >= 0xF000) PostMessageW(target, WM_SYSCOMMAND, id, 0);
                else PostMessageW(target, WM_COMMAND, MAKEWPARAM(id, 0), 0);
            }, keys);
        }
        r.enabled = !(mi.fState & MFS_DISABLED);
        r.checked = (mi.fState & MFS_CHECKED) != 0;
        out.push_back(r);
        lastSep = false;
    }
    while (!out.empty() && out.back().type == Row::Sep) out.pop_back();
    return out;
}
} // namespace

Menu::Builder BuildAppMenus(int index) {
    return [index] {
        MenuBar* b = g_bar;
        HWND fg = b->fg;
        if (!b->genericMenus && b->fgMenu && IsMenu(b->fgMenu)) {
            int n = GetMenuItemCount(b->fgMenu), k = 0;
            for (int i = 0; i < n; ++i) {
                wchar_t buf[128] = {};
                MENUITEMINFOW mi{ sizeof(mi) }; mi.fMask = MIIM_SUBMENU | MIIM_STRING; mi.dwTypeData = buf; mi.cch = 127;
                if (!GetMenuItemInfoW(b->fgMenu, i, TRUE, &mi) || !mi.hSubMenu || !buf[0]) continue;
                if (k++ == index) {
                    DWORD_PTR res;
                    SendMessageTimeoutW(fg, WM_INITMENU, (WPARAM)b->fgMenu, 0, SMTO_ABORTIFHUNG, 150, &res);
                    SendMessageTimeoutW(fg, WM_INITMENUPOPUP, (WPARAM)mi.hSubMenu, MAKELPARAM(i, FALSE), SMTO_ABORTIFHUNG, 150, &res);
                    return CopyMenu(mi.hSubMenu, fg, 0);
                }
            }
            return std::vector<Row>{};
        }
        std::vector<Row> r;
        if (index < 0 || index >= (int)(sizeof(kGen) / sizeof(*kGen))) return r;
        bool hasApp = fg && !IsDesktopOrShell(fg);
        for (int i = 0; i < kGen[index].count; ++i) {
            const GenItem& gi = kGen[index].items[i];
            if (!gi.label) { r.push_back(Menu::Sep()); continue; }
            std::vector<WORD> keys; for (WORD k : gi.k) if (k) keys.push_back(k);
            int sp = gi.special;
            WinInfo fi = b->fgInfo;
            Row row = Menu::Item(gi.label, [fg, keys, sp, fi](Row&) {
                switch (sp) {
                case SP_ABOUT: AboutBox(); return;
                case SP_CLOSE: if (fg) PostMessageW(fg, WM_SYSCOMMAND, SC_CLOSE, 0); return;
                case SP_MIN: if (fg) PostMessageW(fg, WM_SYSCOMMAND, SC_MINIMIZE, 0); return;
                case SP_ZOOM: if (fg) { PostMessageW(fg, WM_SYSCOMMAND, IsZoomed(fg) ? SC_RESTORE : SC_MAXIMIZE, 0); ActivateWindow(fg); } return;
                case SP_ALLFRONT: { auto w = WindowsOfApp(fi); for (auto it = w.rbegin(); it != w.rend(); ++it) ActivateWindow(*it); return; }
                }
                SendTo(fg, keys);
            }, gi.keys ? gi.keys : L"");
            row.enabled = hasApp || sp == SP_ABOUT;
            r.push_back(row);
        }
        if (index == 3 && hasApp) { // Janela: lista de janelas do app
            auto wins = WindowsOfApp(b->fgInfo);
            if (!wins.empty()) r.push_back(Menu::Sep());
            for (size_t i = 0; i < wins.size() && i < 30; ++i) {
                HWND w = wins[i];
                Row row = Menu::Item(WindowTitle(w), [w](Row&) { ActivateWindow(w); });
                row.checked = w == fg;
                r.push_back(row);
            }
        }
        return r;
    };
}

// ------------------------------------------------------------------ Wi-Fi
static std::wstring s_wifiConnecting, s_wifiFailed;
static bool s_locTried = false;

void Wifi_ConnectResult(bool ok) {
    if (s_wifiConnecting.empty()) return;
    if (!ok) s_wifiFailed = s_wifiConnecting;
    s_wifiConnecting.clear();
    Menu::Rebuild();
}

// Conecta "por baixo dos panos": o menu continua aberto mostrando "Conectando…" até o Windows confirmar.
static void StartConnect(const WifiNet& n, const std::wstring& pw) {
    s_wifiFailed.clear();
    s_wifiConnecting = n.ssid;
    if (!Wifi_Connect(n, pw)) { s_wifiFailed = n.ssid; s_wifiConnecting.clear(); }
    Menu::Rebuild();
    std::wstring ssid = n.ssid;
    RunLater(25000, [ssid] { if (s_wifiConnecting == ssid) { s_wifiConnecting.clear(); Menu::Rebuild(); } });
}

static Row NetworkRow(const WifiNet& n) {
    int level = n.quality > 66 ? 3 : n.quality > 33 ? 2 : n.quality > 0 ? 1 : 3;
    bool needPw = n.secured && !n.known && (n.auth == 4 || n.auth == 7 || n.auth == 9);
    bool enterprise = n.secured && !n.known && !needPw;
    WifiNet copy = n;
    Row row = Menu::Item(n.ssid, [copy, needPw, enterprise](Row&) {
        if (enterprise) { OpenUri(L"ms-settings:network-wifi"); return; } // 802.1X precisa de usuário/certificado
        if (needPw) {
            PromptPassword(copy.ssid, [copy](const std::wstring& pw) { StartConnect(copy, pw); });
            return;
        }
        StartConnect(copy, L"");
    });
    row.keepOpen = !needPw && !enterprise;
    row.wifi = level; row.lock = n.secured;
    if (n.ssid == s_wifiConnecting) row.sub = L"Conectando…";
    else if (n.ssid == s_wifiFailed) row.sub = L"Não foi possível conectar";
    return row;
}

Menu::Builder BuildWifiMenu() {
    Wifi_Scan();
    s_wifiFailed.clear();
    Radio_Refresh([] { Menu::Rebuild(); });
    return [] {
        std::vector<Row> r;
        std::vector<WifiNet> nets;
        DWORD err = Wifi_List(nets);
        if (err == ERROR_NOT_SUPPORTED || err == ERROR_NOT_FOUND) { // sem adaptador Wi-Fi
            int st, q; std::wstring ssid; Net_Get(st, q, ssid);
            r.push_back(Menu::Header(L"Rede"));
            r.push_back(Menu::Info(st == 2 ? L"Conectado por cabo" : L"Sem conexão"));
            r.push_back(Menu::Sep());
            r.push_back(Menu::Item(L"Configurações de rede...", [](Row&) { OpenUri(L"ms-settings:network"); }));
            return r;
        }
        int radio = Radio_State(RK_WIFI);
        bool on = radio != 0;
        r.push_back(Menu::Toggle(L"Wi-Fi", on, [](Row& row) { Radio_Set(RK_WIFI, row.on, [] { Wifi_Scan(); Menu::Rebuild(); }); }));
        if (!on) {
            r.push_back(Menu::Info(L"O Wi-Fi está desligado."));
        } else if (err == ERROR_ACCESS_DENIED) {
            // Windows 11 24H2+: listar redes próximas exige a permissão de Localização.
            int st, q; std::wstring curSsid; Net_Get(st, q, curSsid);
            int loc = Location_State();
            r.push_back(Menu::Info(L"O Windows exige a Localização", L"", L"para mostrar as redes próximas"));
            if (loc == 0 || s_locTried) {
                r.push_back(Menu::Item(L"Ativar a Localização nas Configurações...", [](Row&) { OpenUri(L"ms-settings:privacy-location"); }));
            } else {
                Row allow = Menu::Item(L"Permitir Localização para o MacBar", [](Row&) {
                    s_locTried = true;
                    if (!Location_AllowDesktop()) OpenUri(L"ms-settings:privacy-location");
                    Wifi_Scan();
                    RunLater(1200, [] { Menu::Rebuild(); });
                });
                allow.keepOpen = true;
                r.push_back(allow);
            }
            // enquanto isso, as redes já conhecidas podem ser conectadas direto
            if (st == 1) {
                Row cur = Menu::Sub(curSsid.empty() ? L"Conectado" : curSsid, { Menu::Item(L"Desconectar", [](Row&) { Wifi_Disconnect(); }) });
                cur.wifi = q > 66 ? 3 : q > 33 ? 2 : 1; cur.bold = true; cur.sub = L"Conectado";
                r.push_back(Menu::Header(L"Rede atual"));
                r.push_back(cur);
            }
            auto profiles = Wifi_Profiles();
            bool header = false;
            for (auto& p : profiles) {
                if (st == 1 && p == curSsid) continue;
                if (!header) { r.push_back(Menu::Header(L"Redes conhecidas")); header = true; }
                WifiNet n; n.ssid = p; n.profile = p; n.known = true; n.quality = 0;
                Row row = NetworkRow(n);
                row.wifi = -1; row.glyph = 0;
                r.push_back(row);
            }
        } else {
            std::vector<Row> known, other;
            for (auto& n : nets) {
                if (n.connected) {
                    if (n.ssid == s_wifiConnecting) s_wifiConnecting.clear();
                    Row cur = Menu::Sub(n.ssid, { Menu::Item(L"Desconectar", [](Row&) { Wifi_Disconnect(); }),
                                                  Menu::Item(L"Configurações da rede...", [](Row&) { OpenUri(L"ms-settings:network-wifi"); }) });
                    cur.wifi = n.quality > 66 ? 3 : n.quality > 33 ? 2 : 1; cur.lock = n.secured; cur.bold = true; cur.sub = L"Conectado";
                    r.push_back(Menu::Header(L"Rede atual"));
                    r.push_back(cur);
                    continue;
                }
                (n.known ? known : other).push_back(NetworkRow(n));
                if (known.size() + other.size() > 24) break;
            }
            if (!known.empty()) { r.push_back(Menu::Header(L"Redes conhecidas")); for (auto& k : known) r.push_back(k); }
            r.push_back(Menu::Header(L"Outras redes", nets.empty() ? L"procurando..." : L""));
            for (auto& o : other) r.push_back(o);
            if (other.empty() && !nets.empty()) r.push_back(Menu::Info(L"Nenhuma outra rede encontrada"));
        }
        r.push_back(Menu::Sep());
        r.push_back(Menu::Item(L"Configurações de Wi-Fi...", [](Row&) { OpenUri(L"ms-settings:network-wifi"); }));
        return r;
    };
}

// ------------------------------------------------------------------ Bluetooth
static std::vector<BtDev> s_bt;
static bool s_btLoaded = false;
static std::map<std::wstring, std::wstring> s_btBusy; // dispositivo -> "Conectando…" etc.

static void RefreshBt() {
    Bt_Devices([](std::vector<BtDev> d) { s_bt = d; s_btLoaded = true; Menu::Rebuild(); });
}

Menu::Builder BuildBluetoothMenu() {
    s_btLoaded = false;
    Radio_Refresh([] { Menu::Rebuild(); });
    RefreshBt();
    return [] {
        std::vector<Row> r;
        int st = Radio_State(RK_BT);
        r.push_back(Menu::Toggle(L"Bluetooth", st == 1, [](Row& row) { Radio_Set(RK_BT, row.on, [] { RefreshBt(); }); }));
        if (st == -1 && s_btLoaded && s_bt.empty()) r.push_back(Menu::Info(L"Nenhum adaptador encontrado"));
        r.push_back(Menu::Header(L"Dispositivos", s_btLoaded ? L"" : L"carregando..."));
        for (auto& d : s_bt) {
            std::wstring name = d.name; bool conn = d.connected; int major = d.major;
            Row row = Menu::Item(d.name, [name, conn, major](Row&) {
                if (Radio_State(RK_BT) == 0) Radio_Set(RK_BT, true, nullptr);
                s_btBusy[name] = conn ? L"Desconectando…" : L"Conectando…";
                Menu::Rebuild();
                Bt_AudioConnect(name, !conn, [name, conn, major](bool ok) {
                    if (!ok) {
                        // controles, teclados e mouses só se conectam quando o próprio dispositivo inicia a conexão
                        s_btBusy[name] = conn ? L"Desligue no próprio dispositivo"
                                              : (major == 5 ? L"Ligue o dispositivo para conectar" : L"Ligue o dispositivo e tente de novo");
                    }
                    Menu::Rebuild();
                    RunLater(2500, [] { RefreshBt(); });
                    RunLater(7000, [name] { s_btBusy.erase(name); RefreshBt(); });
                });
            });
            row.keepOpen = true;
            auto busy = s_btBusy.find(d.name);
            row.sub = busy != s_btBusy.end() ? busy->second : (d.connected ? L"Conectado" : L"Não conectado");
            row.bold = d.connected;
            row.glyph = 0xE702;
            r.push_back(row);
        }
        if (s_btLoaded && s_bt.empty()) r.push_back(Menu::Info(L"Nenhum dispositivo pareado"));
        r.push_back(Menu::Sep());
        r.push_back(Menu::Item(L"Parear novo dispositivo...", [](Row&) { OpenUri(L"ms-settings:bluetooth"); }));
        r.push_back(Menu::Item(L"Configurações de Bluetooth...", [](Row&) { OpenUri(L"ms-settings:bluetooth"); }));
        return r;
    };
}

// ------------------------------------------------------------------ som
Menu::Builder BuildSoundMenu() {
    return [] {
        std::vector<Row> r;
        bool muted = false; float v = Volume_Get(&muted);
        r.push_back(Menu::Header(L"Som", muted ? L"mudo" : Pct(v)));
        r.push_back(Menu::Slider(muted ? 0.0f : v, 1, [](Row& row) {
            Volume_Set(row.value);
            g_bar->vol = row.value; g_bar->muted = false; g_bar->Render();
        }));
        r.push_back(Menu::Toggle(L"Mudo", muted, [](Row&) { Volume_ToggleMute(); }));
        auto devs = Audio_Devices();
        if (!devs.empty()) {
            r.push_back(Menu::Sep());
            r.push_back(Menu::Header(L"Saída"));
            for (auto& d : devs) {
                std::wstring id = d.id;
                Row row = Menu::Item(d.name, [id](Row&) { Audio_SetDefault(id); });
                row.checked = d.isDefault;
                r.push_back(row);
            }
        }
        r.push_back(Menu::Sep());
        r.push_back(Menu::Item(L"Mixer de volume...", [](Row&) { OpenUri(L"ms-settings:apps-volume"); }));
        r.push_back(Menu::Item(L"Configurações de som...", [](Row&) { OpenUri(L"ms-settings:sound"); }));
        return r;
    };
}

// ------------------------------------------------------------------ energia
static std::vector<Row> PowerModeRows(bool keepOpen) {
    std::vector<Row> r;
    int pm = PowerMode_Get();
    if (pm < 0) return r;
    const wchar_t* names[] = { L"Melhor eficiência de energia", L"Equilibrado", L"Melhor desempenho" };
    for (int i = 0; i < 3; ++i) {
        Row row = Menu::Item(names[i], [i](Row&) { PowerMode_Set(i); });
        row.checked = pm == i; row.keepOpen = keepOpen;
        r.push_back(row);
    }
    return r;
}

Menu::Builder BuildBatteryMenu() {
    return [] {
        std::vector<Row> r;
        int pct, secs; bool chg, ac;
        GetBatteryDetail(pct, chg, ac, secs);
        r.push_back(Menu::Header(L"Bateria", pct >= 0 ? std::to_wstring(pct) + L"%" : L""));
        std::wstring state = chg ? L"Carregando" : ac ? L"Conectado à energia" : L"Usando a bateria";
        std::wstring left;
        if (!ac && secs > 0) {
            wchar_t b[48]; swprintf(b, 48, L"%dh %02dmin restantes", secs / 3600, (secs / 60) % 60); left = b;
        }
        r.push_back(Menu::Info(state, L"", left));
        auto pm = PowerModeRows(true);
        if (!pm.empty()) {
            r.push_back(Menu::Sep());
            r.push_back(Menu::Header(L"Modo de energia"));
            for (auto& x : pm) r.push_back(x);
        }
        r.push_back(Menu::Sep());
        r.push_back(Menu::Toggle(L"Porcentagem na barra", g_cfg.showBatteryPct, [](Row& row) {
            g_cfg.showBatteryPct = row.on; SaveConfig(); g_bar->Render();
        }));
        r.push_back(Menu::Item(L"Configurações de bateria...", [](Row&) { OpenUri(L"ms-settings:batterysaver"); }));
        return r;
    };
}

// ------------------------------------------------------------------ relógio / calendário
static int s_calOffset = 0;

Menu::Builder BuildClockMenu() {
    s_calOffset = 0;
    return [] {
        std::vector<Row> r;
        static const wchar_t* dias[] = { L"domingo", L"segunda-feira", L"terça-feira", L"quarta-feira", L"quinta-feira", L"sexta-feira", L"sábado" };
        static const wchar_t* meses[] = { L"janeiro", L"fevereiro", L"março", L"abril", L"maio", L"junho", L"julho", L"agosto", L"setembro", L"outubro", L"novembro", L"dezembro" };
        SYSTEMTIME st; GetLocalTime(&st);
        wchar_t buf[96];
        swprintf(buf, 96, L"%ls, %d de %ls de %d", dias[st.wDayOfWeek], st.wDay, meses[st.wMonth - 1], st.wYear);
        std::wstring head = buf; head[0] = towupper(head[0]);
        Row h = Menu::Info(head); h.bold = true;
        r.push_back(h);
        int m = st.wMonth - 1 + s_calOffset, y = st.wYear + (m >= 0 ? m / 12 : (m - 11) / 12);
        m = ((m % 12) + 12) % 12;
        Row cal; cal.type = Row::Calendar; cal.year = y; cal.month = m + 1;
        cal.act = [](Row& row) { s_calOffset += (int)row.value; };
        r.push_back(cal);
        if (s_calOffset != 0) {
            Row today = Menu::Item(L"Voltar para hoje", [](Row&) { s_calOffset = 0; });
            today.keepOpen = true;
            r.push_back(today);
        }
        r.push_back(Menu::Sep());
        r.push_back(Menu::Toggle(L"Mostrar segundos", g_cfg.showSeconds, [](Row& row) {
            g_cfg.showSeconds = row.on; SaveConfig(); g_bar->ArmClock(); g_bar->Render();
        }));
        r.push_back(Menu::Item(L"Ajustar data e hora...", [](Row&) { OpenUri(L"ms-settings:dateandtime"); }));
        return r;
    };
}

// ------------------------------------------------------------------ monitor de recursos
static std::vector<ProcStat> s_topCpu, s_topMem;
static int s_procTotal = 0;

Menu::Builder BuildResourceMenu() {
    Monitor_Processes(s_topCpu, s_topMem, s_procTotal); // primeira leitura (referência)
    return [] {
        std::vector<Row> r;
        Row cpu; cpu.type = Row::Graph; cpu.text = L"CPU"; cpu.right = Pct(g_res.cpu);
        cpu.graph = g_res.cpuHist; cpu.color = g_theme.accent;
        r.push_back(cpu);
        Row ram; ram.type = Row::Graph; ram.text = L"Memória";
        ram.right = Gb(g_res.ramUsed) + L" de " + Gb(g_res.ramTotal) + L" (" + Pct(g_res.ram) + L")";
        ram.graph = g_res.ramHist; ram.color = G::Color(255, 175, 82, 222);
        r.push_back(ram);
        r.push_back(Menu::Header(L"Maior uso de CPU"));
        for (auto& p : s_topCpu) {
            wchar_t b[16]; swprintf(b, 16, L"%.1f%%", p.cpu * 100); std::wstring s = b; std::replace(s.begin(), s.end(), L'.', L',');
            r.push_back(Menu::Info(p.name + (p.count > 1 ? L" (" + std::to_wstring(p.count) + L")" : L""), s));
        }
        r.push_back(Menu::Header(L"Maior uso de memória"));
        for (auto& p : s_topMem)
            r.push_back(Menu::Info(p.name + (p.count > 1 ? L" (" + std::to_wstring(p.count) + L")" : L""), Mb(p.mem)));
        r.push_back(Menu::Info(L"Processos em execução", std::to_wstring(s_procTotal)));
        r.push_back(Menu::Sep());
        auto pm = PowerModeRows(false);
        if (!pm.empty()) r.push_back(Menu::Sub(L"Modo de energia", pm));
        r.push_back(Menu::Toggle(L"Mostrar na barra", g_cfg.showMonitor, [](Row& row) {
            g_cfg.showMonitor = row.on; SaveConfig(); g_bar->ArmMonitor(); g_bar->Render();
        }));
        r.push_back(Menu::Item(L"Gerenciador de Tarefas", [](Row&) { OpenUri(L"taskmgr.exe"); }, L"Ctrl+Shift+Esc"));
        return r;
    };
}

void Resource_Tick() {
    Monitor_Processes(s_topCpu, s_topMem, s_procTotal);
    Menu::Rebuild();
}

// ------------------------------------------------------------------ ícones ocultos da bandeja
static std::wstring TrayName(TrayIcon* ic) {
    std::wstring t = ic->tip.substr(0, ic->tip.find(L'\n'));
    while (!t.empty() && (t.back() == L'\r' || t.back() == L' ')) t.pop_back();
    if (t.empty()) {
        t = ic->exe;
        if (t.size() > 4) t.resize(t.size() - 4);
        if (!t.empty()) t[0] = towupper(t[0]);
    }
    return t.empty() ? L"App" : t;
}

static void ClickTray(TrayIcon* ic, bool right) {
    POINT pt; GetCursorPos(&pt);
    for (TrayIcon* t : Tray_Visible()) if (t == ic) { Tray_Click(ic, right, pt); return; }
}

Menu::Builder BuildTrayOverflowMenu() {
    return [] {
        std::vector<Row> r;
        auto& hidden = g_bar->trayOverflow;
        r.push_back(Menu::Header(L"Ícones ocultos", hidden.empty() ? L"" : L"botão direito: opções"));
        for (TrayIcon* ic : hidden) {
            Row row = Menu::Item(TrayName(ic), [ic](Row&) { ClickTray(ic, false); });
            row.actRight = [ic](Row&) { ClickTray(ic, true); };
            row.passive = true; // o menu/janela do app abre no ponteiro e a bandeja continua aberta até clicar fora
            row.bmp = ic->bmp;
            r.push_back(row);
        }
        if (hidden.empty()) {
            r.push_back(Menu::Info(g_bar->trayShown.empty() ? L"Nenhum ícone de app recebido ainda" : L"Todos os ícones já estão na barra"));
        }
        r.push_back(Menu::Sep());
        Row reload = Menu::Item(L"Recarregar ícones da bandeja", [](Row&) { Tray_Rebroadcast(); RunLater(1500, [] { Menu::Rebuild(); }); });
        reload.keepOpen = true;
        r.push_back(reload);
        r.push_back(Menu::Item(L"Escolher quais ficam visíveis...", [](Row&) { OpenUri(L"ms-settings:taskbar"); }));
        return r;
    };
}

// ------------------------------------------------------------------ preferências do MacBar
static bool s_iconsDirty = false;

Menu::Builder BuildPrefsMenu() {
    return [] {
        std::vector<Row> r;
        auto radio = [](const wchar_t* text, bool checked, std::function<void()> fn) {
            Row row = Menu::Item(text, [fn](Row&) { fn(); });
            row.checked = checked; row.keepOpen = true;
            return row;
        };
        r.push_back(Menu::Header(L"Dock"));
        r.push_back(radio(L"Sempre visível", g_cfg.dockMode == 0, [] { Dock::SetMode(0); SaveConfig(); }));
        r.push_back(radio(L"Ocultar com janela maximizada", g_cfg.dockMode == 1, [] { Dock::SetMode(1); SaveConfig(); }));
        r.push_back(radio(L"Ocultar sempre", g_cfg.dockMode == 2, [] { Dock::SetMode(2); SaveConfig(); }));
        r.push_back(Menu::Info(L"Tamanho dos ícones", std::to_wstring(g_cfg.iconSize) + L" px"));
        r.push_back(Menu::Slider((g_cfg.iconSize - 32) / 48.0f, 0, [](Row& row) {
            g_cfg.iconSize = 32 + (int)std::lround(row.value * 48); s_iconsDirty = true;
            for (auto d : g_docks) d->Layout();
        }));
        r.push_back(Menu::Toggle(L"Ampliação", g_cfg.magnification > 1.01f, [](Row& row) {
            g_cfg.magnification = row.on ? 1.6f : 1.0f; s_iconsDirty = true;
        }));
        if (g_cfg.magnification > 1.01f) {
            r.push_back(Menu::Info(L"Ampliação máxima", Pct(g_cfg.magnification)));
            r.push_back(Menu::Slider((g_cfg.magnification - 1.1f) / 1.4f, 0, [](Row& row) {
                g_cfg.magnification = 1.1f + row.value * 1.4f; s_iconsDirty = true;
            }));
        }
        r.push_back(Menu::Toggle(L"Clique no app ativo minimiza", g_cfg.clickMinimizes, [](Row& row) { g_cfg.clickMinimizes = row.on; SaveConfig(); }));

        r.push_back(Menu::Sep());
        r.push_back(Menu::Header(L"Vários monitores", Monitors().size() > 1 ? std::to_wstring(Monitors().size()) + L" monitores" : L"1 monitor"));
        r.push_back(radio(L"Dock: mostrar ao encostar na borda", g_cfg.dockOthers == 1, [] { g_cfg.dockOthers = 1; SaveConfig(); RunLater(50, ReloadAll); }));
        r.push_back(radio(L"Dock: igual ao monitor principal", g_cfg.dockOthers == 2, [] { g_cfg.dockOthers = 2; SaveConfig(); RunLater(50, ReloadAll); }));
        r.push_back(radio(L"Dock: somente no principal", g_cfg.dockOthers == 0, [] { g_cfg.dockOthers = 0; SaveConfig(); RunLater(50, ReloadAll); }));
        r.push_back(Menu::Toggle(L"Espelhar a barra superior", g_cfg.barMirror, [](Row& row) { g_cfg.barMirror = row.on; SaveConfig(); RunLater(50, ReloadAll); }));

        r.push_back(Menu::Sep());
        r.push_back(Menu::Header(L"Barra superior"));
        r.push_back(Menu::Toggle(L"Monitor de CPU e RAM", g_cfg.showMonitor, [](Row& row) { g_cfg.showMonitor = row.on; SaveConfig(); g_bar->ArmMonitor(); g_bar->Render(); }));
        r.push_back(Menu::Toggle(L"Ícones da bandeja na barra", g_cfg.ownTray, [](Row& row) {
            g_cfg.ownTray = row.on; SaveConfig();
            if (row.on) Tray_Init(); else Tray_Shutdown();
            g_bar->Render();
        }));
        r.push_back(Menu::Toggle(L"Controle de som", g_cfg.showSound, [](Row& row) { g_cfg.showSound = row.on; SaveConfig(); g_bar->Render(); }));
        r.push_back(Menu::Toggle(L"Bateria", g_cfg.showBattery, [](Row& row) { g_cfg.showBattery = row.on; SaveConfig(); g_bar->RefreshStatus(); g_bar->Render(); }));
        r.push_back(Menu::Toggle(L"Relógio com segundos", g_cfg.showSeconds, [](Row& row) { g_cfg.showSeconds = row.on; SaveConfig(); g_bar->ArmClock(); g_bar->Render(); }));

        r.push_back(Menu::Sep());
        r.push_back(Menu::Header(L"Aparência"));
        r.push_back(radio(L"Automática (segue o Windows)", g_cfg.theme == 0, [] { g_cfg.theme = 0; SaveConfig(); ApplyAppearance(); }));
        r.push_back(radio(L"Clara", g_cfg.theme == 1, [] { g_cfg.theme = 1; SaveConfig(); ApplyAppearance(); }));
        r.push_back(radio(L"Escura", g_cfg.theme == 2, [] { g_cfg.theme = 2; SaveConfig(); ApplyAppearance(); }));
        r.push_back(Menu::Toggle(L"Transparência com desfoque", g_cfg.blur, [](Row& row) { g_cfg.blur = row.on; SaveConfig(); RunLater(50, ReloadAll); }));

        r.push_back(Menu::Sep());
        r.push_back(Menu::Header(L"Sistema"));
        r.push_back(Menu::Toggle(L"Iniciar com o Windows", StartupEnabled(), [](Row& row) { SetStartup(row.on); }));
        r.push_back(Menu::Toggle(L"Ocultar a barra de tarefas do Windows", g_cfg.hideTaskbar, [](Row& row) {
            g_cfg.hideTaskbar = row.on; SaveConfig();
            if (row.on) Taskbar_Hide(); else Taskbar_Restore();
        }));
        r.push_back(Menu::Toggle(L"Busca com Alt+Espaço", g_cfg.searchHotkey, [](Row& row) { g_cfg.searchHotkey = row.on; SaveConfig(); Search_Hotkey(row.on); }));
        r.push_back(Menu::Toggle(L"Modo eficiência (EcoQoS)", g_cfg.eco, [](Row& row) { g_cfg.eco = row.on; SaveConfig(); SetEcoQoS(row.on); }));

        r.push_back(Menu::Sep());
        r.push_back(Menu::Item(L"Editar arquivo de configuração...", [](Row&) { OpenUri(L"notepad.exe", L"\"" + ConfigPath() + L"\""); }));
        r.push_back(Menu::Item(L"Sobre o MacBar", [](Row&) { AboutBox(); }));
        r.push_back(Menu::Item(L"Sair do MacBar", [](Row&) { QuitApp(); }));
        return r;
    };
}

// Preferências: por padrão abre embaixo do logo; com `anchor`, abre junto de onde o usuário clicou.
int OpenPrefsAt(const RECT* anchor, int flags) {
    s_iconsDirty = false;
    RECT a{ g_mon.left + S(8), g_mon.top, g_mon.left + S(40), g_mon.top + S((float)g_cfg.barHeight) };
    if (anchor) a = *anchor; else flags = 0;
    int r = Menu::Track(BuildPrefsMenu(), a, flags, 300);
    if (s_iconsDirty) { SaveConfig(); for (auto d : g_docks) d->ReloadIcons(); }
    return r;
}
void OpenPrefs() { OpenPrefsAt(nullptr, 0); }
