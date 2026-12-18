// Central de Controle: Wi-Fi, Bluetooth, modo escuro, mídia, atalhos, brilho e volume.
#include "app.h"
#include <tlhelp32.h>
#include <dwmapi.h>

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
    surf.PresentAlpha(hwnd, x, y, w, h, 0);
    ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);
    FadeWindow(surf, hwnd, x, y, w, h, true, 130, -(int)(8 * scale));
    if (owner) owner->Render();
}

void ControlCenter::Hide() {
    if (!visible) return;
    visible = false;
    if (subOpen && Menu::IsOpen()) Menu::Close();
    KillTimer(hwnd, 3); flyShown = -1; flyOpen = false; flyT = 0;
    hiddenAt = GetTickCount64();
    if (GetCapture() == hwnd) ReleaseCapture();
    KillTimer(hwnd, 1);
    KillTimer(hwnd, 2); barsAnim = false;
    if (surf.dc && IsWindowVisible(hwnd)) FadeWindow(surf, hwnd, x, y, w, h, false, 90, -(int)(6 * scale));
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
// ---- "equalizador" de tocando: barras com alturas aleatórias e movimento de mola (suave, com leve rebote)
namespace {
constexpr int kBars = 4;
struct Bar { float h = 0.3f, v = 0, target = 0.6f; float nextIn = 0; };
Bar s_bars[kBars];
LARGE_INTEGER s_barTick{};
G::RectF s_barsRc;          // área das barras na superfície (px), para redesenhar só ela
bool s_barsShown = false;
unsigned s_rng = 0x9E3779B9u;
float Rand01() { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 17; s_rng ^= s_rng << 5; return (s_rng & 0xFFFFFF) / float(0xFFFFFF); }

void StepBars() {
    LARGE_INTEGER now, fr; QueryPerformanceCounter(&now); QueryPerformanceFrequency(&fr);
    float dt = s_barTick.QuadPart ? (float)(now.QuadPart - s_barTick.QuadPart) / fr.QuadPart : 0.016f;
    s_barTick = now;
    dt = std::clamp(dt, 0.001f, 0.05f);
    for (auto& b : s_bars) {
        b.nextIn -= dt;
        if (b.nextIn <= 0) { // novo alvo aleatório em intervalos irregulares (ritmo de música, não de metrônomo)
            float t = Rand01();
            b.target = 0.18f + 0.82f * t * t * (3 - 2 * t) * (0.55f + 0.45f * Rand01());
            if (Rand01() < 0.18f) b.target = 0.9f + 0.1f * Rand01(); // "batida" ocasional
            b.nextIn = 0.09f + 0.22f * Rand01();
        }
        const float k = 170.0f, c = 2.0f * std::sqrt(k) * 0.62f; // mola levemente subamortecida
        for (int sub = 0; sub < 2; ++sub) { // dois subpassos: estável mesmo se um quadro atrasar
            float h2 = dt / 2;
            float a = k * (b.target - b.h) - c * b.v;
            b.v += a * h2; b.h += b.v * h2;
        }
        b.h = std::clamp(b.h, 0.08f, 1.05f);
    }
}
}

static void MediaBars(G::Graphics& g, const G::Color& c, float cx, float cy) {
    const float bw = SF(2.2f), step = SF(3.2f), maxH = SF(11), minH = SF(2.2f);
    float x0 = cx - SF(5.5f), bottom = cy + SF(5.5f);
    for (int i = 0; i < kBars; ++i) {
        float hh = minH + (maxH - minH) * std::min(1.0f, s_bars[i].h);
        FillRoundRect(g, c, x0 + i * step, bottom - hh, bw, hh, bw / 2);
    }
    s_barsRc = G::RectF(x0 - SF(1), bottom - maxH - SF(1.5f), step * (kBars - 1) + bw + SF(2), maxH + SF(3));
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

// ------------------------------------------------------------------ animação das barras de "tocando"
// ~60 quadros/s só enquanto o painel está aberto e a mídia tocando; cada quadro redesenha apenas
// o pedacinho das barras e envia só essa área ao DWM.
void ControlCenter::UpdateBarsTimer() {
    bool want = visible && s_barsShown;
    if (want == barsAnim) return;
    barsAnim = want;
    if (want) { s_barTick.QuadPart = 0; SetTimer(hwnd, 2, 15, nullptr); }
    else KillTimer(hwnd, 2);
}

void ControlCenter::RenderBars() {
    if (!visible || !s_barsShown || !surf.bits) { UpdateBarsTimer(); return; }
    ScaleScope ss(scale);
    StepBars();
    const Theme& t = g_theme;
    G::Bitmap* bmp = surf.Wrap(w, h);
    {
        G::Graphics g(bmp);
        SetupGraphics(g);
        // área em pixels inteiros: sem bordas meio-apagadas pelo antisserrilhado
        float l = std::floor(s_barsRc.X), tp = std::floor(s_barsRc.Y);
        G::RectF rc(l, tp, std::ceil(s_barsRc.X + s_barsRc.Width) - l, std::ceil(s_barsRc.Y + s_barsRc.Height) - tp);
        G::RectF bars = s_barsRc;
        g.SetClip(rc);
        // recompõe o fundo exatamente como no desenho completo: painel + bloco de mídia
        g.SetCompositingMode(G::CompositingModeSourceCopy);
        G::SolidBrush clear(G::Color(0, 0, 0, 0));
        g.FillRectangle(&clear, rc);
        g.SetCompositingMode(G::CompositingModeSourceOver);
        FillRoundRect(g, t.panelTint, 0, 0, (float)w, (float)h, SF(kR));
        for (auto& e : els) if (e.id == E_MEDIA) FillRoundRect(g, t.tile, e.x, e.y, e.w, e.h, SF(18));
        MediaBars(g, t.accent, bars.X + SF(1) + SF(5.5f), bars.Y + SF(1.5f) + SF(11) - SF(5.5f));
    }
    delete bmp;
    RECT dirty{ (LONG)std::floor(s_barsRc.X) - 1, (LONG)std::floor(s_barsRc.Y) - 1,
                (LONG)std::ceil(s_barsRc.X + s_barsRc.Width) + 1, (LONG)std::ceil(s_barsRc.Y + s_barsRc.Height) + 1 };
    surf.PresentDirty(hwnd, x, y, w, h, dirty);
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

        auto tileColor = [&](int id) { return (hoverEl == id || (flyOpen && flyShown == id)) ? t.tileHover : t.tile; };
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
            bool hasChev = pills[i].id == E_WIFI || pills[i].id == E_BT;
            float tx = SF(X + 46), maxW = SF(W - 52 - (hasChev ? 14 : 0));
            if (hasChev) { // seta: ">" fechada; gira para "<" (a direção em que o submenu abre)
                float tt = flyShown == pills[i].id ? EaseInOutCubic(flyT) : 0.0f;
                DrawChevronAngled(g, WithAlpha(t.textDim, 220), SF(X + W - 15), cy, 90.0f - 180.0f * tt, 0.9f);
            }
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
            s_barsShown = false;
            if (md.has) {
                DrawTextAt(g, Ellipsize(md.app.empty() ? L"Mídia" : md.app, g_fonts.small, rw), g_fonts.small, dim, rx, SF(Y + 26));
                G::Color sc = playing ? t.accent : dim;
                if (playing) MediaBars(g, sc, rx + SF(5), SF(Y + 44)); else MediaPauseSmall(g, sc, rx + SF(5), SF(Y + 44));
                s_barsShown = playing;
                DrawTextAt(g, playing ? L"Tocando" : md.status == 5 ? L"Pausado" : L"Parado", g_fonts.tiny, sc, rx + SF(16), SF(Y + 44));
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
    UpdateBarsTimer();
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

// ------------------------------------------------------------------ abrir o app que está tocando
// O SMTC informa só um "AUMID" de origem, em formatos variados:
//   app da Store  "SpotifyAB.SpotifyMusic_zpdnekdrzrea0!Spotify"   Win32  "Spotify.exe"
//   Chrome/Edge   "Chrome" / "MSEdge" (PWA: "Chrome._crx_...")      Firefox  hash de 16 hex ("308046B0AF4A39CB")
// Para cada janela de app comparamos AUMID do processo e da janela, nome do executável e título.
static std::wstring StripExe(std::wstring s) {
    s = ToLower(s);
    size_t sl = s.find_last_of(L"\\/"); if (sl != std::wstring::npos) s = s.substr(sl + 1);
    if (s.size() > 4 && s.compare(s.size() - 4, 4, L".exe") == 0) s.resize(s.size() - 4);
    return s;
}
static bool IsHexId(const std::wstring& a) {
    if (a.size() != 16) return false;
    for (wchar_t c : a) if (!iswxdigit(c)) return false;
    return true;
}
static bool IsFirefoxLike(const std::wstring& exe) {
    return exe == L"firefox" || exe == L"librewolf" || exe == L"waterfox" || exe == L"floorp" || exe == L"zen" || exe == L"thunderbird";
}

struct MediaMatch {
    std::wstring aumid, aLow, base, title;
    HWND best = nullptr; int bestScore = 0;
};

static int MatchScore(const MediaMatch& mm, const WinInfo& w, HWND h) {
    int score = 0;
    if (!w.aumid.empty() && _wcsicmp(w.aumid.c_str(), mm.aumid.c_str()) == 0) score = 6;
    else {
        std::wstring wa = WindowAppId(h);
        if (!wa.empty() && _wcsicmp(wa.c_str(), mm.aumid.c_str()) == 0) score = 6;   // Firefox, PWAs
    }
    if (score == 0 && !w.exeName.empty()) {
        std::wstring e = StripExe(w.exeName);
        if (!e.empty() && !mm.base.empty()) {
            if (e == mm.base) score = 4;                                                // "Spotify.exe", "MSEdge"
            else if (mm.base.compare(0, e.size() + 1, e + L".") == 0) score = 3;       // "chrome._crx_..."
            else if (IsHexId(mm.aumid) && IsFirefoxLike(e)) score = 3;                 // hash do Firefox
        }
    }
    if (mm.title.size() >= 2) {
        std::wstring t = ToLower(WindowTitle(h));
        if (t.find(mm.title) != std::wstring::npos) score += 3;   // a aba/janela com a música
    }
    return score;
}

static BOOL CALLBACK MediaEnum(HWND h, LPARAM lp) {
    auto mm = (MediaMatch*)lp;
    if (!IsWindowVisible(h) || IsOwnWindow(h) || IsDesktopOrShell(h)) return TRUE;
    LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    bool appw = (ex & WS_EX_APPWINDOW) != 0;
    if (((ex & WS_EX_TOOLWINDOW) || GetWindow(h, GW_OWNER)) && !appw) return TRUE;
    if (GetWindowTextLengthW(h) == 0) return TRUE;
    // janelas em outra área de trabalho virtual ficam "cloaked" pelo shell: valem, ativá-las troca de área de trabalho
    int cloaked = 0;
    DwmGetWindowAttribute(h, 14 /*DWMWA_CLOAKED*/, &cloaked, sizeof(cloaked));
    if (cloaked && cloaked != 2 /*DWM_CLOAKED_SHELL*/) return TRUE;
    WinInfo w; GetWindowInfoEx(h, w);
    if (cloaked && w.exeName.empty()) return TRUE;  // moldura UWP sem app dentro
    int score = MatchScore(*mm, w, h);
    if (score < 3) return TRUE;
    if (!cloaked) score += 1;                        // prefere a área de trabalho atual
    if (score > mm->bestScore) { mm->bestScore = score; mm->best = h; } // empate: fica a mais ao topo (ordem Z)
    return TRUE;
}

// Garante que a janela venha para a frente mesmo com o bloqueio de primeiro plano do Windows.
static bool BringToFront(HWND h) {
    if (IsIconic(h)) ShowWindow(h, SW_RESTORE);
    auto ok = [h] { HWND f = GetForegroundWindow(); return f == h || GetAncestor(f, GA_ROOTOWNER) == h; };
    SetForegroundWindow(h);
    if (ok()) return true;
    // ainda somos o primeiro plano (o painel): um Alt "vazio" libera a troca sem afetar outro app
    if (IsOwnWindow(GetForegroundWindow())) {
        INPUT in[2]{};
        in[0].type = in[1].type = INPUT_KEYBOARD;
        in[0].ki.wVk = in[1].ki.wVk = VK_MENU;
        in[1].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(2, in, sizeof(INPUT));
        SetForegroundWindow(h);
        if (ok()) return true;
    }
    DWORD me = GetCurrentThreadId(), fgT = GetWindowThreadProcessId(GetForegroundWindow(), nullptr);
    if (fgT && fgT != me) AttachThreadInput(me, fgT, TRUE);
    BringWindowToTop(h);
    SetForegroundWindow(h);
    if (fgT && fgT != me) AttachThreadInput(me, fgT, FALSE);
    if (ok()) return true;
    ActivateWindow(h); // último recurso: SwitchToThisWindow
    return ok();
}

// Processo em execução com esse nome de executável (app que fechou para a bandeja, sem janela visível).
static std::wstring RunningExePath(const std::wstring& base) {
    if (base.empty()) return L"";
    std::wstring path;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return L"";
    PROCESSENTRY32W pe{ sizeof(pe) };
    for (BOOL more = Process32FirstW(snap, &pe); more && path.empty(); more = Process32NextW(snap, &pe)) {
        if (StripExe(pe.szExeFile) != base) continue;
        if (HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID)) {
            wchar_t buf[1024]; DWORD n = 1024;
            if (QueryFullProcessImageNameW(hp, 0, buf, &n)) path.assign(buf, n);
            CloseHandle(hp);
        }
    }
    CloseHandle(snap);
    return path;
}

static bool ShellRun(const std::wstring& file) {
    SHELLEXECUTEINFOW sei{ sizeof(sei) };
    sei.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC; sei.lpFile = file.c_str(); sei.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&sei) != FALSE;
}

// Traz para a frente o app que está tocando (nos navegadores, a janela com a aba da mídia).
static void OpenMediaApp() {
    const MediaInfo& m = g_media;
    if (m.aumid.empty() && m.title.empty()) return;
    MediaMatch mm;
    mm.aumid = m.aumid; mm.aLow = ToLower(m.aumid); mm.base = StripExe(m.aumid); mm.title = ToLower(m.title);
    if (mm.aLow.find(L'!') != std::wstring::npos) mm.base.clear(); // app da Store: só o AUMID identifica
    EnumWindows(MediaEnum, (LPARAM)&mm);
    if (mm.best && BringToFront(mm.best)) return;
    // sem janela: app na bandeja ou janela fechada. Reabrir faz apps de instância única (Spotify, Discord...)
    // mostrarem a janela existente.
    if (mm.aLow.find(L'!') != std::wstring::npos) { ShellRun(L"shell:AppsFolder\\" + m.aumid); return; }
    std::wstring exe = RunningExePath(mm.base);
    if (!exe.empty() && ShellRun(exe)) return;
    if (m.aumid.find(L'\\') != std::wstring::npos && GetFileAttributesW(m.aumid.c_str()) != INVALID_FILE_ATTRIBUTES && ShellRun(m.aumid)) return;
    if (!m.aumid.empty() && !IsHexId(m.aumid)) ShellRun(L"shell:AppsFolder\\" + m.aumid); // "Chrome", "MSEdge"...
}

// Abre a lista de redes/dispositivos ao lado do painel, que continua aberto. Só fecha tudo ao clicar fora.
void ControlCenter::OpenFlyout(int el, int kind) {
    if (subOpen || Menu::IsOpen() || !g_bar) return;
    RECT a = ElScreenRect(el);
    a.left = x; a.right = x + w; // o submenu "sai" da borda do painel
    subOpen = true; flyShown = el; flyOpen = true; flyTick = GetTickCount64();
    SetTimer(hwnd, 3, 15, nullptr);
    Render();
    int res = kind < 0 ? OpenPrefsAt(&a, Menu::SIDE) : g_bar->OpenDropdown((MenuBar::Kind)kind, a, Menu::SIDE);
    subOpen = false; flyOpen = false; flyTick = GetTickCount64();
    SetTimer(hwnd, 3, 15, nullptr);
    if (!visible) return;
    if (GetForegroundWindow() != hwnd) { Hide(); return; } // algo (ex.: pedido de senha) tomou o foco
    POINT pt; GetCursorPos(&pt);
    RECT cr{ x, y, x + w, y + h };
    if (res == 0 && !Menu::ClosedByEsc && !PtInRect(&cr, pt)) { // clique fora de tudo: fecha o painel também
        Hide();
        if (g_bar->fg && IsWindow(g_bar->fg)) ActivateWindow(g_bar->fg);
    } else Render();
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
        else OpenFlyout(E_WIFI, MenuBar::K_NET);
        break;
    case E_BT:
        if (onCircle) { Radio_Set(RK_BT, Radio_State(RK_BT) != 1, [this] { if (visible) Render(); }); Render(); }
        else OpenFlyout(E_BT, MenuBar::K_BT);
        break;
    case E_DARK: dark = !dark; SetDarkMode(dark); Render(); break;
    case E_MEDIA: if (g_media.has) { OpenMediaApp(); Hide(); } break; // ativa antes de esconder: ainda temos o primeiro plano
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
    case E_SETTINGS: OpenFlyout(E_SETTINGS, -1); break;
    }
}

LRESULT ControlCenter::Handle(UINT m, WPARAM wp, LPARAM lp) {
    ScaleScope ss(scale);
    switch (m) {
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE && visible && dragEl < 0 && !subOpen) Hide();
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
        else if (wp == 2) RenderBars();
        else if (wp == 3) { // seta das pílulas
            ULONGLONG now = GetTickCount64();
            float dt = std::min(0.05f, (now - flyTick) / 1000.0f); flyTick = now;
            float st = dt / 0.2f;
            flyT = flyOpen ? std::min(1.0f, flyT + st) : std::max(0.0f, flyT - st);
            if (flyT == (flyOpen ? 1.0f : 0.0f)) { KillTimer(hwnd, 3); if (!flyOpen) flyShown = -1; }
            if (visible) Render();
        }
        return 0;
    case WM_APP_BRIGHTNESS: bright = (int)wp - 1; Render(); return 0;
    }
    return DefWindowProcW(hwnd, m, wp, lp);
}
