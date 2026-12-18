// Dock: apps fixados + em execução, ampliação estilo macOS, indicadores, Lixeira, auto-ocultar.
#include "app.h"

namespace {
struct DM {
    float icon, gap, padX, padTop, padBottom, margin, radius, sepW, dockH, slot;
};
DM Metrics() {
    DM m;
    m.icon = SF((float)g_cfg.iconSize);
    m.gap = std::max(SF(4), m.icon * 0.12f);
    m.padX = SF(6);
    m.padTop = SF(6);
    m.padBottom = SF(9);
    m.margin = SF(5);
    m.radius = SF(g_cfg.iconSize * 0.33f + 3);
    m.sepW = SF(14);
    m.dockH = m.icon + m.padTop + m.padBottom;
    m.slot = m.icon + m.gap;
    return m;
}
const ULONGLONG kBounceMs = 1500;
}

static LRESULT CALLBACK DockProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_NCCREATE) SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW*)lp)->lpCreateParams);
    auto self = (Dock*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (self && self->hwnd == h) return self->Handle(m, wp, lp);
    if (self && self->edge == h) return self->HandleEdge(m, wp, lp);
    return DefWindowProcW(h, m, wp, lp);
}

static UINT s_shellMsg = 0;

void Dock::Create() {
    scale = mon.scale;
    ScaleScope ss(scale);
    DWORD ex = WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE;
    bg = nullptr; // sem janela de desfoque: o fundo é desenhado com transparência por pixel e cantos suavizados
    hwnd = CreatePopup(L"MacBarDock", DockProc, ex | WS_EX_ACCEPTFILES, bg, this);
    edge = CreatePopup(L"MacBarDockEdge", DockProc, ex, nullptr, this);
    DragAcceptFiles(hwnd, TRUE);
    ChangeWindowMessageFilterEx(hwnd, WM_DROPFILES, MSGFLT_ALLOW, nullptr);
    ChangeWindowMessageFilterEx(hwnd, WM_COPYDATA, MSGFLT_ALLOW, nullptr);
    ChangeWindowMessageFilterEx(hwnd, 0x0049 /*WM_COPYGLOBALDATA*/, MSGFLT_ALLOW, nullptr);
    s_shellMsg = RegisterWindowMessageW(L"SHELLHOOK");
    if (primary) RegisterShellHookWindow(hwnd); // o principal recebe os avisos do shell e repassa aos demais
    if (Mode() == 1) EvaluateSmartInit();
    wantHidden = HideCondition();
    hideT = wantHidden ? 1.0f : 0.0f;
    BuildFromConfig();
    Layout();
    SetTimer(hwnd, 3, 15000, nullptr); // verificação de segurança (barata)
    if (Mode() == 1) SetTimer(hwnd, 7, 500, nullptr); // estado de maximização da janela do topo
}

void Dock::Destroy() {
    Preview_Hide();
    AppBar_Remove(hwnd, appbar);
    if (primary) DeregisterShellHookWindow(hwnd);
    DestroyWindow(hwnd); if (bg) DestroyWindow(bg); DestroyWindow(edge);
    for (auto& it : items) delete it.icon;
    items.clear();
    surf.Free(); bgSurf.Free();
    hwnd = bg = edge = nullptr;
}

void Dock::Show(bool show) {
    bool dockVisible = show && hideT < 0.999f;
    if (bg) ShowWindow(bg, dockVisible ? SW_SHOWNA : SW_HIDE);
    ShowWindow(hwnd, dockVisible ? SW_SHOWNA : SW_HIDE);
    ShowWindow(edge, (show && HideCondition()) ? SW_SHOWNA : SW_HIDE);
    if (dockVisible) Render();
}

// Um app entrou/saiu da tela cheia neste monitor. Como no macOS, o Dock se esconde mas continua
// acessível: basta encostar o ponteiro na borda de baixo para ele subir por cima do app.
void Dock::OnFullscreenChanged() {
    peek = false;
    if (fullscreen) {
        SetTimer(hwnd, 9, 90, nullptr); // vigia a borda (não depende da ordem das janelas)
        RaiseEdge();
    } else KillTimer(hwnd, 9);
    Layout();
    UpdateHidden();
}

void Dock::RaiseEdge() {
    const RECT& r = mon.rc;
    SetWindowPos(edge, HWND_TOPMOST, r.left, r.bottom - 1, r.right - r.left, 1, SWP_NOACTIVATE);
}

void Dock::SetMode(int mode) {
    g_cfg.dockMode = std::clamp(mode, 0, 2);
    for (auto d : g_docks) d->ApplyMode();
}

void Dock::ApplyMode() {
    peek = false;
    if (Mode() == 1) { EvaluateSmartInit(); SetTimer(hwnd, 7, 500, nullptr); }
    else { KillTimer(hwnd, 7); maxCovered = false; }
    Layout();
    UpdateHidden();
}

bool Dock::HideCondition() const {
    int m = Mode();
    return fullscreen || m == 2 || (m == 1 && maxCovered);
}

// Decide se o Dock deve estar oculto agora e anima até lá.
void Dock::UpdateHidden() {
    bool cond = HideCondition();
    bool want = cond && !hover && !menuOpen && !peek && Preview_Dock() != this;
    ShowWindow(edge, cond ? SW_SHOWNA : SW_HIDE);
    if (want != wantHidden) { wantHidden = want; StartAnim(); }
}

void Dock::ScheduleSmart(UINT ms) { if (Mode() == 1) SetTimer(hwnd, 6, ms, nullptr); }

static bool CoversWork(HWND h, const RECT& wa) {
    if (IsZoomed(h)) return true;
    RECT r; if (!GetWindowRect(h, &r)) return false;
    const int tol = 8;
    return r.left <= wa.left + tol && r.top <= wa.top + tol && r.right >= wa.right - tol && r.bottom >= wa.bottom - tol;
}

