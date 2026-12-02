// Central de Controle: Wi-Fi, Bluetooth, modo escuro, mídia, atalhos, brilho e volume.
#include "app.h"

enum ElId { E_WIFI = 1, E_BT, E_DARK, E_MEDIA, E_PREV, E_PLAY, E_NEXT, E_DND, E_SHOT, E_PROJECT, E_LOCK,
            E_BRIGHT, E_VOL, E_MUTE, E_SETTINGS };

static const float kW = 316, kH = 444, kPad = 12, kR = 18;

static LRESULT CALLBACK CcProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_NCCREATE) SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW*)lp)->lpCreateParams);
    auto self = (ControlCenter*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (self && self->hwnd) return self->Handle(m, wp, lp);
    return DefWindowProcW(h, m, wp, lp);
}

void ControlCenter::Create() {
    hwnd = CreatePopup(L"MacBarControlCenter", CcProc, WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST, nullptr, this);
}

void ControlCenter::Toggle(MenuBar* from) {
    if (visible) { Hide(); return; }
    if (GetTickCount64() - hiddenAt < 300) return; // o clique que fechou o painel
    owner = from ? from : g_bar;
    ShowPanel();
}

void ControlCenter::ShowPanel() {
    if (!owner) owner = g_bar;
    scale = owner->scale;
    ScaleScope ss(scale);
    vol = Volume_Get(&muted);
    Net_Get(net, netQ, ssid);
    Radio_Refresh([this] { if (visible) Render(); });
    Media_Refresh([this] { if (visible) Render(); });
    SetTimer(hwnd, 1, 1000, nullptr); // atualiza a mídia só enquanto o painel está aberto
    dark = IsDarkModeOn();
    bright = -2;
    Brightness_RequestRead(hwnd);
    w = S(kW); h = S(kH);
    x = owner->x + owner->w - w - S(8);    // abre embaixo da barra que foi clicada
    y = owner->y + owner->h + S(6);
    hoverEl = dragEl = -1;
    visible = true;
    Render();
    ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);
    if (owner) owner->Render();
}

void ControlCenter::Hide() {
    if (!visible) return;
    visible = false;
    hiddenAt = GetTickCount64();
    if (GetCapture() == hwnd) ReleaseCapture();
    KillTimer(hwnd, 1);
    ShowWindow(hwnd, SW_HIDE);
    surf.Free(); // devolve a memória enquanto fechado
    if (owner) owner->Render();
}

// ------------------------------------------------------------------ desenho
static void MediaPlay(G::Graphics& g, const G::Color& c, float cx, float cy) {
    G::PointF p[] = { { cx - SF(5), cy - SF(7) }, { cx + SF(7), cy }, { cx - SF(5), cy + SF(7) } };
    G::SolidBrush b(c); g.FillPolygon(&b, p, 3);
}
static void MediaPause(G::Graphics& g, const G::Color& c, float cx, float cy) {
    FillRoundRect(g, c, cx - SF(6), cy - SF(7), SF(4.2f), SF(14), SF(1.2f));
    FillRoundRect(g, c, cx + SF(1.8f), cy - SF(7), SF(4.2f), SF(14), SF(1.2f));
}
static void MediaSkip(G::Graphics& g, const G::Color& c, float cx, float cy, bool next) {
    float d = next ? 1.0f : -1.0f;
    G::SolidBrush b(c);
    for (int k = 0; k < 2; ++k) {
        float ox = cx + d * (k == 0 ? -SF(5) : SF(2));
        G::PointF p[] = { { ox - d * SF(4), cy - SF(5.5f) }, { ox + d * SF(4), cy }, { ox - d * SF(4), cy + SF(5.5f) } };
        g.FillPolygon(&b, p, 3);
    }
}
static void MediaPauseSmall(G::Graphics& g, const G::Color& c, float cx, float cy) {
    FillRoundRect(g, c, cx - SF(3.5f), cy - SF(4), SF(2.5f), SF(8), SF(0.8f));
    FillRoundRect(g, c, cx + SF(1), cy - SF(4), SF(2.5f), SF(8), SF(0.8f));
}
static void MediaBars(G::Graphics& g, const G::Color& c, float cx, float cy) { // "equalizador" de tocando
    const float hs[] = { 5, 9, 6 };
    for (int i = 0; i < 3; ++i) FillRoundRect(g, c, cx - SF(4.5f) + i * SF(3.4f), cy + SF(4) - SF(hs[i]), SF(2.2f), SF(hs[i]), SF(1));
}
static void MediaNote(G::Graphics& g, const G::Color& c, float cx, float cy) {
    G::SolidBrush b(c);
    g.FillEllipse(&b, cx - SF(8), cy + SF(2), SF(8), SF(6.5f));
    g.FillEllipse(&b, cx + SF(2), cy, SF(8), SF(6.5f));
    G::Pen p(c, SF(1.8f));
    g.DrawLine(&p, cx - SF(0.9f), cy + SF(5), cx - SF(0.9f), cy - SF(9));
    g.DrawLine(&p, cx + SF(9.1f), cy + SF(3), cx + SF(9.1f), cy - SF(11));
    G::Pen top(c, SF(3)); g.DrawLine(&top, cx - SF(0.9f), cy - SF(8), cx + SF(9.1f), cy - SF(10));
}

