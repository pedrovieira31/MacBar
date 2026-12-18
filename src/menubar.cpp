// Barra superior: logo + app ativo + menus | bandeja, monitor, som, rede, bateria, busca, central de controle, relógio.
#include "app.h"

static UINT s_msgTaskbarCreated = 0;
static int s_openKind = -1;
static int s_trayPress = -1;
static const wchar_t* kGeneric[] = { L"Arquivo", L"Editar", L"Visualizar", L"Janela", L"Ajuda" };

static LRESULT CALLBACK BarProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_NCCREATE) SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW*)lp)->lpCreateParams);
    auto self = (MenuBar*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (self && self->hwnd) return self->Handle(m, wp, lp);
    return DefWindowProcW(h, m, wp, lp);
}

void MenuBar::Create() {
    scale = mon.scale;
    ScaleScope ss(scale);
    s_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    hwnd = CreatePopup(L"MacBarMenuBar", BarProc, WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, nullptr, this);
    if (!primary) { // espelho: só desenha e repassa cliques; todo o estado vem da barra principal
        EnableBlur(hwnd, g_cfg.blur);
        Layout();
        ShowWindow(hwnd, SW_SHOWNA);
        return;
    }
    ChangeWindowMessageFilterEx(hwnd, s_msgTaskbarCreated, MSGFLT_ALLOW, nullptr);
    EnableBlur(hwnd, g_cfg.blur);
    Net_Init(hwnd);
    Audio_Init(hwnd);
    vol = Volume_Get(&muted);
    RefreshStatus();
    titles.assign(std::begin(kGeneric), std::end(kGeneric));
    appName = L"Explorador de Arquivos";
    Monitor_Sample();
    Layout();
    ShowWindow(hwnd, SW_SHOWNA);
    ArmClock();
    ArmMonitor();
    SetTimer(hwnd, 2, 60000, nullptr);            // bateria (reforço do evento de energia)
    SetTimer(hwnd, 6, 1000, nullptr);             // manutenção da bandeja (uma chamada FindWindow)
    if (g_cfg.searchHotkey) Search_Hotkey(true);
}

void MenuBar::Layout() {
    scale = mon.scale;
    ScaleScope ss(scale);
    x = mon.rc.left; y = mon.rc.top; w = mon.rc.right - mon.rc.left; h = S((float)g_cfg.barHeight);
    RECT rc{ x, y, x + w, y + h };
    AppBar_Set(hwnd, ABE_TOP, rc, appbar);
    SetWindowPos(hwnd, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);
    Render();
}

void MenuBar::Show(bool show) { ShowWindow(hwnd, show ? SW_SHOWNA : SW_HIDE); }

void MenuBar::ArmClock() {
    SYSTEMTIME st; GetLocalTime(&st);
    UINT ms = g_cfg.showSeconds ? (1000 - st.wMilliseconds + 5) : ((60 - st.wSecond) * 1000 - st.wMilliseconds + 20);
    SetTimer(hwnd, 1, ms, nullptr);
}

void MenuBar::ArmMonitor() {
    if (g_cfg.showMonitor || g_resMenuOpen) SetTimer(hwnd, 4, g_resMenuOpen ? 1000 : g_cfg.monitorInterval * 1000, nullptr);
    else KillTimer(hwnd, 4);
}

void MenuBar::RefreshStatus() {
    hasBatt = g_cfg.showBattery && GetBattery(batt, charging);
    Net_Get(net, netQ, ssid);
}