// A janela "de verdade" mais ao topo NESTE monitor está maximizada (ou ocupa toda a área útil)?
static bool TopWindowMaximized(HMONITOR prim, HWND& topWin, RECT& workArea) {
    topWin = nullptr;
    MONITORINFO mi{ sizeof(mi) }; GetMonitorInfoW(prim, &mi);
    workArea = mi.rcWork;
    int monArea = (mi.rcMonitor.right - mi.rcMonitor.left) * (mi.rcMonitor.bottom - mi.rcMonitor.top);
    for (HWND h = GetTopWindow(nullptr); h; h = GetWindow(h, GW_HWNDNEXT)) {
        if (!IsWindowVisible(h) || IsIconic(h)) continue;
        LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
        if ((ex & WS_EX_TOOLWINDOW) && !(ex & WS_EX_APPWINDOW)) continue;
        if (ex & (WS_EX_NOACTIVATE | WS_EX_TRANSPARENT)) continue;
        if (IsOwnWindow(h) || IsDesktopOrShell(h) || Tray_IsOurs(h) || IsCloaked(h)) continue;
        RECT r; if (!GetWindowRect(h, &r) || r.right - r.left < 50 || r.bottom - r.top < 50) continue;
        if (MonitorFromWindow(h, MONITOR_DEFAULTTONULL) != prim) continue;
        bool zoomed = IsZoomed(h) != FALSE;
        if ((ex & WS_EX_TOPMOST) && !zoomed) {
            int area = (r.right - r.left) * (r.bottom - r.top);
            if (area < monArea * 0.5) continue; // widgets/vídeo flutuante "sempre visível"
        }
        topWin = h;
        return CoversWork(h, workArea);
    }
    return false;
}

void Dock::EvaluateSmart() {
    if (Mode() != 1) return;
    bool c = TopWindowMaximized(mon.h, topWin, workArea);
    if (c != maxCovered) { maxCovered = c; if (!c) peek = false; UpdateHidden(); }
}

void Dock::EvaluateSmartInit() { maxCovered = TopWindowMaximized(mon.h, topWin, workArea); }

void Dock::Layout() {
    ScaleScope ss(scale);
    const RECT& g_mon = mon.rc;
    DM m = Metrics();
    if (Mode() == 0) {
        RECT rc{ g_mon.left, g_mon.bottom - (LONG)std::ceil(m.dockH + m.margin + SF(3)), g_mon.right, g_mon.bottom };
        AppBar_Set(hwnd, ABE_BOTTOM, rc, appbar);
    } else AppBar_Remove(hwnd, appbar);
    // faixa de 1px na borda inferior para revelar o Dock oculto
    SetWindowPos(edge, HWND_TOPMOST, g_mon.left, g_mon.bottom - 1, g_mon.right - g_mon.left, 1, SWP_NOACTIVATE);
    Surface es; es.Ensure(g_mon.right - g_mon.left, 1);
    for (int i = 0; i < es.cw; ++i) ((DWORD*)es.bits)[i] = 0x01000000; // alpha 1: invisível mas recebe o mouse
    es.Present(edge, g_mon.left, g_mon.bottom - 1, g_mon.right - g_mon.left, 1);
    es.Free();
    ShowWindow(edge, HideCondition() ? SW_SHOWNA : SW_HIDE);
    if (bg) ShowWindow(bg, hideT < 0.999f ? SW_SHOWNA : SW_HIDE);
    ShowWindow(hwnd, hideT < 0.999f ? SW_SHOWNA : SW_HIDE);
    Render();
}

// ------------------------------------------------------------------ itens
static bool StartsWithI(const std::wstring& s, const wchar_t* p) {
    size_t n = wcslen(p);
    return s.size() >= n && _wcsnicmp(s.c_str(), p, n) == 0;
}
static bool EndsWithI(const std::wstring& s, const wchar_t* p) {
    size_t n = wcslen(p);
    return s.size() >= n && _wcsicmp(s.c_str() + s.size() - n, p) == 0;
}
static std::wstring Expand(const std::wstring& s) {
    wchar_t buf[2048]; DWORD n = ExpandEnvironmentStringsW(s.c_str(), buf, 2048);
    return (n && n < 2048) ? std::wstring(buf) : s;
}

static bool ParsePinned(const std::wstring& spec, DockItem& it) {
    it = DockItem{};
    it.pinned = true; it.pinSpec = spec;
    std::wstring s = Expand(spec);
    it.launch = s;
    if (StartsWithI(s, L"shell:AppsFolder\\")) {
        it.aumid = s.substr(17);
        IShellItem* si = nullptr;
        if (FAILED(SHCreateItemFromParsingName(s.c_str(), nullptr, IID_IShellItem, (void**)&si)) || !si) return false;
        si->Release();
        it.name = GetAppDisplayName(L"", it.aumid);
        return true;
    }
    DWORD attr = GetFileAttributesW(s.c_str());
    if (EndsWithI(s, L".lnk")) {
        if (attr == INVALID_FILE_ATTRIBUTES) return false;
        std::wstring t = ResolveLnk(s);
        if (EndsWithI(t, L".exe")) it.exeName = FileNameLower(t);
        size_t p = s.find_last_of(L"\\/");
        it.name = s.substr(p + 1, s.size() - p - 5);
        return true;
    }
    if (StartsWithI(s, L"shell:") || StartsWithI(s, L"::{") || (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY))) {
        it.folder = true;
        it.name = GetAppDisplayName(s, L"");
        return true;
    }
    if (attr == INVALID_FILE_ATTRIBUTES) return false;
    if (EndsWithI(s, L".exe")) it.exeName = FileNameLower(s);
    it.name = GetAppDisplayName(s, L"");
    return true;
}