static void DarkModeIcon(G::Graphics& g, const G::Color& c, float cx, float cy) {
    float r = SF(7.5f);
    G::Pen p(c, SF(1.6f));
    g.DrawEllipse(&p, cx - r, cy - r, r * 2, r * 2);
    G::SolidBrush b(c);
    g.FillPie(&b, cx - r, cy - r, r * 2, r * 2, 270, 180);
}

void ControlCenter::Render() {
    ScaleScope ss(scale);
    if (!visible) return;
    if (!surf.Ensure(w, h)) return;
    surf.Clear(w, h);
    els.clear();
    G::Bitmap* bmp = surf.Wrap(w, h);
    {
        G::Graphics g(bmp);
        SetupGraphics(g);
        const Theme& t = g_theme;
        FillRoundRect(g, t.panelTint, 0, 0, (float)w, (float)h, SF(kR));
        StrokeRoundRect(g, t.panelBorder, SF(1), SF(0.5f), SF(0.5f), w - SF(1), h - SF(1), SF(kR) - SF(0.5f));

        auto tileColor = [&](int id) { return hoverEl == id ? t.tileHover : t.tile; };
        auto add = [&](int id, float X, float Y, float W, float H) { els.push_back({ id, SF(X), SF(Y), SF(W), SF(H) }); };
        const float inner = kW - kPad * 2, col = (inner - 10) / 2;
        G::Color dim = t.textDim;
        G::Color circleOff = t.dark ? G::Color(60, 255, 255, 255) : G::Color(30, 0, 0, 0);

        // --- três "pílulas"
        struct Pill { int id; const wchar_t* title; std::wstring sub; bool active; wchar_t glyph; };
        int wr = Radio_State(RK_WIFI), br = Radio_State(RK_BT);
        std::wstring wifiSub = wr == 0 ? L"Desligado" : net == 1 ? (ssid.empty() ? L"Conectado" : ssid) : net == 2 ? L"Cabo conectado" : L"Desconectado";
        Pill pills[] = {
            { E_WIFI, net == 2 ? L"Rede" : L"Wi-Fi", wifiSub, wr == 1 || (wr < 0 && net != 0), (wchar_t)(net == 2 ? 0xE839 : 0xE701) },
            { E_BT, L"Bluetooth", br == 1 ? L"Ligado" : br == 0 ? L"Desligado" : L"Dispositivos", br == 1, (wchar_t)0xE702 },
            { E_DARK, L"Modo escuro", dark ? L"Ativado" : L"Desativado", dark, 0 },
        };
        for (int i = 0; i < 3; ++i) {
            float X = kPad, Y = kPad + i * 54, W = col, H = 46;
            add(pills[i].id, X, Y, W, H);
            FillRoundRect(g, tileColor(pills[i].id), SF(X), SF(Y), SF(W), SF(H), SF(H / 2));
            float cx = SF(X + 7 + 16), cy = SF(Y + H / 2), d = SF(32);
            G::SolidBrush cb(pills[i].active ? t.accent : circleOff);
            g.FillEllipse(&cb, cx - d / 2, cy - d / 2, d, d);
            G::Color gc = pills[i].active ? t.onAccent : t.text;
            if (pills[i].id == E_WIFI && net != 2) DrawWifiIcon(g, gc, WithAlpha(gc, 90), cx, cy - SF(1), 3, 0.75f);
            else if (pills[i].glyph) DrawGlyph(g, pills[i].glyph, g_fonts.icon, gc, cx, cy);
            else DarkModeIcon(g, gc, cx, cy);
            float tx = SF(X + 46), maxW = SF(W - 52);
            std::wstring sub = pills[i].sub;
            while (sub.size() > 1 && TextWidth(sub, g_fonts.small) > maxW) sub.pop_back();
            if (sub != pills[i].sub) sub += L"…";
            DrawTextAt(g, pills[i].title, g_fonts.smallBold, t.text, tx, cy - SF(7.5f));
            DrawTextAt(g, sub, g_fonts.small, dim, tx, cy + SF(8));
        }

        // --- mídia: o que está tocando agora (capa, título, artista, app e estado)
        {
            float X = kPad + col + 10, Y = kPad, W = col, H = 154;
            add(E_MEDIA, X, Y, W, H);
            FillRoundRect(g, t.tile, SF(X), SF(Y), SF(W), SF(H), SF(18));
            const MediaInfo& md = g_media;
            float ax = SF(X + 12), ay = SF(Y + 12), as = SF(50);
            if (md.art) {
                G::GraphicsState st = g.Save();
                G::GraphicsPath clip; RoundRectPath(clip, ax, ay, as, as, SF(9));
                g.SetClip(&clip, G::CombineModeIntersect);
                g.DrawImage(md.art, G::RectF(ax, ay, as, as));
                g.Restore(st);
            } else {
                FillRoundRect(g, t.dark ? G::Color(60, 255, 255, 255) : G::Color(30, 0, 0, 0), ax, ay, as, as, SF(9));
                MediaNote(g, t.textDim, ax + as / 2, ay + as / 2);
            }
            float rx = SF(X + 70), rw = SF(W - 78);
            bool playing = md.status == 4;
            if (md.has) {
                DrawTextAt(g, Ellipsize(md.app.empty() ? L"Mídia" : md.app, g_fonts.small, rw), g_fonts.small, dim, rx, SF(Y + 26));
                G::Color sc = playing ? t.accent : dim;
                if (playing) MediaBars(g, sc, rx + SF(5), SF(Y + 44)); else MediaPauseSmall(g, sc, rx + SF(5), SF(Y + 44));
                DrawTextAt(g, playing ? L"Tocando" : md.status == 5 ? L"Pausado" : L"Parado", g_fonts.tiny, sc, rx + SF(14), SF(Y + 44));
                float tw = SF(W - 24);
                DrawTextAt(g, Ellipsize(md.title.empty() ? L"Sem título" : md.title, g_fonts.smallBold, tw), g_fonts.smallBold, t.text, SF(X + 12), SF(Y + 80));
                if (!md.artist.empty()) DrawTextAt(g, Ellipsize(md.artist, g_fonts.small, tw), g_fonts.small, dim, SF(X + 12), SF(Y + 97));
            } else {
                DrawTextAt(g, L"Mídia", g_fonts.smallBold, t.text, rx, SF(Y + 30));
                DrawTextAt(g, L"Nada tocando", g_fonts.small, dim, rx, SF(Y + 46));
            }
            const int ids[] = { E_PREV, E_PLAY, E_NEXT };
            float bw = (W - 16) / 3;
            for (int i = 0; i < 3; ++i) {
                float bx = X + 8 + i * bw, by = Y + H - 38;
                add(ids[i], bx, by, bw, 30);
                if (hoverEl == ids[i]) FillRoundRect(g, t.tileHover, SF(bx + 4), SF(by), SF(bw - 8), SF(30), SF(10));
                float cx = SF(bx + bw / 2), cy = SF(by + 15);
                G::Color ic = md.has ? t.text : WithAlpha(t.text, 110);
                if (i == 0) MediaSkip(g, ic, cx, cy, false);
                else if (i == 2) MediaSkip(g, ic, cx, cy, true);
                else if (playing) MediaPause(g, ic, cx, cy);
                else MediaPlay(g, ic, cx, cy);
            }
        }

        // --- atalhos
        {
            struct Q { int id; wchar_t glyph; const wchar_t* label; };
            Q qs[] = { { E_DND, 0xE708, L"Foco" }, { E_SHOT, 0xE722, L"Captura" },
                       { E_PROJECT, 0xE7F4, L"Projetar" }, { E_LOCK, 0xE72E, L"Bloquear" } };
            float Y = 176, H = 70, gap = 8, W = (inner - gap * 3) / 4;
            for (int i = 0; i < 4; ++i) {
                float X = kPad + i * (W + gap);
                add(qs[i].id, X, Y, W, H);
                FillRoundRect(g, tileColor(qs[i].id), SF(X), SF(Y), SF(W), SF(H), SF(16));
                DrawGlyph(g, qs[i].glyph, g_fonts.iconBig, t.text, SF(X + W / 2), SF(Y + 27));
                DrawTextCentered(g, qs[i].label, g_fonts.small, dim, SF(X), SF(Y + 46), SF(W), SF(18));
            }
        }

        // --- sliders
        auto slider = [&](int id, float Y, const wchar_t* title, std::wstring extra, float value, bool enabled, wchar_t glyph) {
            float X = kPad, W = inner, H = 64;
            FillRoundRect(g, t.tile, SF(X), SF(Y), SF(W), SF(H), SF(16));
            DrawTextAt(g, title, g_fonts.smallBold, t.text, SF(X + 13), SF(Y + 16));
            if (!extra.empty()) DrawTextAt(g, extra, g_fonts.small, dim, SF(X + 13) + TextWidth(title, g_fonts.smallBold) + SF(8), SF(Y + 16));
            float tx = X + 12, ty = Y + 31, tw = W - 24, th = 22;
            add(id, tx, ty - 4, tw, th + 8);
            G::Color track = t.dark ? G::Color(55, 255, 255, 255) : G::Color(38, 0, 0, 0);
            FillRoundRect(g, track, SF(tx), SF(ty), SF(tw), SF(th), SF(th / 2));
            float v = std::clamp(value, 0.0f, 1.0f);
            float fw = th + (tw - th) * v;
            G::Color fill = enabled ? G::Color(245, 255, 255, 255) : G::Color(90, 255, 255, 255);
            FillRoundRect(g, fill, SF(tx), SF(ty), SF(fw), SF(th), SF(th / 2));
            float kx = tx + fw - th;
            G::Pen ring(G::Color(40, 0, 0, 0), SF(1));
            G::SolidBrush kb(G::Color(255, 255, 255, 255));
            g.FillEllipse(&kb, SF(kx), SF(ty), SF(th), SF(th));
            g.DrawEllipse(&ring, SF(kx), SF(ty), SF(th), SF(th));
            DrawGlyph(g, glyph, g_fonts.small, G::Color(170, 40, 40, 40), SF(tx + th / 2), SF(ty + th / 2));
        };
        std::wstring bExtra = bright == -1 ? L"indisponível neste monitor" : bright == -2 ? L"" : std::to_wstring(bright) + L"%";
        slider(E_BRIGHT, 256, L"Tela", bExtra, bright >= 0 ? bright / 100.0f : 0.5f, bright >= 0, 0xE706);
        slider(E_VOL, 330, L"Som", muted ? L"mudo" : std::to_wstring((int)std::lround(vol * 100)) + L"%", muted ? 0.0f : vol, true,
               (wchar_t)(muted ? 0xE74F : 0xE767));
        add(E_MUTE, kPad + 12, 330 + 27, 26, 30); // toque no ícone do som = mudo

        // --- rodapé
        {
            float W = 190, H = 28, X = (kW - W) / 2, Y = 404;
            add(E_SETTINGS, X, Y, W, H);
            FillRoundRect(g, tileColor(E_SETTINGS), SF(X), SF(Y), SF(W), SF(H), SF(H / 2));
            DrawTextCentered(g, L"Preferências do MacBar...", g_fonts.small, t.text, SF(X), SF(Y), SF(W), SF(H));
        }
    }
    delete bmp;
    surf.Present(hwnd, x, y, w, h);
}