// ------------------------------------------------------------------ foreground
void MenuBar::OnForeground(HWND hw) {
    if (hw && IsOwnWindow(hw)) return;
    fg = hw;
    fgMenu = nullptr;
    if (!hw || IsDesktopOrShell(hw)) {
        appName = L"Explorador de Arquivos";
        fgInfo = WinInfo{};
    } else {
        GetWindowInfoEx(hw, fgInfo);
        appName = GetAppDisplayName(fgInfo.exePath, fgInfo.aumid);
        HMENU mn = GetMenu(hw);
        if (mn && IsMenu(mn) && GetMenuItemCount(mn) > 0) fgMenu = mn;
    }
    titles.clear();
    genericMenus = fgMenu == nullptr;
    if (!genericMenus) {
        int n = GetMenuItemCount(fgMenu);
        for (int i = 0; i < n && i < 16; ++i) {
            wchar_t buf[128] = {};
            MENUITEMINFOW mi{ sizeof(mi) }; mi.fMask = MIIM_STRING | MIIM_SUBMENU; mi.dwTypeData = buf; mi.cch = 127;
            if (!GetMenuItemInfoW(fgMenu, i, TRUE, &mi) || !mi.hSubMenu || !buf[0]) continue;
            std::wstring t;
            for (wchar_t* p = buf; *p; ++p) { if (*p == L'&') { if (p[1] == L'&') { t += L'&'; ++p; } continue; } if (*p == L'\t') break; t += *p; }
            if (!t.empty()) titles.push_back(t);
        }
        if (titles.empty()) genericMenus = true;
    }
    if (genericMenus) titles.assign(std::begin(kGeneric), std::end(kGeneric));
    Render();
}

// ------------------------------------------------------------------ desenho
static void DrawLogo(G::Graphics& g, const G::Color& c, float x, float cy) {
    float s = SF(13.5f), gap = SF(1.4f), q = (s - gap) / 2;
    G::SolidBrush b(c);
    float y = cy - s / 2;
    g.FillRectangle(&b, x, y, q, q);
    g.FillRectangle(&b, x + q + gap, y, q, q);
    g.FillRectangle(&b, x, y + q + gap, q, q);
    g.FillRectangle(&b, x + q + gap, y + q + gap, q, q);
}

static void DrawBattery(G::Graphics& g, const G::Color& c, float x, float cy, int pct, bool charging) {
    float w = SF(23), h = SF(11.5f), r = SF(3.2f);
    float y = cy - h / 2;
    StrokeRoundRect(g, WithAlpha(c, 150), SF(1.1f), x, y, w, h, r);
    G::SolidBrush nub(WithAlpha(c, 150));
    g.FillRectangle(&nub, x + w + SF(1), cy - SF(2), SF(1.6f), SF(4));
    float in = SF(2.0f);
    float fw = (w - in * 2) * std::clamp(pct, 0, 100) / 100.0f;
    G::Color fill = c;
    if (charging) fill = G::Color(255, 52, 199, 89);
    else if (pct <= 20) fill = G::Color(255, 255, 69, 58);
    if (fw > 0.5f) FillRoundRect(g, fill, x + in, y + in, fw, h - in * 2, r - SF(1.2f));
    if (charging) {
        float bx = x + w / 2, by = cy;
        G::PointF pts[] = {
            { bx + SF(1.2f), by - SF(5.2f) }, { bx - SF(3.0f), by + SF(0.8f) }, { bx - SF(0.2f), by + SF(0.8f) },
            { bx - SF(1.2f), by + SF(5.2f) }, { bx + SF(3.0f), by - SF(0.8f) }, { bx + SF(0.2f), by - SF(0.8f) } };
        G::SolidBrush bb(g_theme.dark ? G::Color(255, 255, 255, 255) : G::Color(255, 20, 20, 20));
        G::Pen outline(g_theme.dark ? G::Color(200, 0, 0, 0) : G::Color(220, 255, 255, 255), SF(1.2f));
        g.DrawPolygon(&outline, pts, 6);
        g.FillPolygon(&bb, pts, 6);
    }
}

static void DrawSearch(G::Graphics& g, const G::Color& c, float cx, float cy) {
    float r = SF(5.0f);
    G::Pen p(c, SF(1.7f)); p.SetEndCap(G::LineCapRound); p.SetStartCap(G::LineCapRound);
    float ox = cx - SF(1.2f), oy = cy - SF(1.2f);
    g.DrawEllipse(&p, ox - r, oy - r, r * 2, r * 2);
    float d = r * 0.7071f;
    g.DrawLine(&p, ox + d + SF(0.6f), oy + d + SF(0.6f), ox + d + SF(4.0f), oy + d + SF(4.0f));
}