void Dock::BuildFromConfig() {
    for (auto& it : items) delete it.icon;
    items.clear();
    for (auto& spec : g_cfg.pinned) {
        DockItem it;
        if (ParsePinned(spec, it)) items.push_back(std::move(it));
    }
    scanned = false; // reconstrução: não anima os itens que já estavam abertos
    DockItem sep; sep.separator = true; items.push_back(sep);
    DockItem trash; trash.trash = true; trash.name = L"Lixeira"; items.push_back(trash);
    Rescan();
}

static bool Matches(const DockItem& it, const WinInfo& w) {
    if (it.trash || it.separator || it.folder) return false;
    if (!it.exeName.empty() && it.exeName == w.exeName) return true;
    if (!it.aumid.empty() && !w.aumid.empty() && _wcsicmp(it.aumid.c_str(), w.aumid.c_str()) == 0) return true;
    return false;
}

std::vector<HWND> WindowsOfApp(const WinInfo& ref) {
    std::vector<HWND> r;
    if (ref.exeName.empty() && ref.aumid.empty()) return r;
    for (auto& w : EnumAppWindows()) {
        bool m = (!ref.exeName.empty() && ref.exeName == w.exeName) ||
                 (!ref.aumid.empty() && !w.aumid.empty() && _wcsicmp(ref.aumid.c_str(), w.aumid.c_str()) == 0);
        if (m) r.push_back(w.hwnd);
    }
    return r;
}

void Dock::Rescan() {
    KillTimer(hwnd, 2);
    if (menuOpen) { ScheduleRescan(500); return; } // não mexe na lista com um menu aberto
    auto wins = EnumAppWindows();
    for (auto& it : items) it.wins.clear();
    for (auto& w : wins) {
        DockItem* found = nullptr;
        for (auto& it : items) if (Matches(it, w)) { found = &it; break; }
        if (!found) {
            DockItem n;
            n.exeName = w.exeName;
            n.aumid = w.aumid;
            n.launch = !w.aumid.empty() ? L"shell:AppsFolder\\" + w.aumid : w.exePath;
            if (n.launch.empty()) continue;
            n.name = GetAppDisplayName(w.exePath, w.aumid);
            if (scanned) n.bornTick = GetTickCount64();
            size_t pos = items.size();
            for (size_t i = 0; i < items.size(); ++i) if (items[i].separator) { pos = i; break; }
            items.insert(items.begin() + pos, std::move(n));
            found = &items[pos];
        }
        found->wins.push_back(w.hwnd);
    }
    for (size_t i = 0; i < items.size();) {
        auto& it = items[i];
        if (!it.pinned && !it.trash && !it.separator && it.wins.empty()) { delete it.icon; items.erase(items.begin() + i); }
        else ++i;
    }
    if (hoverItem >= (int)items.size()) hoverItem = -1;
    bool anyBorn = false;
    for (auto& it : items) if (it.bornTick) anyBorn = true;
    scanned = true;
    Preview_Refresh();
    if (anyBorn) StartAnim(); else Render();
}

void Dock::ScheduleRescan(UINT ms) { SetTimer(hwnd, 2, ms, nullptr); }

void Dock::EnsureIcon(DockItem& it) {
    if (it.iconTried) return;
    it.iconTried = true;
    int px = (int)std::ceil(Metrics().icon * std::max(1.0f, g_cfg.magnification));
    if (it.trash) it.icon = LoadRecycleBinIcon(px, trashFull);
    else if (!it.aumid.empty()) it.icon = LoadIconBitmap(L"shell:AppsFolder\\" + it.aumid, px);
    else it.icon = LoadIconBitmap(it.launch, px);
}

void Dock::ReloadIcons() {
    ScaleScope ss(scale);
    for (auto& it : items) { delete it.icon; it.icon = nullptr; it.iconTried = false; }
    Layout();
}

void Dock::SyncPinned() {
    g_cfg.pinned.clear();
    for (auto& it : items) if (it.pinned && !it.trash && !it.separator) g_cfg.pinned.push_back(it.pinSpec.empty() ? it.launch : it.pinSpec);
    SavePinned();
}

// ------------------------------------------------------------------ layout + render
void Dock::ComputeLayout(float& bgL, float& bgW, float& bgTop, float& bgBottom) {
    const RECT& g_mon = mon.rc;
    DM m = Metrics();
    float bottom = g_mon.bottom - m.margin + EaseInOutCubic(hideT) * (m.dockH + m.margin + SF(4));
    bgBottom = bottom; bgTop = bottom - m.dockH;
    float M = std::max(1.0f, g_cfg.magnification);
    std::vector<float> base(items.size()), wid(items.size()), scale(items.size(), 1.0f), born(items.size(), 1.0f);
    float total = 0;
    ULONGLONG nowT = GetTickCount64();
    float magE = EaseInOutCubic(mag);
    for (size_t i = 0; i < items.size(); ++i) {
        if (items[i].bornTick) {
            float t = (float)(nowT - items[i].bornTick) / 320.0f;
            if (t >= 1.0f) items[i].bornTick = 0; else born[i] = std::max(0.02f, EaseOutCubic(t));
        }
        base[i] = (items[i].separator ? m.sepW : m.slot) * born[i];
        total += base[i];
    }
    float center = (g_mon.left + g_mon.right) / 2.0f;
    float baseLeft = center - total / 2.0f;
    bool magOn = M > 1.01f && mag > 0.001f;
    float acc = baseLeft;
    for (size_t i = 0; i < items.size(); ++i) {
        float c = acc + base[i] / 2; acc += base[i];
        if (magOn && !items[i].separator) {
            float d = std::fabs(mouseX - c) / m.slot, R = 2.6f;
            float f = d < R ? (std::cos(3.14159265f * d / R) + 1) / 2 : 0;
            scale[i] = 1 + (M - 1) * f * magE;
        }
        wid[i] = base[i] * scale[i];
        if (items[i].separator) continue;
    }
    float left = baseLeft;
    if (magOn) {
        float u = std::clamp(mouseX - baseLeft, 0.0f, total);
        float ab = 0, aw = 0, X = 0;
        for (size_t i = 0; i < items.size(); ++i) {
            if (ab + base[i] >= u || i + 1 == items.size()) { X = aw + (u - ab) / base[i] * wid[i]; break; }
            ab += base[i]; aw += wid[i];
        }
        left = baseLeft + u - X;
    }
    float x = left, sum = 0;
    for (size_t i = 0; i < items.size(); ++i) {
        items[i].lx = x; items[i].lw = wid[i]; items[i].size = m.icon * scale[i] * born[i];
        x += wid[i]; sum += wid[i];
    }
    bgL = left - m.padX; bgW = sum + m.padX * 2;
}