int ControlCenter::ElAt(int px, int py) {
    // percorre de trás para frente: elementos menores (botões) foram adicionados depois dos maiores
    for (int i = (int)els.size() - 1; i >= 0; --i) {
        auto& e = els[i];
        if (px >= e.x && px < e.x + e.w && py >= e.y && py < e.y + e.h) return e.id;
    }
    return -1;
}

void ControlCenter::SliderSet(int id, int px) {
    for (auto& e : els) if (e.id == id) {
        float th = SF(22);
        float v = std::clamp((px - e.x - th / 2) / (e.w - th), 0.0f, 1.0f);
        if (id == E_VOL) { vol = v; muted = false; Volume_Set(v); }
        else if (id == E_BRIGHT && bright >= 0) { bright = (int)std::lround(v * 100); Brightness_Set(bright); }
        Render();
        return;
    }
}

RECT ControlCenter::ElScreenRect(int id) {
    for (auto& e : els) if (e.id == id) return RECT{ x + (LONG)e.x, y + (LONG)e.y, x + (LONG)(e.x + e.w), y + (LONG)(e.y + e.h) };
    return RECT{ x, y, x + w, y + h };
}

// Traz para a frente o app que está tocando (para navegadores, prefere a janela/aba com o título da mídia).
static void OpenMediaApp() {
    const MediaInfo& m = g_media;
    if (m.aumid.empty() && m.title.empty()) return;
    std::wstring a = ToLower(m.aumid), base = a;
    size_t sl = base.find_last_of(L"\\/"); if (sl != std::wstring::npos) base = base.substr(sl + 1);
    if (base.size() > 4 && base.compare(base.size() - 4, 4, L".exe") == 0) base.resize(base.size() - 4);
    std::wstring title = ToLower(m.title);
    HWND best = nullptr; int bestScore = 0;
    for (auto& w : EnumAppWindows()) {
        int score = 0;
        if (!w.aumid.empty() && _wcsicmp(w.aumid.c_str(), m.aumid.c_str()) == 0) score = 3;
        else {
            std::wstring e = w.exeName;
            if (e.size() > 4) e.resize(e.size() - 4);
            if (!e.empty() && !base.empty() && (e == base || a.find(e) != std::wstring::npos)) score = 2;
        }
        bool titleHit = !title.empty() && ToLower(WindowTitle(w.hwnd)).find(title) != std::wstring::npos;
        if (titleHit) score += 2;
        if (score > bestScore) { bestScore = score; best = w.hwnd; }
    }
    if (best) { ActivateWindow(best); return; }
    if (a.find(L'!') != std::wstring::npos) { OpenUri(L"shell:AppsFolder\\" + m.aumid); return; }
    if (base.size() && a.size() > 4 && a.compare(a.size() - 4, 4, L".exe") == 0) {
        SHELLEXECUTEINFOW sei{ sizeof(sei) }; sei.fMask = SEE_MASK_FLAG_NO_UI; sei.lpFile = m.aumid.c_str(); sei.nShow = SW_SHOWNORMAL;
        ShellExecuteExW(&sei);
    }
}