static void DrawControlCenterIcon(G::Graphics& g, const G::Color& c, float cx, float cy) {
    float w = SF(15), h = SF(6.0f), gap = SF(2.2f);
    float x = cx - w / 2, y1 = cy - h - gap / 2, y2 = cy + gap / 2;
    G::Pen p(c, SF(1.3f));
    G::GraphicsPath a; RoundRectPath(a, x, y1, w, h, h / 2); g.DrawPath(&p, &a);
    G::GraphicsPath b; RoundRectPath(b, x, y2, w, h, h / 2); g.DrawPath(&p, &b);
    G::SolidBrush br(c);
    float k = h - SF(2.4f);
    g.FillEllipse(&br, x + w - h + SF(1.2f), y1 + SF(1.2f), k, k);
    g.FillEllipse(&br, x + SF(1.2f), y2 + SF(1.2f), k, k);
}

// Seta dos ícones ocultos: "^" fechado; gira suavemente para "v" (a direção em que o menu abre) enquanto está aberto.
static float s_moreT = 0;
static ULONGLONG s_moreTick = 0;
static void DrawMore(G::Graphics& g, const G::Color& c, float cx, float cy) {
    DrawChevronAngled(g, c, cx, cy, 180.0f * EaseInOutCubic(s_moreT));
}

static std::wstring ClockText() {
    static const wchar_t* dias[] = { L"Dom.", L"Seg.", L"Ter.", L"Qua.", L"Qui.", L"Sex.", L"Sáb." };
    static const wchar_t* meses[] = { L"jan.", L"fev.", L"mar.", L"abr.", L"mai.", L"jun.", L"jul.", L"ago.", L"set.", L"out.", L"nov.", L"dez." };
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t buf[64];
    if (g_cfg.showSeconds)
        swprintf(buf, 64, L"%ls %d de %ls  %02d:%02d:%02d", dias[st.wDayOfWeek], st.wDay, meses[st.wMonth - 1], st.wHour, st.wMinute, st.wSecond);
    else
        swprintf(buf, 64, L"%ls %d de %ls  %02d:%02d", dias[st.wDayOfWeek], st.wDay, meses[st.wMonth - 1], st.wHour, st.wMinute);
    return buf;
}

static float ResWidth() {
    float pctW = TextWidth(L"100%", g_fonts.text);
    return SF(26) + SF(5) + TextWidth(L"CPU", g_fonts.tiny) + SF(3) + pctW + SF(10) + SF(5) + SF(5) + TextWidth(L"RAM", g_fonts.tiny) + SF(3) + pctW;
}

static void DrawRes(G::Graphics& g, float x, float cy) {
    const G::Color& tc = g_theme.text;
    float pctW = TextWidth(L"100%", g_fonts.text);
    float sw = SF(26), sh = SF(15);
    FillRoundRect(g, WithAlpha(tc, 22), x, cy - sh / 2, sw, sh, SF(3));
    G::GraphicsState st = g.Save();
    G::GraphicsPath clip; RoundRectPath(clip, x, cy - sh / 2, sw, sh, SF(3)); g.SetClip(&clip, G::CombineModeIntersect);
    DrawSparkline(g, g_res.cpuHist, 16, x, cy - sh / 2 + SF(1), sw, sh - SF(1), tc, true);
    g.Restore(st);
    x += sw + SF(5);
    DrawTextAt(g, L"CPU", g_fonts.tiny, g_theme.textDim, x, cy + SF(0.5f)); x += TextWidth(L"CPU", g_fonts.tiny) + SF(3);
    DrawTextRight(g, std::to_wstring((int)std::lround(g_res.cpu * 100)) + L"%", g_fonts.text, tc, x + pctW, cy); x += pctW + SF(10);
    float bw = SF(5), bh = SF(15);
    FillRoundRect(g, WithAlpha(tc, 40), x, cy - bh / 2, bw, bh, SF(1.5f));
    float fh = bh * std::clamp(g_res.ram, 0.0f, 1.0f);
    G::Color rc = g_res.ram > 0.9f ? G::Color(255, 255, 69, 58) : tc;
    if (fh > 0.5f) FillRoundRect(g, rc, x, cy + bh / 2 - fh, bw, fh, SF(1.5f));
    x += bw + SF(5);
    DrawTextAt(g, L"RAM", g_fonts.tiny, g_theme.textDim, x, cy + SF(0.5f)); x += TextWidth(L"RAM", g_fonts.tiny) + SF(3);
    DrawTextRight(g, std::to_wstring((int)std::lround(g_res.ram * 100)) + L"%", g_fonts.text, tc, x + pctW, cy);
}