static float BounceOffset(DockItem& it, ULONGLONG now) {
    if (!it.bounceStart) return 0;
    ULONGLONG t = now - it.bounceStart;
    bool done = t >= kBounceMs * 3 || (t >= kBounceMs && !it.wins.empty());
    if ((done && (t % 500) < 60) || t >= kBounceMs * 3 + 500) { it.bounceStart = 0; return 0; }
    float ph = (float)(t % 500) / 500.0f;
    float decay = 1.0f - 0.18f * (float)(t / 500);   // cada salto é um pouco menor, como no macOS
    return SF(18) * 4.0f * ph * (1.0f - ph) * std::max(0.4f, decay); // parábola: sobe rápido, "cai" com gravidade
}

void Dock::Render() {
    if (!hwnd || items.empty()) return;
    ScaleScope ss(scale);
    const RECT& g_mon = mon.rc;
    if (hideT >= 0.999f && wantHidden) return;
    DM m = Metrics();
    float bgL, bgW, bgTop, bgBottom;
    ComputeLayout(bgL, bgW, bgTop, bgBottom);
    ULONGLONG now = GetTickCount64();

    // ícones e área envolvente
    float minTop = bgTop;
    std::vector<float> iy(items.size());
    for (size_t i = 0; i < items.size(); ++i) {
        auto& it = items[i];
        if (it.separator) continue;
        EnsureIcon(it);
        iy[i] = bgBottom - m.padBottom - it.size - BounceOffset(it, now);
        minTop = std::min(minTop, iy[i]);
    }
    // etiqueta com o nome
    std::wstring label; G::RectF lr;
    if (hover && !dragging && hoverItem >= 0 && hoverItem < (int)items.size() && !items[hoverItem].separator && !menuOpen && !(Preview_Dock() == this && Preview_Item() == hoverItem)) {
        auto& it = items[hoverItem];
        label = it.name;
        float tw = TextWidth(label, g_fonts.text);
        float lw = tw + SF(22), lh = SF(25);
        float cx = it.lx + it.lw / 2;
        float lx = std::clamp(cx - lw / 2, (float)g_mon.left + SF(4), (float)g_mon.right - lw - SF(4));
        lr = G::RectF(lx, iy[hoverItem] - SF(10) - lh, lw, lh);
        minTop = std::min(minTop, lr.Y);
    }
    float L = bgL, R = bgL + bgW;
    if (!label.empty()) { L = std::min(L, lr.X); R = std::max(R, lr.X + lr.Width); }
    int wx = (int)std::floor(L) - 2, wy = (int)std::floor(minTop) - 2;
    int ww = (int)std::ceil(R) + 2 - wx, wh = (int)std::ceil(bgBottom) + 2 - wy;
    if (ww <= 0 || wh <= 0) return;
    if (!surf.Ensure(ww, wh)) return;
    surf.Clear(ww, wh);
    G::Bitmap* bmp = surf.Wrap(ww, wh);
    {
        G::Graphics g(bmp);
        SetupGraphics(g);
        g.TranslateTransform((float)-wx, (float)-wy);
        // área "invisível" (alpha 1) acima do Dock enquanto ampliado: evita perder o hover entre ícones
        if (mag > 0.01f) {
            G::SolidBrush hit(G::Color(1, 0, 0, 0));
            g.FillRectangle(&hit, bgL + m.radius, minTop, bgW - m.radius * 2, bgTop - minTop); // não toca os cantos arredondados
        }
        // fundo
        FillRoundRect(g, g_theme.dockTint, bgL, bgTop, bgW, m.dockH, m.radius);
        StrokeRoundRect(g, g_theme.dockBorderOuter, SF(1), bgL - SF(0.5f), bgTop - SF(0.5f), bgW + SF(1), m.dockH + SF(1), m.radius + SF(0.5f));
        StrokeRoundRect(g, g_theme.dockBorder, SF(1), bgL + SF(0.5f), bgTop + SF(0.5f), bgW - SF(1), m.dockH - SF(1), m.radius - SF(0.5f));
        // itens
        for (size_t i = 0; i < items.size(); ++i) {
            auto& it = items[i];
            if (it.separator) {
                G::Pen p(g_theme.sep, std::max(1.0f, SF(1)));
                float cx = it.lx + it.lw / 2;
                g.DrawLine(&p, cx, bgTop + SF(10), cx, bgBottom - SF(10));
                continue;
            }
            float ix = it.lx + (it.lw - it.size) / 2;
            if (it.icon) {
                g.DrawImage(it.icon, G::RectF(ix, iy[i], it.size, it.size));
            } else {
                FillRoundRect(g, G::Color(255, 120, 120, 128), ix + it.size * 0.06f, iy[i] + it.size * 0.06f, it.size * 0.88f, it.size * 0.88f, it.size * 0.22f);
                std::wstring ch = it.name.empty() ? L"?" : it.name.substr(0, 1);
                DrawTextCentered(g, ch, g_fonts.bold, G::Color(255, 255, 255, 255), ix, iy[i], it.size, it.size);
            }
            if (!it.wins.empty()) {
                float d = SF(4.2f), cx = it.lx + it.lw / 2, cy = bgBottom - SF(4.3f);
                G::SolidBrush b(g_theme.dot);
                g.FillEllipse(&b, cx - d / 2, cy - d / 2, d, d);
            }
        }
        // etiqueta
        if (!label.empty()) {
            FillRoundRect(g, g_theme.labelBg, lr.X, lr.Y, lr.Width, lr.Height, SF(7));
            StrokeRoundRect(g, g_theme.dark ? G::Color(50, 255, 255, 255) : G::Color(40, 0, 0, 0), SF(1), lr.X, lr.Y, lr.Width, lr.Height, SF(7));
            DrawTextCentered(g, label, g_fonts.text, g_theme.labelText, lr.X, lr.Y, lr.Width, lr.Height);
        }
    }
    delete bmp;
    surf.Present(hwnd, wx, wy, ww, wh);
    winRc = RECT{ wx, wy, wx + ww, wy + wh };

    // janela de desfoque com região arredondada
    if (bg) {
        RECT nr{ (LONG)std::lround(bgL), (LONG)std::lround(bgTop), (LONG)std::lround(bgL + bgW), (LONG)std::lround(bgBottom) };
        int bw = nr.right - nr.left, bh = nr.bottom - nr.top;
        bool sizeChanged = (bw != bgRc.right - bgRc.left) || (bh != bgRc.bottom - bgRc.top);
        if (sizeChanged) {
            bgSurf.Ensure(bw, bh);
            for (int yy = 0; yy < bh; ++yy) {
                DWORD* row = (DWORD*)(bgSurf.bits + (size_t)yy * bgSurf.cw * 4);
                for (int xx = 0; xx < bw; ++xx) row[xx] = 0x01000000;
            }
        }
        bgSurf.Present(bg, nr.left, nr.top, bw, bh);
        if (sizeChanged) {
            int r = (int)std::lround(m.radius * 2);
            SetWindowRgn(bg, CreateRoundRectRgn(0, 0, bw + 1, bh + 1, r, r), TRUE);
        }
        bgRc = nr;
    }
    lastRender = GetTickCount64();
}