void ControlCenter::Activate(int id, int px, int py) {
    (void)py;
    auto hideAndRestore = [this]() { Hide(); if (g_bar && g_bar->fg && IsWindow(g_bar->fg)) ActivateWindow(g_bar->fg); };
    // nas pílulas Wi-Fi/Bluetooth: o círculo liga/desliga, o texto abre o menu com redes/dispositivos
    bool onCircle = false;
    for (auto& e : els) if (e.id == id) onCircle = px < e.x + SF(46);
    switch (id) {
    case E_WIFI:
        if (onCircle) { Radio_Set(RK_WIFI, Radio_State(RK_WIFI) == 0, [this] { if (visible) Render(); }); Render(); }
        else { RECT a = ElScreenRect(E_WIFI); hideAndRestore(); RunLater(10, [a] { g_bar->OpenDropdown(MenuBar::K_NET, a); }); }
        break;
    case E_BT:
        if (onCircle) { Radio_Set(RK_BT, Radio_State(RK_BT) != 1, [this] { if (visible) Render(); }); Render(); }
        else { RECT a = ElScreenRect(E_BT); hideAndRestore(); RunLater(10, [a] { g_bar->OpenDropdown(MenuBar::K_BT, a); }); }
        break;
    case E_DARK: dark = !dark; SetDarkMode(dark); Render(); break;
    case E_MEDIA: if (g_media.has) { Hide(); OpenMediaApp(); } break;
    case E_PREV: SendKeys({ VK_MEDIA_PREV_TRACK }); RunLater(400, [this] { if (visible) Media_Refresh([this] { if (visible) Render(); }); }); break;
    case E_PLAY:
        SendKeys({ VK_MEDIA_PLAY_PAUSE });
        if (g_media.status == 4) g_media.status = 5; else if (g_media.status == 5) g_media.status = 4; // resposta imediata
        Render();
        RunLater(400, [this] { if (visible) Media_Refresh([this] { if (visible) Render(); }); });
        break;
    case E_NEXT: SendKeys({ VK_MEDIA_NEXT_TRACK }); RunLater(400, [this] { if (visible) Media_Refresh([this] { if (visible) Render(); }); }); break;
    case E_DND: Hide(); OpenUri(L"ms-settings:notifications"); break;
    case E_SHOT: hideAndRestore(); RunLater(300, [] { SendKeys({ VK_LWIN, VK_SHIFT, 'S' }); }); break;
    case E_PROJECT: hideAndRestore(); RunLater(150, [] { SendKeys({ VK_LWIN, 'P' }); }); break;
    case E_LOCK: Hide(); LockWorkStation(); break;
    case E_MUTE: Volume_ToggleMute(); vol = Volume_Get(&muted); Render(); break;
    case E_SETTINGS: hideAndRestore(); RunLater(30, OpenPrefs); break;
    }
}