void MenuBar::Render() {
    if (!hwnd || w <= 0) return;
    if (!primary && g_bar) { // espelho: copia o estado da barra principal
        fg = g_bar->fg; fgInfo = g_bar->fgInfo; appName = g_bar->appName; fgMenu = g_bar->fgMenu;
        titles = g_bar->titles; genericMenus = g_bar->genericMenus;
        batt = g_bar->batt; charging = g_bar->charging; hasBatt = g_bar->hasBatt;
        net = g_bar->net; netQ = g_bar->netQ; ssid = g_bar->ssid; vol = g_bar->vol; muted = g_bar->muted;
    }
    {   // alvo da seta da bandeja
        float target = (s_openKind == K_TRAYMORE) ? 1.0f : 0.0f;
        if (std::fabs(s_moreT - target) > 0.001f && g_bar && g_bar->hwnd) {
            if (!s_moreTick) s_moreTick = GetTickCount64();
            SetTimer(g_bar->hwnd, 9, 15, nullptr);
        }
    }
    struct MirrorSync { MenuBar* b; ~MirrorSync() { if (b->primary) for (auto m : g_mirrors) m->Render(); } } sync{ this };
    ScaleScope ss(scale);
    if (!surf.Ensure(w, h)) return;
    surf.Clear(w, h);
    G::Bitmap* bmp = surf.Wrap(w, h);
    {
        G::Graphics g(bmp);
        SetupGraphics(g);
        G::SolidBrush bg(g_theme.barTint);
        g.FillRectangle(&bg, 0, 0, w, h);
        if (!g_theme.dark) { G::SolidBrush line(G::Color(18, 0, 0, 0)); g.FillRectangle(&line, 0, h - 1, w, 1); }

        float cy = h / 2.0f;
        const G::Color& tc = g_theme.text;
        float padItem = SF(9);
        auto highlight = [&](float l, float r) { FillRoundRect(g, g_theme.highlight, l, SF(3), r - l, h - SF(6), SF(5)); };
        std::vector<Hit> left, right;

        // ---------------- direita (calculada primeiro)
        struct RItem { Kind k; float w; };
        std::vector<RItem> items;
        std::wstring clock = ClockText();
        items.push_back({ K_CLOCK, TextWidth(clock, g_fonts.text) });
        items.push_back({ K_CC, SF(16) });
        items.push_back({ K_SEARCH, SF(14) });
        std::wstring battTxt;
        if (hasBatt) {
            if (g_cfg.showBatteryPct) battTxt = std::to_wstring(batt) + L"%";
            items.push_back({ K_BATT, (battTxt.empty() ? 0 : TextWidth(battTxt, g_fonts.text) + SF(6)) + SF(26) });
        }
        items.push_back({ K_NET, SF(18) });
        if (g_cfg.showSound) items.push_back({ K_SOUND, SF(19) });
        if (g_cfg.showMonitor) items.push_back({ K_RES, ResWidth() });

        float rx = w - SF(12);
        for (auto& it : items) {
            float l = rx - it.w;
            right.push_back({ it.k, 0, RECT{ (LONG)(l - padItem + SF(2)), 0, (LONG)(rx + padItem - SF(2)), (LONG)h } });
            bool hl = (it.k == K_CC && g_cc && g_cc->visible && g_cc->owner == this);
            if (hl) highlight((float)right.back().rc.left, (float)right.back().rc.right);
            rx = l - SF(15);
        }
        // bandeja
        trayShown.clear(); trayOverflow.clear();
        if (g_cfg.ownTray) {
            auto icons = Tray_Visible();
            float iconW = SF(16), gap = SF(10);
            float maxSpace = w * 0.38f;
            int maxN = g_cfg.trayMax;
            int fit = (int)std::max(0.0f, std::floor((maxSpace - SF(20)) / (iconW + gap)));
            int limit = std::min(maxN, fit);
            // ícones que o Windows marca como ocultos vão para o menu da setinha, como na bandeja nativa
            for (auto ic : icons) {
                if (ic->promoted != 0 && (int)trayShown.size() < limit) trayShown.push_back(ic);
                else trayOverflow.push_back(ic);
            }
            float trayRight = rx;
            {
                float l = rx - SF(12);
                right.push_back({ K_TRAYMORE, 0, RECT{ (LONG)(l - SF(6)), 0, (LONG)(rx + SF(6)), (LONG)h } });
                // ícones ocultos "ficam" na setinha: é ali que os menus deles devem abrir
                if (primary) for (auto ic : trayOverflow) ic->rc = RECT{ x + (LONG)(l - SF(6)), y, x + (LONG)(rx + SF(6)), y + h };
                rx = l - SF(12);
            }
            bool more = true;
            for (int i = 0; i < (int)trayShown.size(); ++i) {
                float l = rx - iconW;
                right.push_back({ K_TRAYICON, i, RECT{ (LONG)(l - gap / 2), 0, (LONG)(rx + gap / 2), (LONG)h } });
                if (primary) trayShown[i]->rc = RECT{ x + (LONG)l, y, x + (LONG)rx, y + h };
                rx = l - gap;
            }
            if (!trayShown.empty() || more) rx -= SF(4);
            if (primary) Tray_SetGeometry(RECT{ x, y, x + w, y + h }, RECT{ x + (LONG)rx, y, x + (LONG)trayRight + (LONG)SF(6), y + h });
        }
        float rightStart = rx + SF(15);

        // ---------------- esquerda
        float lx = SF(14);
        {
            float s = SF(13.5f);
            left.push_back({ K_LOGO, 0, RECT{ (LONG)(lx - padItem), 0, (LONG)(lx + s + padItem), (LONG)h } });
            lx += s + SF(20);
        }
        std::wstring name = Ellipsize(appName, g_fonts.bold, std::max(SF(40), rightStart - lx - SF(40)));
        float nameW = TextWidth(name, g_fonts.bold);
        left.push_back({ K_APP, 0, RECT{ (LONG)(lx - padItem), 0, (LONG)(lx + nameW + padItem), (LONG)h } });
        float nameX = lx;
        lx += nameW + SF(20);
        std::vector<float> titleX;
        for (size_t i = 0; i < titles.size(); ++i) {
            float tw = TextWidth(titles[i], g_fonts.text);
            if (lx + tw > rightStart - SF(30)) break;
            left.push_back({ K_MENU, (int)i, RECT{ (LONG)(lx - padItem), 0, (LONG)(lx + tw + padItem), (LONG)h } });
            titleX.push_back(lx);
            lx += tw + SF(18);
        }

        hits = left;
        hits.insert(hits.end(), right.begin(), right.end());
        if (openHit >= 0 && openHit < (int)hits.size()) highlight((float)hits[openHit].rc.left, (float)hits[openHit].rc.right);

        // ---------------- desenho
        DrawLogo(g, tc, SF(14), cy);
        DrawTextAt(g, name, g_fonts.bold, tc, nameX, cy);
        for (size_t i = 0; i < titleX.size(); ++i) DrawTextAt(g, titles[i], g_fonts.text, tc, titleX[i], cy);
        for (auto& ht : right) {
            float l = (float)ht.rc.left, r = (float)ht.rc.right, cx = (l + r) / 2;
            switch (ht.kind) {
            case K_CLOCK: DrawTextAt(g, clock, g_fonts.text, tc, l + padItem - SF(2), cy); break;
            case K_CC: DrawControlCenterIcon(g, tc, cx, cy); break;
            case K_SEARCH: DrawSearch(g, tc, cx, cy); break;
            case K_BATT: {
                float il = l + padItem - SF(2);
                if (!battTxt.empty()) { DrawTextAt(g, battTxt, g_fonts.text, tc, il, cy); il += TextWidth(battTxt, g_fonts.text) + SF(6); }
                DrawBattery(g, tc, il, cy, batt, charging);
                break;
            }
            case K_NET:
                if (net == 2) DrawGlyph(g, 0xE839, g_fonts.icon, tc, cx, cy);
                else DrawWifiIcon(g, tc, WithAlpha(tc, 70), cx, cy, net == 1 ? (netQ > 66 ? 3 : netQ > 33 ? 2 : 1) : 0);
                break;
            case K_SOUND: DrawSpeaker(g, tc, cx + SF(1), cy, vol, muted); break;
            case K_RES: DrawRes(g, l + padItem - SF(2), cy); break;
            case K_TRAYMORE: DrawMore(g, tc, cx, cy); break;
            case K_TRAYICON:
                if (ht.index < (int)trayShown.size() && trayShown[ht.index]->bmp) {
                    float s = SF(16);
                    g.DrawImage(trayShown[ht.index]->bmp, G::RectF(cx - s / 2, cy - s / 2, s, s));
                }
                break;
            default: break;
            }
        }
    }
    delete bmp;
    surf.Present(hwnd, x, y, w, h);
}