void Dock::RequestRender() {
    if (animating) return; // o timer de animação vai renderizar
    if (GetTickCount64() - lastRender >= 12) Render();
    else SetTimer(hwnd, 5, 12, nullptr);
}

void Dock::StartAnim() {
    if (animating) return;
    animating = true;
    QueryPerformanceCounter(&lastTick);
    if (hideT >= 0.999f && !wantHidden) { // vai aparecer
        if (bg) ShowWindow(bg, SW_SHOWNA);
        ShowWindow(hwnd, SW_SHOWNA);
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    SetTimer(hwnd, 1, 10, nullptr);
}

int Dock::ItemAt(float sx, float sy) {
    (void)sy;
    for (int i = 0; i < (int)items.size(); ++i)
        if (sx >= items[i].lx && sx < items[i].lx + items[i].lw) return i;
    return -1;
}

// ------------------------------------------------------------------ ações
void Dock::LaunchItem(DockItem& it) {
    ShellExecuteW(nullptr, nullptr, it.launch.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    it.bounceStart = GetTickCount64();
    StartAnim();
}

void Dock::Click(int i) {
    Preview_Hide();
    KillTimer(hwnd, 8);
    if (i < 0 || i >= (int)items.size()) return;
    DockItem& it = items[i];
    if (it.separator) return;
    if (it.trash) { OpenUri(L"shell:RecycleBinFolder"); return; }
    if (it.folder) { OpenUri(it.launch); return; }
    if (GetKeyState(VK_SHIFT) < 0 || it.wins.empty()) { LaunchItem(it); return; }
    HWND fg = GetForegroundWindow();
    HWND fgRoot = fg ? GetAncestor(fg, GA_ROOTOWNER) : nullptr;
    bool active = std::find(it.wins.begin(), it.wins.end(), fg) != it.wins.end() ||
                  std::find(it.wins.begin(), it.wins.end(), fgRoot) != it.wins.end();
    if (active) {
        if (g_cfg.clickMinimizes) { for (HWND w : it.wins) ShowWindowAsync(w, SW_MINIMIZE); }
        else if (it.wins.size() > 1) ActivateWindow(it.wins.back()); // alterna entre as janelas
        return;
    }
    bool allMin = true;
    for (HWND w : it.wins) if (!IsIconic(w)) { allMin = false; break; }
    if (allMin) { ActivateWindow(it.wins.front()); return; }
    for (auto w = it.wins.rbegin(); w != it.wins.rend(); ++w) if (!IsIconic(*w)) ActivateWindow(*w);
}

void Dock::ShowPreviewFor(int i) {
    if (i < 0 || i >= (int)items.size() || items[i].wins.empty() || menuOpen) return;
    ScaleScope ss(scale);
    const RECT& g_mon = mon.rc;
    DockItem& it = items[i];
    DM m = Metrics();
    float bottom = g_mon.bottom - m.margin + EaseInOutCubic(hideT) * (m.dockH + m.margin + SF(4));
    float top = bottom - m.padBottom - it.size;
    RECT anchor{ (LONG)it.lx, (LONG)top, (LONG)(it.lx + it.lw), (LONG)bottom };
    std::wstring launch = it.launch, name = it.name;
    EnsureIcon(it);
    // a lista é consultada de novo a cada atualização (janelas abertas/fechadas enquanto o pop-up está visível)
    Dock* self = this;
    Preview_Show(this, i, [self, launch, name]() -> std::vector<HWND> {
        if (std::find(g_docks.begin(), g_docks.end(), self) == g_docks.end()) return {};
        for (auto& d : self->items) if (d.launch == launch && d.name == name) return d.wins;
        return {};
    }, anchor, it.icon, name);
    Render();
}

void Dock::OnPreviewHidden() {
    if (HideCondition() && !hover && !menuOpen) SetTimer(hwnd, 4, 700, nullptr);
    if (!animating) Render();
}

void Dock::ContextMenu(int i) {
    ScaleScope ss(scale);
    const RECT& g_mon = mon.rc;
    Preview_Hide();
    KillTimer(hwnd, 8);
    using Menu::Row;
    DockItem* it = (i >= 0 && i < (int)items.size()) ? &items[i] : nullptr;
    DockItem snap = it ? *it : DockItem{};
    snap.icon = nullptr;
    int idx = i;
    Menu::Builder b = [this, snap, idx]() {
        std::vector<Row> r;
        if (snap.trash) {
            r.push_back(Menu::Item(L"Abrir", [](Row&) { OpenUri(L"shell:RecycleBinFolder"); }));
            Row e = Menu::Item(L"Esvaziar Lixeira", [this](Row&) {
                SHEmptyRecycleBinW(nullptr, nullptr, 0);
                for (auto& t : items) if (t.trash) { delete t.icon; t.icon = nullptr; t.iconTried = false; }
                Render();
            });
            e.enabled = trashFull;
            r.push_back(e);
            return r;
        }
        if (idx < 0 || snap.separator) {
            auto radio = [](const wchar_t* t, bool c, int mode) {
                Row row = Menu::Item(t, [mode](Row&) { Dock::SetMode(mode); SaveConfig(); });
                row.checked = c; return row;
            };
            if (primary || g_cfg.dockOthers == 2) {
                r.push_back(radio(L"Sempre visível", g_cfg.dockMode == 0, 0));
                r.push_back(radio(L"Ocultar com janela maximizada", g_cfg.dockMode == 1, 1));
                r.push_back(radio(L"Ocultar sempre", g_cfg.dockMode == 2, 2));
            } else {
                auto others = [](const wchar_t* t, bool c, int v) {
                    Row row = Menu::Item(t, [v](Row&) { g_cfg.dockOthers = v; SaveConfig(); RunLater(30, ReloadAll); });
                    row.checked = c; return row;
                };
                r.push_back(others(L"Mostrar ao encostar na borda", g_cfg.dockOthers == 1, 1));
                r.push_back(others(L"Igual ao monitor principal", g_cfg.dockOthers == 2, 2));
                r.push_back(others(L"Somente no monitor principal", g_cfg.dockOthers == 0, 0));
            }
            r.push_back(Menu::Sep());
            Row mg = Menu::Item(L"Ampliação", [](Row&) { g_cfg.magnification = g_cfg.magnification > 1.01f ? 1.0f : 1.6f; SaveConfig(); for (auto d : g_docks) d->ReloadIcons(); });
            mg.checked = g_cfg.magnification > 1.01f; r.push_back(mg);
            r.push_back(Menu::Sep());
            r.push_back(Menu::Item(L"Preferências do Dock...", [this](Row&) {
                POINT c; GetCursorPos(&c);
                RECT a{ c.x - 4, c.y - 4, c.x + 4, c.y + 4 };
                RunLater(30, [a] { OpenPrefsAt(&a, Menu::UP | Menu::CENTER); });
            }));
            return r;
        }
        HWND fgw = GetForegroundWindow();
        for (size_t k = 0; k < snap.wins.size() && k < 40; ++k) {
            HWND w = snap.wins[k];
            Row row = Menu::Item(WindowTitle(w), [w](Row&) { ActivateWindow(w); });
            row.checked = w == fgw;
            r.push_back(row);
        }
        if (!snap.wins.empty()) r.push_back(Menu::Sep());
        r.push_back(Menu::Item(snap.wins.empty() || snap.folder ? L"Abrir" : L"Nova janela", [this, idx](Row&) {
            if (idx < (int)items.size()) LaunchItem(items[idx]);
        }));
        Row pin = Menu::Item(L"Manter no Dock", [this, idx](Row&) {
            if (idx >= (int)items.size()) return;
            DockItem& d = items[idx];
            d.pinned = !d.pinned;
            if (d.pinned && d.pinSpec.empty()) d.pinSpec = d.launch;
            SyncPinned();
            Rescan();
            for (auto d : g_docks) if (d != this) d->BuildFromConfig(); // mantém os Docks dos outros monitores iguais
        });
        pin.checked = snap.pinned;
        r.push_back(pin);
        if (snap.aumid.empty() && _wcsnicmp(snap.launch.c_str(), L"shell:", 6) != 0) {
            std::wstring path = snap.launch;
            r.push_back(Menu::Item(L"Mostrar no Explorador", [path](Row&) {
                wchar_t buf[2048]; ExpandEnvironmentStringsW(path.c_str(), buf, 2048);
                OpenUri(L"explorer.exe", L"/select,\"" + std::wstring(buf) + L"\"");
            }));
        }
        if (!snap.wins.empty()) {
            std::vector<HWND> wins = snap.wins; std::wstring name = snap.name;
            r.push_back(Menu::Sep());
            r.push_back(Menu::Item(L"Encerrar", [wins](Row&) { for (HWND w : wins) PostMessageW(w, WM_SYSCOMMAND, SC_CLOSE, 0); }));
            r.push_back(Menu::Item(L"Forçar encerramento", [wins, name](Row&) {
                if (!ConfirmBox((L"Forçar o encerramento de " + name + L"? Alterações não salvas serão perdidas.").c_str())) return;
                std::vector<DWORD> pids;
                for (HWND w : wins) { WinInfo wi; GetWindowInfoEx(w, wi); if (std::find(pids.begin(), pids.end(), wi.pid) == pids.end()) pids.push_back(wi.pid); }
                for (DWORD pid : pids) if (HANDLE hp = OpenProcess(PROCESS_TERMINATE, FALSE, pid)) { TerminateProcess(hp, 1); CloseHandle(hp); }
            }));
        }
        return r;
    };
    // recolhe a ampliação de imediato (sem animar durante o menu)
    menuOpen = true; hover = false; hoverItem = -1; mag = 0;
    KillTimer(hwnd, 1); animating = false;
    Render();
    DM dm = Metrics();
    float cx = it ? it->lx + it->lw / 2 : (float)(winRc.left + winRc.right) / 2;
    float top = g_mon.bottom - dm.margin - dm.dockH;
    RECT anchor{ (LONG)(cx - dm.icon / 2), (LONG)top, (LONG)(cx + dm.icon / 2), (LONG)(top + dm.dockH) };
    // clicar em outro ícone do Dock com este menu aberto fecha o menu e já vale (botão direito abre o menu do outro)
    Menu::BarPass = [this](POINT p) { HWND w = WindowFromPoint(p); return w && w == hwnd; };
    Menu::Track(b, anchor, Menu::UP | Menu::CENTER, 0);
    menuOpen = false;
    StartAnim();
    if (HideCondition()) SetTimer(hwnd, 4, 900, nullptr);
}

// ------------------------------------------------------------------ mensagens
LRESULT Dock::HandleEdge(UINT m, WPARAM wp, LPARAM lp) {
    ScaleScope ss(scale);
    if (m == WM_MOUSEMOVE && wantHidden) { // mouse encostou na borda inferior
        peek = true;
        SetTimer(hwnd, 4, 1200, nullptr); // se o mouse não entrar no Dock, ele volta a se esconder
        UpdateHidden();
        return 0;
    }
    if (m == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcW(edge, m, wp, lp);
}

LRESULT Dock::Handle(UINT m, WPARAM wp, LPARAM lp) {
    ScaleScope ss(scale);
    if (m == s_shellMsg && s_shellMsg) {
        UINT code = (UINT)wp;
        if (code == 0x8006 /*HSHELL_FLASH*/) {
            for (auto d : g_docks)
                for (auto& it : d->items)
                    if (std::find(it.wins.begin(), it.wins.end(), (HWND)lp) != it.wins.end()) { it.bounceStart = GetTickCount64(); d->StartAnim(); }
            return 0;
        }
        switch (code & 0x7FFF) {
        case HSHELL_WINDOWCREATED: case HSHELL_WINDOWDESTROYED: case HSHELL_WINDOWACTIVATED: case 13 /*REPLACED*/:
            for (auto d : g_docks) { d->ScheduleRescan(); d->ScheduleSmart(); }
        }
        return 0;
    }
    switch (m) {
    case WM_MOUSEMOVE: {
        POINT pt; GetCursorPos(&pt);
        if (!hover) {
            hover = true;
            TRACKMOUSEEVENT t{ sizeof(t), TME_LEAVE, hwnd, 0 };
            TrackMouseEvent(&t);
            KillTimer(hwnd, 4);
            if (HideCondition()) peek = true;
            bool full = false; SHQUERYRBINFO qi{ sizeof(qi) };
            if (SUCCEEDED(SHQueryRecycleBinW(nullptr, &qi))) full = qi.i64NumItems > 0;
            if (full != trashFull) for (auto& t2 : items) if (t2.trash) { delete t2.icon; t2.icon = nullptr; t2.iconTried = false; }
            if (g_cfg.magnification > 1.01f) StartAnim();
        }
        mouseX = (float)pt.x;
        if (pressItem >= 0 && (wp & MK_LBUTTON)) { // arrastando um item fixado
            if (!dragging && (std::abs(pt.x - pressPt.x) > 6 || std::abs(pt.y - pressPt.y) > 6)) {
                dragging = true; Preview_Hide(); KillTimer(hwnd, 8);
                StartAnim();
            }
            if (dragging) {
                int j = ItemAt((float)pt.x, (float)pt.y);
                if (j >= 0 && j != pressItem && items[j].pinned && !items[j].separator && !items[j].trash) {
                    DockItem tmp = std::move(items[pressItem]);
                    items.erase(items.begin() + pressItem);
                    items.insert(items.begin() + j, std::move(tmp));
                    pressItem = j;
                }
                hoverItem = pressItem;
                Render();
                return 0;
            }
        }
        int hi = ItemAt((float)pt.x, (float)pt.y);
        if (hi != hoverItem) {
            KillTimer(hwnd, 8);
            bool hasWins = hi >= 0 && !items[hi].separator && !items[hi].trash && !items[hi].wins.empty();
            if (hasWins) {
                if (Preview_Dock() == this) ShowPreviewFor(hi);  // já aberta: troca na hora
                else SetTimer(hwnd, 8, 420, nullptr);            // espera um instante antes de abrir
            } else if (Preview_Dock() == this) Preview_ScheduleHide(250);
        } else if (Preview_Dock() == this && Preview_Item() == hi) Preview_KeepAlive();
        hoverItem = hi;
        RequestRender();
        return 0;
    }
    case WM_MOUSELEAVE:
        hover = false; hoverItem = -1;
        KillTimer(hwnd, 8);
        if (Preview_Dock() == this) Preview_ScheduleHide(350); // dá tempo de levar o ponteiro até a pré-visualização
        StartAnim();
        if (HideCondition() && !menuOpen && Preview_Dock() != this) SetTimer(hwnd, 4, 700, nullptr);
        if (!animating) Render();
        return 0;
    case WM_LBUTTONDOWN: {
        POINT pt; GetCursorPos(&pt);
        pressItem = ItemAt((float)pt.x, (float)pt.y);
        pressPt = pt; dragging = false;
        if (pressItem >= 0 && items[pressItem].pinned && !items[pressItem].separator && !items[pressItem].trash) SetCapture(hwnd);
        else pressItem = -1;
        return 0;
    }
    case WM_CAPTURECHANGED:
        if (dragging) { dragging = false; pressItem = -1; StartAnim(); }
        return 0;
    case WM_LBUTTONUP: {
        POINT pt; GetCursorPos(&pt);
        bool wasDrag = dragging; int pi = pressItem;
        if (GetCapture() == hwnd) { dragging = false; ReleaseCapture(); }
        dragging = false; pressItem = -1;
        if (wasDrag && pi >= 0 && pi < (int)items.size()) {
            DM dm = Metrics();
            bool out = pt.y < mon.rc.bottom - (LONG)(dm.dockH + dm.margin + SF(70)); // solto bem acima do Dock: remove
            if (out) items[pi].pinned = false;
            SyncPinned();
            if (out) Rescan();
            for (auto d : g_docks) if (d != this) d->BuildFromConfig();
            StartAnim();
            return 0;
        }
        int i = ItemAt((float)pt.x, (float)pt.y);
        Click(i);
        RequestRender();
        return 0;
    }
    case WM_MBUTTONUP: {
        POINT pt; GetCursorPos(&pt);
        int i = ItemAt((float)pt.x, (float)pt.y);
        if (i >= 0 && !items[i].separator && !items[i].trash) LaunchItem(items[i]);
        return 0;
    }
    case WM_RBUTTONUP: {
        POINT pt; GetCursorPos(&pt);
        ContextMenu(ItemAt((float)pt.x, (float)pt.y));
        return 0;
    }
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_DROPFILES: {
        HDROP hd = (HDROP)wp;
        POINT cp; DragQueryPoint(hd, &cp);
        int i = ItemAt((float)(winRc.left + cp.x), (float)(winRc.top + cp.y));
        UINT n = DragQueryFileW(hd, 0xFFFFFFFF, nullptr, 0);
        std::vector<std::wstring> files;
        for (UINT k = 0; k < n; ++k) { wchar_t f[MAX_PATH * 2]; if (DragQueryFileW(hd, k, f, MAX_PATH * 2)) files.push_back(f); }
        DragFinish(hd);
        if (i < 0 || files.empty()) return 0;
        DockItem& it = items[i];
        if (it.trash) {
            std::wstring list; for (auto& f : files) { list += f; list.push_back(L'\0'); } list.push_back(L'\0');
            SHFILEOPSTRUCTW op{}; op.wFunc = FO_DELETE; op.pFrom = list.c_str(); op.fFlags = FOF_ALLOWUNDO;
            SHFileOperationW(&op);
            delete it.icon; it.icon = nullptr; it.iconTried = false;
            Render();
        } else if (!it.separator && it.aumid.empty() && !it.folder) {
            std::wstring args; for (auto& f : files) { args += L"\"" + f + L"\" "; }
            ShellExecuteW(nullptr, nullptr, Expand(it.launch).c_str(), args.c_str(), nullptr, SW_SHOWNORMAL);
            it.bounceStart = GetTickCount64(); StartAnim();
        } else if (it.folder) {
            std::wstring list; for (auto& f : files) { list += f; list.push_back(L'\0'); } list.push_back(L'\0');
            std::wstring to = Expand(it.launch); to.push_back(L'\0');
            SHFILEOPSTRUCTW op{}; op.wFunc = FO_COPY; op.pFrom = list.c_str(); op.pTo = to.c_str(); op.fFlags = FOF_ALLOWUNDO;
            SHFileOperationW(&op);
        }
        return 0;
    }
    case WM_TIMER:
        switch (wp) {
        case 1: { // animação
            LARGE_INTEGER now, fr; QueryPerformanceCounter(&now); QueryPerformanceFrequency(&fr);
            float dt = std::min(0.05f, (float)(now.QuadPart - lastTick.QuadPart) / fr.QuadPart);
            lastTick = now;
            float tMag = (hover && !menuOpen && !dragging && g_cfg.magnification > 1.01f) ? 1.0f : 0.0f;
            float sp = dt / 0.14f;
            mag = mag < tMag ? std::min(tMag, mag + sp) : std::max(tMag, mag - sp);
            float tHide = wantHidden ? 1.0f : 0.0f;
            float hs = dt / 0.2f;
            hideT = hideT < tHide ? std::min(tHide, hideT + hs) : std::max(tHide, hideT - hs);
            bool bouncing = false;
            for (auto& it : items) if (it.bounceStart || it.bornTick) bouncing = true;
            if (hideT >= 0.999f && wantHidden) {
                if (bg) ShowWindow(bg, SW_HIDE);
                ShowWindow(hwnd, SW_HIDE);
            } else Render();
            if (mag == tMag && hideT == tHide && !bouncing) { KillTimer(hwnd, 1); animating = false; Render(); }
            return 0;
        }
        case 2: Rescan(); return 0;
        case 3: Rescan(); return 0;
        case 4:
            KillTimer(hwnd, 4);
            if (!hover && !menuOpen && Preview_Dock() != this) { peek = false; UpdateHidden(); }
            return 0;
        case 6: KillTimer(hwnd, 6); EvaluateSmart(); return 0;
        case 8: KillTimer(hwnd, 8); if (hover && hoverItem >= 0) ShowPreviewFor(hoverItem); return 0;
        case 7: // verificação barata: a mesma janela do topo mudou de estado (maximizar/restaurar não gera evento)?
            if (Mode() == 1) {
                if (!topWin || !IsWindow(topWin) || !IsWindowVisible(topWin) || IsIconic(topWin)) EvaluateSmart();
                else if (CoversWork(topWin, workArea) != maxCovered) EvaluateSmart();
            }
            return 0;
        case 5: KillTimer(hwnd, 5); Render(); return 0;
        case 9: { // tela cheia: ponteiro na borda de baixo deste monitor revela o Dock
            if (!fullscreen) { KillTimer(hwnd, 9); return 0; }
            POINT pt; GetCursorPos(&pt);
            RaiseEdge();
            if (wantHidden && pt.x >= mon.rc.left && pt.x < mon.rc.right && pt.y >= mon.rc.bottom - 2 && pt.y < mon.rc.bottom + 1) {
                peek = true;
                SetTimer(hwnd, 4, 1200, nullptr);
                UpdateHidden();
            }
            return 0;
        }
        }
        return 0;
    case WM_APP_APPBAR:
        if (wp == ABN_FULLSCREENAPP) UpdateFullscreen(); // reavalia todos os monitores
        return 0;
    }
    return DefWindowProcW(hwnd, m, wp, lp);
}