LRESULT ControlCenter::Handle(UINT m, WPARAM wp, LPARAM lp) {
    ScaleScope ss(scale);
    switch (m) {
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE && visible && dragEl < 0) Hide();
        return 0;
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) { Hide(); if (g_bar && g_bar->fg && IsWindow(g_bar->fg)) ActivateWindow(g_bar->fg); }
        return 0;
    case WM_LBUTTONDOWN: {
        int px = (short)LOWORD(lp), py = (short)HIWORD(lp);
        int el = ElAt(px, py);
        pressEl = el;
        if (el == E_VOL || (el == E_BRIGHT && bright >= 0)) { dragEl = el; SetCapture(hwnd); SliderSet(el, px); }
        return 0;
    }
    case WM_MOUSEMOVE: {
        int px = (short)LOWORD(lp), py = (short)HIWORD(lp);
        if (dragEl >= 0) { SliderSet(dragEl, px); return 0; }
        int el = ElAt(px, py);
        if (el != hoverEl) {
            hoverEl = el;
            TRACKMOUSEEVENT t{ sizeof(t), TME_LEAVE, hwnd, 0 }; TrackMouseEvent(&t);
            Render();
        }
        return 0;
    }
    case WM_MOUSELEAVE: if (hoverEl != -1) { hoverEl = -1; Render(); } return 0;
    case WM_LBUTTONUP: {
        int px = (short)LOWORD(lp), py = (short)HIWORD(lp);
        if (dragEl >= 0) { dragEl = -1; ReleaseCapture(); return 0; }
        int el = ElAt(px, py);
        if (el >= 0 && el == pressEl) Activate(el, px, py);
        pressEl = -1;
        return 0;
    }
    case WM_MOUSEWHEEL: {
        POINT pt{ (short)LOWORD(lp), (short)HIWORD(lp) }; ScreenToClient(hwnd, &pt);
        int el = ElAt(pt.x, pt.y);
        float d = GET_WHEEL_DELTA_WPARAM(wp) / 120.0f * 0.04f;
        if (el == E_VOL || el == E_MUTE) { vol = std::clamp(vol + d, 0.0f, 1.0f); muted = false; Volume_Set(vol); Render(); }
        else if (el == E_BRIGHT && bright >= 0) { bright = std::clamp(bright + (int)std::lround(d * 100), 0, 100); Brightness_Set(bright); Render(); }
        return 0;
    }
    case WM_CAPTURECHANGED: dragEl = -1; return 0;
    case WM_TIMER:
        if (wp == 1 && visible) Media_Refresh([this] { if (visible) Render(); });
        return 0;
    case WM_APP_BRIGHTNESS: bright = (int)wp - 1; Render(); return 0;
    }
    return DefWindowProcW(hwnd, m, wp, lp);
}