// Atualiza só o trecho do monitor de recursos (o resto da barra não muda a cada amostra)
void MenuBar::RenderMonitorOnly() {
    if (primary) for (auto m : g_mirrors) m->RenderMonitorOnly();
    ScaleScope ss(scale);
    int idx = -1;
    for (int i = 0; i < (int)hits.size(); ++i) if (hits[i].kind == K_RES) { idx = i; break; }
    if (idx < 0 || !surf.bits || surf.cw < w || openHit == idx) { Render(); return; }
    RECT rc = hits[idx].rc;
    rc.left = std::max(0L, rc.left); rc.right = std::min((LONG)w, rc.right);
    for (int yy = 0; yy < h; ++yy) memset(surf.bits + (size_t)yy * surf.cw * 4 + rc.left * 4, 0, (size_t)(rc.right - rc.left) * 4);
    G::Bitmap* bmp = surf.Wrap(w, h);
    {
        G::Graphics g(bmp);
        SetupGraphics(g);
        g.SetClip(G::Rect(rc.left, 0, rc.right - rc.left, h));
        G::SolidBrush bg(g_theme.barTint);
        g.FillRectangle(&bg, (INT)rc.left, 0, (INT)(rc.right - rc.left), h);
        if (!g_theme.dark) { G::SolidBrush line(G::Color(18, 0, 0, 0)); g.FillRectangle(&line, (INT)rc.left, h - 1, (INT)(rc.right - rc.left), 1); }
        DrawRes(g, rc.left + SF(9) - SF(2), h / 2.0f);
    }
    delete bmp;
    surf.PresentDirty(hwnd, x, y, w, h, rc);
}

int MenuBar::HitTest(POINT pt) {
    if (pt.y < y || pt.y >= y + h) return -1;
    int lx = pt.x - x;
    for (int i = 0; i < (int)hits.size(); ++i)
        if (lx >= hits[i].rc.left && lx < hits[i].rc.right) return i;
    return -1;
}

int MenuBar::HitDropdown(POINT pt) {
    int i = HitTest(pt);
    return (i >= 0 && IsDropdownKind(hits[i].kind)) ? i : -1;
}

// ------------------------------------------------------------------ menus
static Menu::Builder BuilderFor(MenuBar::Kind k, int index, float& minW) {
    minW = 0;
    switch (k) {
    case MenuBar::K_LOGO: return BuildSystemMenu();
    case MenuBar::K_APP: return BuildAppMenu();
    case MenuBar::K_MENU: return BuildAppMenus(index);
    case MenuBar::K_TRAYMORE: minW = 240; return BuildTrayOverflowMenu();
    case MenuBar::K_RES: minW = 310; return BuildResourceMenu();
    case MenuBar::K_SOUND: minW = 280; return BuildSoundMenu();
    case MenuBar::K_NET: minW = 290; return BuildWifiMenu();
    case MenuBar::K_BT: minW = 290; return BuildBluetoothMenu();
    case MenuBar::K_BATT: minW = 270; return BuildBatteryMenu();
    case MenuBar::K_CLOCK: minW = 272; return BuildClockMenu();
    default: return [] { return std::vector<Menu::Row>{}; };
    }
}

static int Neighbor(MenuBar* b, int hit, int dir) {
    std::vector<int> order;
    for (int i = 0; i < (int)b->hits.size(); ++i) if (b->IsDropdownKind(b->hits[i].kind)) order.push_back(i);
    std::sort(order.begin(), order.end(), [b](int a, int c) { return b->hits[a].rc.left < b->hits[c].rc.left; });
    auto it = std::find(order.begin(), order.end(), hit);
    if (it == order.end() || order.empty()) return -1;
    int pos = (int)(it - order.begin());
    return order[(pos + dir + (int)order.size()) % order.size()];
}

void MenuBar::OpenMenuAt(int hit) {
    if (Menu::IsOpen()) return;
    if (g_cc && g_cc->visible) g_cc->Hide();
    Menu::BarHit = [this](POINT p) { return HitDropdown(p); };
    Menu::BarPass = [this](POINT p) { int i = HitTest(p); return i >= 0 && !IsDropdownKind(hits[i].kind); };
    while (hit >= 0 && hit < (int)hits.size() && IsDropdownKind(hits[hit].kind)) {
        Kind k = hits[hit].kind;
        openHit = hit;
        s_openKind = hits[hit].kind; // antes do Render: a seta já começa a girar
        Render();
        RECT rc = hits[hit].rc;
        RECT anchor{ x + rc.left, y, x + rc.right, y + h };
        float minW;
        Menu::Builder b = BuilderFor(k, hits[hit].index, minW);
        s_openKind = k;
        if (k == K_RES) { g_resMenuOpen = true; g_bar->ArmMonitor(); }
        Menu::BarCurrent = hit;
        int sw = -1;
        Menu::Track(b, anchor, Menu::BAR, minW, &sw);
        s_openKind = -1;
        if (k == K_RES) { g_resMenuOpen = false; g_bar->ArmMonitor(); }
        openHit = -1;
        Render(); // a seta volta ao lugar
        if (sw == Menu::SWITCH_NEXT || sw == Menu::SWITCH_PREV) sw = Neighbor(this, hit, sw == Menu::SWITCH_NEXT ? 1 : -1);
        hit = sw;
    }
    openHit = -1;
    Render();
}

int MenuBar::OpenDropdown(Kind k, RECT anchor, int flags) {
    if (Menu::IsOpen()) return 0;
    float minW;
    Menu::Builder b = BuilderFor(k, 0, minW);
    s_openKind = k;
    int r = Menu::Track(b, anchor, flags, minW);
    s_openKind = -1;
    return r;
}

LRESULT MenuBar::Handle(UINT m, WPARAM wp, LPARAM lp) {
    ScaleScope ss(scale);
    if (!primary) { // espelhos só tratam o mouse; avisos do sistema ficam com a barra principal
        switch (m) {
        case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_RBUTTONUP: case WM_MOUSEWHEEL: case WM_MOUSEACTIVATE: break;
        case WM_APP_APPBAR: if (wp == ABN_FULLSCREENAPP) UpdateFullscreen(); return 0;
        default: return DefWindowProcW(hwnd, m, wp, lp);
        }
    }
    if (m == s_msgTaskbarCreated && m != 0) {
        if (Tray_IgnoreTaskbarCreated()) return 0; // fomos nós que avisamos os apps
        // o Explorer reiniciou
        RunLater(1500, [] {
            if (g_cfg.hideTaskbar) Taskbar_Hide();
            g_bar->appbar = false; g_bar->Layout();
            for (auto mb : g_mirrors) { mb->appbar = false; mb->Layout(); }
            for (auto d : g_docks) { d->appbar = false; d->Layout(); }
            Tray_Maintain();
        });
        RunLater(3500, [] { Tray_Rebroadcast(); });
        return 0;
    }
    switch (m) {
    case WM_LBUTTONDOWN: {
        POINT pt{ (short)LOWORD(lp) + x, (short)HIWORD(lp) + y };
        int hi = HitTest(pt);
        if (hi < 0) return 0;
        Kind k = hits[hi].kind;
        if (k == K_CC) g_cc->Toggle(this);
        else if (k == K_SEARCH) Search_Toggle();
        else if (k == K_TRAYICON) s_trayPress = hits[hi].index;
        else OpenMenuAt(hi);
        return 0;
    }
    case WM_LBUTTONUP:
    case WM_RBUTTONUP: {
        POINT pt{ (short)LOWORD(lp) + x, (short)HIWORD(lp) + y };
        int hi = HitTest(pt);
        bool right = m == WM_RBUTTONUP;
        if (hi >= 0 && hits[hi].kind == K_TRAYICON && (right || s_trayPress == hits[hi].index)) {
            int idx = hits[hi].index;
            if (idx < (int)trayShown.size()) {
                TrayIcon* ic = trayShown[idx];
                Tray_Click(ic, right, pt); // o menu do app abre exatamente onde o usuário clicou
            }
        }
        s_trayPress = -1;
        return 0;
    }
    case WM_MOUSEWHEEL: {
        POINT pt{ (short)LOWORD(lp), (short)HIWORD(lp) };
        int hi = HitTest(pt);
        if (hi >= 0 && hits[hi].kind == K_SOUND) {
            float d = GET_WHEEL_DELTA_WPARAM(wp) / 120.0f * 0.02f;
            Volume_Set(std::clamp(Volume_Get(nullptr) + d, 0.0f, 1.0f));
        }
        return 0;
    }
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_HOTKEY: if (wp == 1) Search_Toggle(); return 0;
    case WM_TIMER:
        switch (wp) {
        case 1: ArmClock(); Render(); break;
        case 2: { int ob = batt; bool oc = charging; hasBatt = g_cfg.showBattery && GetBattery(batt, charging); if (ob != batt || oc != charging) Render(); break; }
        case 3: KillTimer(hwnd, 3); Net_Get(net, netQ, ssid); Render(); if (Menu::IsOpen() && s_openKind == K_NET) Menu::Rebuild(); break;
        case 4: Monitor_Sample(); if (g_resMenuOpen) Resource_Tick(); if (g_cfg.showMonitor) RenderMonitorOnly(); break;
        case 5: KillTimer(hwnd, 5); Render(); if (Menu::IsOpen() && s_openKind == K_TRAYMORE) Menu::Rebuild(); break;
        case 6: if (g_cfg.ownTray) Tray_Maintain(); break;
        case 9: { // animação da seta da bandeja
            ULONGLONG now = GetTickCount64();
            float dt = std::min(0.05f, (now - s_moreTick) / 1000.0f); s_moreTick = now;
            float target = (s_openKind == K_TRAYMORE) ? 1.0f : 0.0f, st = dt / 0.2f;
            s_moreT = s_moreT < target ? std::min(target, s_moreT + st) : std::max(target, s_moreT - st);
            if (s_moreT == target) { KillTimer(hwnd, 9); s_moreTick = 0; }
            Render();
            break;
        }
        }
        return 0;
    case WM_APP_NET:
        if (wp == 2) Wifi_ConnectResult(false); else if (wp == 1) Wifi_ConnectResult(true);
        SetTimer(hwnd, 3, 400, nullptr);
        return 0;
    case WM_APP_WIFISCAN: if (Menu::IsOpen() && s_openKind == K_NET) Menu::Rebuild(); return 0;
    case WM_APP_TRAY: SetTimer(hwnd, 5, 40, nullptr); return 0;
    case WM_APP_AUDIO:
        if (wp == 1) Audio_Reacquire();
        vol = Volume_Get(&muted);
        Render();
        if (Menu::IsOpen() && s_openKind == K_SOUND) Menu::Rebuild();
        if (g_cc && g_cc->visible) { g_cc->vol = vol; g_cc->muted = muted; g_cc->Render(); }
        for (auto mb : g_mirrors) mb->Render();
        return 0;
    case WM_POWERBROADCAST:
        if (wp == PBT_APMPOWERSTATUSCHANGE) { hasBatt = g_cfg.showBattery && GetBattery(batt, charging); Render(); }
        else if (wp == PBT_APMRESUMEAUTOMATIC || wp == PBT_APMRESUMESUSPEND) {
            ArmClock(); RunLater(2000, [] { if (g_cfg.hideTaskbar) Taskbar_Hide(); g_bar->RefreshStatus(); g_bar->Render(); for (auto d : g_docks) d->Rescan(); });
        }
        return TRUE;
    case WM_SETTINGCHANGE:
        if (lp && lstrcmpiW((LPCWSTR)lp, L"ImmersiveColorSet") == 0)
            RunLater(150, [] { bool old = g_theme.dark; UpdateTheme(); if (old != g_theme.dark) ApplyAppearance(); });
        return 0;
    case WM_TIMECHANGE: ArmClock(); Render(); return 0;
    case WM_DISPLAYCHANGE:
    case WM_DPICHANGED:
        RunLater(400, [] { ReloadAll(); });
        return 0;
    case WM_APP_APPBAR:
        if (wp == ABN_FULLSCREENAPP) UpdateFullscreen();
        return 0;
    case WM_ENDSESSION:
        if (wp) QuitApp();
        return 0;
    }
    return DefWindowProcW(hwnd, m, wp, lp);
}
