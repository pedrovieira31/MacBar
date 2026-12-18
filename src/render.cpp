// Helpers de renderização, tema, fontes, config e chamadas adiadas.
#include "app.h"

Theme g_theme;
Fonts g_fonts;
Config g_cfg;

// ================================================================== Surface
bool Surface::Ensure(int w, int h) {
    if (dc && w <= cw && h <= ch) return true;
    int nw = std::max(w, cw), nh = std::max(h, ch);
    Free();
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = nw;
    bi.bmiHeader.biHeight = -nh; // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    HDC screen = GetDC(nullptr);
    dc = CreateCompatibleDC(screen);
    ReleaseDC(nullptr, screen);
    void* p = nullptr;
    bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &p, nullptr, 0);
    if (!bmp) { DeleteDC(dc); dc = nullptr; return false; }
    bits = (BYTE*)p;
    old = (HBITMAP)SelectObject(dc, bmp);
    cw = nw; ch = nh;
    return true;
}

void Surface::Clear(int w, int h) {
    w = std::min(w, cw); h = std::min(h, ch);
    for (int y = 0; y < h; ++y) memset(bits + (size_t)y * cw * 4, 0, (size_t)w * 4);
}

void Surface::Present(HWND hwnd, int x, int y, int w, int h) {
    POINT dst{ x, y }; SIZE sz{ w, h }; POINT src{ 0, 0 };
    BLENDFUNCTION bf{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UpdateLayeredWindow(hwnd, nullptr, &dst, &sz, dc, &src, 0, &bf, ULW_ALPHA);
}

void Surface::PresentDirty(HWND hwnd, int x, int y, int w, int h, const RECT& dirty) {
    POINT dst{ x, y }; SIZE sz{ w, h }; POINT src{ 0, 0 };
    BLENDFUNCTION bf{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UPDATELAYEREDWINDOWINFO info{ sizeof(info) };
    info.pptDst = &dst; info.psize = &sz; info.hdcSrc = dc; info.pptSrc = &src; info.pblend = &bf;
    info.dwFlags = ULW_ALPHA; info.prcDirty = &dirty;
    if (!UpdateLayeredWindowIndirect(hwnd, &info)) Present(hwnd, x, y, w, h);
}

void Surface::PresentAlpha(HWND hwnd, int x, int y, int w, int h, int alpha) {
    POINT dst{ x, y }; SIZE sz{ w, h }; POINT src{ 0, 0 };
    BLENDFUNCTION bf{ AC_SRC_OVER, 0, (BYTE)std::clamp(alpha, 0, 255), AC_SRC_ALPHA };
    UpdateLayeredWindow(hwnd, nullptr, &dst, &sz, dc, &src, 0, &bf, ULW_ALPHA);
}

float EaseOutCubic(float t) { t = std::clamp(t, 0.0f, 1.0f); float u = 1 - t; return 1 - u * u * u; }
float EaseInOutCubic(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t < 0.5f ? 4 * t * t * t : 1 - std::pow(-2 * t + 2, 3.0f) / 2;
}

// Bloqueia por `ms` milissegundos desenhando quadros com alpha crescente (ou decrescente).
// Termina sempre no estado final exato (255 ao entrar; a janela é escondida/destruída por quem chamou ao sair).
void FadeWindow(Surface& s, HWND hwnd, int x, int y, int w, int h, bool fadeIn, int ms, int slidePx) {
    if (!hwnd || !s.dc) return;
    ULONGLONG t0 = GetTickCount64();
    for (;;) {
        float t = ms > 0 ? (float)(GetTickCount64() - t0) / ms : 1.0f;
        if (t >= 1.0f) break;
        float e = EaseOutCubic(t);
        float k = fadeIn ? e : 1 - e;
        int dy = (int)std::lround(slidePx * (fadeIn ? (1 - e) : e));
        s.PresentAlpha(hwnd, x, y + dy, w, h, (int)std::lround(255 * k));
        Sleep(6);
    }
    if (fadeIn) s.PresentAlpha(hwnd, x, y, w, h, 255);
}

void Surface::Free() {
    if (dc) { SelectObject(dc, old); DeleteObject(bmp); DeleteDC(dc); }
    dc = nullptr; bmp = old = nullptr; bits = nullptr; cw = ch = 0;
}

// ================================================================== theme
static G::Color A(int a, int r, int g, int b) { return G::Color((BYTE)a, (BYTE)r, (BYTE)g, (BYTE)b); }

void UpdateTheme() {
    bool dark;
    if (g_cfg.theme == 1) dark = false;
    else if (g_cfg.theme == 2) dark = true;
    else {
        DWORD v = 1, sz = sizeof(v);
        RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &v, &sz);
        dark = (v == 0);
    }
    Theme& t = g_theme;
    t.dark = dark;
    bool b = g_cfg.blur;
    if (dark) {
        t.barTint   = b ? A(120, 24, 24, 26) : A(238, 30, 30, 32);
        t.text      = A(255, 255, 255, 255);
        t.textDim   = A(150, 255, 255, 255);
        t.highlight = A(60, 255, 255, 255);
        t.dockTint  = A(212, 42, 42, 46);
        t.dockBorder = A(55, 255, 255, 255);
        t.dockBorderOuter = A(55, 0, 0, 0);
        t.dot       = A(220, 255, 255, 255);
        t.sep       = A(70, 255, 255, 255);
        t.labelBg   = A(235, 40, 40, 44);
        t.labelText = A(255, 240, 240, 240);
        t.panelTint = A(244, 34, 34, 38);
        t.panelBorder = A(45, 255, 255, 255);
        t.tile      = A(38, 255, 255, 255);
        t.tileHover = A(60, 255, 255, 255);
        t.menuTint  = A(246, 40, 40, 43);
        t.menuSep   = A(40, 255, 255, 255);
        t.track     = A(55, 255, 255, 255);
    } else {
        t.barTint   = b ? A(135, 246, 246, 248) : A(240, 244, 244, 246);
        t.text      = A(235, 0, 0, 0);
        t.textDim   = A(130, 0, 0, 0);
        t.highlight = A(40, 0, 0, 0);
        t.dockTint  = A(205, 248, 248, 250);
        t.dockBorder = A(110, 255, 255, 255);
        t.dockBorderOuter = A(30, 0, 0, 0);
        t.dot       = A(200, 0, 0, 0);
        t.sep       = A(55, 0, 0, 0);
        t.labelBg   = A(240, 246, 246, 248);
        t.labelText = A(255, 20, 20, 20);
        t.panelTint = A(246, 241, 241, 244);
        t.panelBorder = A(35, 0, 0, 0);
        t.tile      = A(150, 255, 255, 255);
        t.tileHover = A(210, 255, 255, 255);
        t.menuTint  = A(248, 246, 246, 248);
        t.menuSep   = A(30, 0, 0, 0);
        t.track     = A(38, 0, 0, 0);
    }
    t.accent = A(255, 10, 132, 255);
    t.onAccent = A(255, 255, 255, 255);
    ApplyMenuTheme();
}

// ================================================================== fonts
static G::Font* MakeFont(const wchar_t* fam, const wchar_t* fallback, float px, int style) {
    G::Font* f = new G::Font(fam, px, style, G::UnitPixel);
    if (f->GetLastStatus() != G::Ok || !f->IsAvailable()) {
        delete f;
        f = new G::Font(fallback, px, style, G::UnitPixel);
    }
    if (f->GetLastStatus() != G::Ok || !f->IsAvailable()) {
        delete f;
        f = new G::Font(G::FontFamily::GenericSansSerif(), px, style, G::UnitPixel);
    }
    return f;
}

static bool FontExists(const wchar_t* fam) {
    G::FontFamily ff(fam);
    return ff.GetLastStatus() == G::Ok && ff.IsAvailable();
}

static G::StringFormat* s_fmt = nullptr;
static G::StringFormat* s_center = nullptr;
static std::map<int, Fonts> s_fontCache;

static Fonts MakeFonts() { // usa a escala ativa (g_scale)
    Fonts f;
    const wchar_t* ui = FontExists(L"Segoe UI Variable Text") ? L"Segoe UI Variable Text" : L"Segoe UI";
    const wchar_t* uiB = FontExists(L"Segoe UI Variable Text Semibold") ? L"Segoe UI Variable Text Semibold" : L"Segoe UI Semibold";
    f.text = MakeFont(ui, L"Segoe UI", SF(13.5f), G::FontStyleRegular);
    f.bold = MakeFont(uiB, L"Segoe UI", SF(13.5f), FontExists(uiB) ? G::FontStyleRegular : G::FontStyleBold);
    f.small = MakeFont(ui, L"Segoe UI", SF(11.5f), G::FontStyleRegular);
    f.smallBold = MakeFont(uiB, L"Segoe UI", SF(12.5f), FontExists(uiB) ? G::FontStyleRegular : G::FontStyleBold);
    f.tiny = MakeFont(ui, L"Segoe UI", SF(10.5f), G::FontStyleRegular);
    f.big = MakeFont(ui, L"Segoe UI", SF(21), G::FontStyleRegular);
    const wchar_t* ic = FontExists(L"Segoe Fluent Icons") ? L"Segoe Fluent Icons" : L"Segoe MDL2 Assets";
    f.icon = MakeFont(ic, L"Segoe UI Symbol", SF(15), G::FontStyleRegular);
    f.iconBig = MakeFont(ic, L"Segoe UI Symbol", SF(22), G::FontStyleRegular);
    if (!s_fmt) {
        s_fmt = G::StringFormat::GenericTypographic()->Clone();
        s_fmt->SetFormatFlags(s_fmt->GetFormatFlags() | G::StringFormatFlagsMeasureTrailingSpaces | G::StringFormatFlagsNoWrap);
        s_center = G::StringFormat::GenericTypographic()->Clone();
        s_center->SetFormatFlags(s_center->GetFormatFlags() | G::StringFormatFlagsNoWrap);
        s_center->SetAlignment(G::StringAlignmentCenter);
        s_center->SetLineAlignment(G::StringAlignmentCenter);
        s_center->SetTrimming(G::StringTrimmingEllipsisCharacter);
    }
    f.fmt = s_fmt; f.center = s_center;
    return f;
}

Fonts FontsFor(float scale) {
    int key = (int)std::lround(scale * 100);
    auto it = s_fontCache.find(key);
    if (it != s_fontCache.end()) return it->second;
    float old = g_scale; g_scale = scale;
    Fonts f = MakeFonts();
    g_scale = old;
    return s_fontCache[key] = f;
}

void CreateFonts() { g_fonts = FontsFor(g_scale); }

ScaleScope::ScaleScope(float s) : oldScale(g_scale), oldFonts(g_fonts) {
    if (std::fabs(s - g_scale) > 0.001f) { g_scale = s; g_fonts = FontsFor(s); }
}
ScaleScope::~ScaleScope() { g_scale = oldScale; g_fonts = oldFonts; }

// ================================================================== monitores
static float DpiScale(HMONITOR hm) {
    UINT dx = 96, dy = 96;
    typedef HRESULT(WINAPI* GDFM)(HMONITOR, int, UINT*, UINT*);
    static HMODULE shcore = LoadLibraryExW(L"shcore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    auto fn = shcore ? (GDFM)(void*)GetProcAddress(shcore, "GetDpiForMonitor") : nullptr;
    if (!fn || FAILED(fn(hm, 0, &dx, &dy))) { HDC dc = GetDC(nullptr); dx = GetDeviceCaps(dc, LOGPIXELSX); ReleaseDC(nullptr, dc); }
    return dx / 96.0f;
}

MonInfo MonitorOf(HMONITOR h) {
    MonInfo m; m.h = h;
    MONITORINFO mi{ sizeof(mi) };
    if (GetMonitorInfoW(h, &mi)) { m.rc = mi.rcMonitor; m.work = mi.rcWork; m.primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0; }
    m.scale = DpiScale(h);
    return m;
}

MonInfo MonitorAt(POINT pt) { return MonitorOf(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST)); }

static BOOL CALLBACK MonEnumCb(HMONITOR h, HDC, LPRECT, LPARAM lp) {
    ((std::vector<MonInfo>*)lp)->push_back(MonitorOf(h));
    return TRUE;
}

std::vector<MonInfo> Monitors() {
    std::vector<MonInfo> v;
    EnumDisplayMonitors(nullptr, nullptr, MonEnumCb, (LPARAM)&v);
    std::stable_sort(v.begin(), v.end(), [](const MonInfo& a, const MonInfo& b) { return a.primary > b.primary; });
    return v;
}

void SetupGraphics(G::Graphics& g) {
    g.SetSmoothingMode(G::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(G::PixelOffsetModeHalf);
    g.SetTextRenderingHint(G::TextRenderingHintAntiAliasGridFit);
    g.SetInterpolationMode(G::InterpolationModeHighQualityBilinear);
    g.SetCompositingQuality(G::CompositingQualityHighSpeed);
}

void RoundRectPath(G::GraphicsPath& p, float x, float y, float w, float h, float r) {
    r = std::min(r, std::min(w, h) / 2.0f);
    if (r <= 0.5f) { p.AddRectangle(G::RectF(x, y, w, h)); return; }
    float d = r * 2;
    p.AddArc(x, y, d, d, 180, 90);
    p.AddArc(x + w - d, y, d, d, 270, 90);
    p.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    p.AddArc(x, y + h - d, d, d, 90, 90);
    p.CloseFigure();
}

void FillRoundRect(G::Graphics& g, const G::Color& c, float x, float y, float w, float h, float r) {
    G::GraphicsPath p; RoundRectPath(p, x, y, w, h, r);
    G::SolidBrush b(c); g.FillPath(&b, &p);
}

void StrokeRoundRect(G::Graphics& g, const G::Color& c, float width, float x, float y, float w, float h, float r) {
    G::GraphicsPath p; RoundRectPath(p, x, y, w, h, r);
    G::Pen pen(c, width); g.DrawPath(&pen, &p);
}

static G::Graphics* MeasureG() {
    static G::Bitmap* bmp = new G::Bitmap(1, 1, PixelFormat32bppPARGB);
    static G::Graphics* g = nullptr;
    if (!g) { g = new G::Graphics(bmp); SetupGraphics(*g); }
    return g;
}

float TextWidth(const std::wstring& s, G::Font* f) {
    if (s.empty()) return 0;
    G::RectF r;
    MeasureG()->MeasureString(s.c_str(), (INT)s.size(), f, G::PointF(0, 0), g_fonts.fmt, &r);
    return r.Width;
}

float FontLineHeight(G::Font* f) {
    G::FontFamily fam; f->GetFamily(&fam);
    int st = f->GetStyle();
    float em = fam.GetEmHeight(st);
    float asc = fam.GetCellAscent(st), desc = fam.GetCellDescent(st);
    return f->GetSize() * (asc + desc) / em;
}

void DrawTextAt(G::Graphics& g, const std::wstring& s, G::Font* f, const G::Color& c, float x, float cy) {
    G::SolidBrush b(c);
    float lh = FontLineHeight(f);
    g.DrawString(s.c_str(), (INT)s.size(), f, G::PointF(x, cy - lh / 2.0f), g_fonts.fmt, &b);
}

void DrawTextCentered(G::Graphics& g, const std::wstring& s, G::Font* f, const G::Color& c, float x, float y, float w, float h) {
    G::SolidBrush b(c);
    g.DrawString(s.c_str(), (INT)s.size(), f, G::RectF(x, y, w, h), g_fonts.center, &b);
}

void DrawGlyph(G::Graphics& g, wchar_t ch, G::Font* f, const G::Color& c, float cx, float cy) {
    float s = f->GetSize() * 2;
    G::SolidBrush b(c);
    wchar_t str[2] = { ch, 0 };
    g.DrawString(str, 1, f, G::RectF(cx - s / 2, cy - s / 2, s, s), g_fonts.center, &b);
}

std::wstring Ellipsize(const std::wstring& s, G::Font* f, float maxW) {
    if (TextWidth(s, f) <= maxW) return s;
    std::wstring t = s;
    while (!t.empty() && TextWidth(t + L"…", f) > maxW) t.pop_back();
    return t + L"…";
}

void DrawTextRight(G::Graphics& g, const std::wstring& s, G::Font* f, const G::Color& c, float right, float cy) {
    DrawTextAt(g, s, f, c, right - TextWidth(s, f), cy);
}

G::Color WithAlpha(const G::Color& c, int a) { return G::Color((BYTE)std::clamp(a, 0, 255), c.GetR(), c.GetG(), c.GetB()); }

void DrawWifiIcon(G::Graphics& g, const G::Color& on, const G::Color& off, float cx, float cy, int level, float k) {
    float baseY = cy + SF(5.5f) * k;
    for (int i = 0; i < 3; ++i) {
        float r = SF(4.0f + i * 3.6f) * k;
        G::Pen p(i < level ? on : off, SF(1.9f) * k);
        p.SetStartCap(G::LineCapRound); p.SetEndCap(G::LineCapRound);
        g.DrawArc(&p, cx - r, baseY - r, r * 2, r * 2, 225, 90);
    }
    G::SolidBrush b(level > 0 ? on : off);
    float d = SF(2.8f) * k;
    g.FillEllipse(&b, cx - d / 2, baseY - d / 2 - SF(0.3f), d, d);
}

void DrawCheck(G::Graphics& g, const G::Color& c, float cx, float cy, float k) {
    G::Pen p(c, SF(1.7f) * k); p.SetStartCap(G::LineCapRound); p.SetEndCap(G::LineCapRound); p.SetLineJoin(G::LineJoinRound);
    G::PointF pts[] = { { cx - SF(4.2f) * k, cy + SF(0.2f) * k }, { cx - SF(1.2f) * k, cy + SF(3.2f) * k }, { cx + SF(4.4f) * k, cy - SF(3.6f) * k } };
    g.DrawLines(&p, pts, 3);
}

// Seta (chevron) girada: angle 0 = aponta para cima, 90 = direita, 180 = baixo, 270/-90 = esquerda.
void DrawChevronAngled(G::Graphics& g, const G::Color& c, float cx, float cy, float angleDeg, float k) {
    G::GraphicsState st = g.Save();
    g.TranslateTransform(cx, cy);
    g.RotateTransform(angleDeg);
    G::Pen p(c, SF(1.7f) * k); p.SetStartCap(G::LineCapRound); p.SetEndCap(G::LineCapRound); p.SetLineJoin(G::LineJoinRound);
    G::PointF pts[] = { { -SF(4.5f) * k, SF(2.2f) * k }, { 0, -SF(2.3f) * k }, { SF(4.5f) * k, SF(2.2f) * k } };
    g.DrawLines(&p, pts, 3);
    g.Restore(st);
}

void DrawChevronRight(G::Graphics& g, const G::Color& c, float cx, float cy) {
    G::Pen p(c, SF(1.6f)); p.SetStartCap(G::LineCapRound); p.SetEndCap(G::LineCapRound); p.SetLineJoin(G::LineJoinRound);
    G::PointF pts[] = { { cx - SF(2), cy - SF(4) }, { cx + SF(2), cy }, { cx - SF(2), cy + SF(4) } };
    g.DrawLines(&p, pts, 3);
}

void DrawLock(G::Graphics& g, const G::Color& c, float cx, float cy) {
    FillRoundRect(g, c, cx - SF(4.5f), cy - SF(1), SF(9), SF(7), SF(1.5f));
    G::Pen p(c, SF(1.5f));
    g.DrawArc(&p, cx - SF(3), cy - SF(6), SF(6), SF(7), 180, 180);
    g.DrawLine(&p, cx - SF(3), cy - SF(2.5f), cx - SF(3), cy - SF(1));
    g.DrawLine(&p, cx + SF(3), cy - SF(2.5f), cx + SF(3), cy - SF(1));
}

void DrawSpeaker(G::Graphics& g, const G::Color& c, float cx, float cy, float vol, bool muted, float k) {
    float x = cx - SF(7) * k;
    G::PointF body[] = { { x, cy - SF(2.6f) * k }, { x + SF(3) * k, cy - SF(2.6f) * k }, { x + SF(7) * k, cy - SF(6) * k },
                         { x + SF(7) * k, cy + SF(6) * k }, { x + SF(3) * k, cy + SF(2.6f) * k }, { x, cy + SF(2.6f) * k } };
    G::SolidBrush b(c); g.FillPolygon(&b, body, 6);
    G::Pen p(c, SF(1.5f) * k); p.SetStartCap(G::LineCapRound); p.SetEndCap(G::LineCapRound);
    float wx = x + SF(8.5f) * k;
    if (muted) {
        g.DrawLine(&p, wx + SF(1) * k, cy - SF(3) * k, wx + SF(6) * k, cy + SF(3) * k);
        g.DrawLine(&p, wx + SF(6) * k, cy - SF(3) * k, wx + SF(1) * k, cy + SF(3) * k);
        return;
    }
    int waves = vol <= 0.01f ? 0 : vol < 0.34f ? 1 : vol < 0.67f ? 2 : 3;
    for (int i = 0; i < 3; ++i) {
        float r = SF(3.0f + i * 3.0f) * k;
        G::Pen pw(i < waves ? c : WithAlpha(c, c.GetA() / 3), SF(1.5f) * k);
        pw.SetStartCap(G::LineCapRound); pw.SetEndCap(G::LineCapRound);
        g.DrawArc(&pw, wx - r, cy - r, r * 2, r * 2, -50, 100);
    }
}

void DrawSwitch(G::Graphics& g, float x, float cy, bool on, bool enabled) {
    float w = SF(30), h = SF(18);
    G::Color bg = on ? g_theme.accent : (g_theme.dark ? G::Color(80, 255, 255, 255) : G::Color(45, 0, 0, 0));
    if (!enabled) bg = WithAlpha(bg, bg.GetA() / 2);
    FillRoundRect(g, bg, x, cy - h / 2, w, h, h / 2);
    float d = h - SF(3);
    float kx = on ? x + w - d - SF(1.5f) : x + SF(1.5f);
    G::SolidBrush kb(G::Color(255, 255, 255, 255));
    G::Pen ring(G::Color(30, 0, 0, 0), SF(0.8f));
    g.FillEllipse(&kb, kx, cy - d / 2, d, d);
    g.DrawEllipse(&ring, kx, cy - d / 2, d, d);
}

void DrawSparkline(G::Graphics& g, const std::vector<float>& v, int maxN, float x, float y, float w, float h, const G::Color& c, bool fill) {
    if (v.size() < 2) return;
    int n = (int)v.size();
    int start = std::max(0, n - maxN);
    float step = w / (maxN - 1);
    std::vector<G::PointF> pts;
    float x0 = x + w - (n - start - 1) * step;
    for (int i = start; i < n; ++i) {
        float vv = std::clamp(v[i], 0.0f, 1.0f);
        pts.push_back(G::PointF(x0 + (i - start) * step, y + h - vv * h));
    }
    if (fill) {
        std::vector<G::PointF> poly = pts;
        poly.push_back(G::PointF(pts.back().X, y + h));
        poly.push_back(G::PointF(pts.front().X, y + h));
        G::SolidBrush b(WithAlpha(c, 70));
        g.FillPolygon(&b, poly.data(), (INT)poly.size());
    }
    G::Pen p(c, SF(1.3f)); p.SetLineJoin(G::LineJoinRound);
    g.DrawLines(&p, pts.data(), (INT)pts.size());
}

// ================================================================== blur / menus
struct ACCENTPOLICY { int AccentState; int AccentFlags; DWORD GradientColor; int AnimationId; };
struct WINCOMPATTRDATA { int Attribute; PVOID Data; SIZE_T SizeOfData; };

void EnableBlur(HWND hwnd, bool enable) {
    typedef BOOL(WINAPI* SWCA)(HWND, WINCOMPATTRDATA*);
    static SWCA fn = (SWCA)(void*)GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute");
    if (!fn) return;
    ACCENTPOLICY ap{ enable ? 3 : 0, 0, 0, 0 }; // 3 = ACCENT_ENABLE_BLURBEHIND
    WINCOMPATTRDATA d{ 19, &ap, sizeof(ap) };    // 19 = WCA_ACCENT_POLICY
    fn(hwnd, &d);
}

void ApplyMenuTheme() {
    if (g_build < 18362) return;
    static HMODULE ux = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!ux) return;
    typedef int(WINAPI* SetMode)(int);
    typedef void(WINAPI* Flush)();
    auto setMode = (SetMode)(void*)GetProcAddress(ux, MAKEINTRESOURCEA(135));
    auto flush = (Flush)(void*)GetProcAddress(ux, MAKEINTRESOURCEA(136));
    if (setMode) setMode(g_theme.dark ? 2 : 3); // ForceDark / ForceLight
    if (flush) flush();
}

HWND CreatePopup(const wchar_t* cls, WNDPROC proc, DWORD exStyle, HWND owner, void* self) {
    WNDCLASSEXW wc{ sizeof(wc) };
    if (!GetClassInfoExW(g_hInst, cls, &wc)) {
        wc = WNDCLASSEXW{ sizeof(wc) };
        wc.lpfnWndProc = proc;
        wc.hInstance = g_hInst;
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wc.lpszClassName = cls;
        RegisterClassExW(&wc);
    }
    return CreateWindowExW(exStyle, cls, APP_NAME, WS_POPUP, 0, 0, 1, 1, owner, nullptr, g_hInst, self);
}

// ================================================================== deferred calls
#define WM_DEFER_POST (WM_APP + 60)
static HWND s_defer = nullptr;
static std::map<UINT_PTR, std::function<void()>> s_tasks;
static UINT_PTR s_nextId = 100;

static LRESULT CALLBACK DeferProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_DEFER_POST) {
        auto p = (std::function<void()>*)lp;
        (*p)(); delete p;
        return 0;
    }
    if (m == WM_TIMER) {
        KillTimer(h, wp);
        auto it = s_tasks.find(wp);
        if (it != s_tasks.end()) { auto fn = std::move(it->second); s_tasks.erase(it); fn(); }
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

void InitDeferred() {
    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = DeferProc; wc.hInstance = g_hInst; wc.lpszClassName = L"MacBarDefer";
    RegisterClassExW(&wc);
    s_defer = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, g_hInst, nullptr);
}


void PostUi(std::function<void()> fn) {
    auto p = new std::function<void()>(std::move(fn));
    if (!PostMessageW(s_defer, WM_DEFER_POST, 0, (LPARAM)p)) delete p;
}

// fila simples para uma única thread de trabalho MTA (rádios, varreduras, Bluetooth, lista de apps)
static CRITICAL_SECTION s_qLock;
static HANDLE s_qEvent = nullptr;
static std::vector<std::function<void()>> s_queue;

static DWORD WINAPI WorkerThread(LPVOID) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    for (;;) {
        WaitForSingleObject(s_qEvent, INFINITE);
        for (;;) {
            std::function<void()> job;
            EnterCriticalSection(&s_qLock);
            if (!s_queue.empty()) { job = std::move(s_queue.front()); s_queue.erase(s_queue.begin()); }
            LeaveCriticalSection(&s_qLock);
            if (!job) break;
            job();
        }
    }
}

void RunAsync(std::function<void()> fn) {
    if (!s_qEvent) {
        InitializeCriticalSection(&s_qLock);
        s_qEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        HANDLE th = CreateThread(nullptr, 256 * 1024, WorkerThread, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
        if (th) { SetThreadPriority(th, THREAD_PRIORITY_BELOW_NORMAL); CloseHandle(th); }
    }
    EnterCriticalSection(&s_qLock);
    s_queue.push_back(std::move(fn));
    LeaveCriticalSection(&s_qLock);
    SetEvent(s_qEvent);
}

void RunLater(UINT ms, std::function<void()> fn) {
    UINT_PTR id = s_nextId++;
    s_tasks[id] = std::move(fn);
    SetTimer(s_defer, id, ms ? ms : 1, nullptr);
}

// ================================================================== config (INI UTF-16)
std::wstring ConfigDir() {
    wchar_t* p = nullptr; std::wstring d;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &p))) { d = p; CoTaskMemFree(p); }
    d += L"\\MacBar";
    CreateDirectoryW(d.c_str(), nullptr);
    return d;
}
std::wstring ConfigPath() { return ConfigDir() + L"\\MacBar.ini"; }

static int IniInt(const wchar_t* sec, const wchar_t* key, int def) {
    return (int)GetPrivateProfileIntW(sec, key, def, ConfigPath().c_str());
}
static std::wstring IniStr(const wchar_t* sec, const wchar_t* key, const wchar_t* def) {
    wchar_t buf[1024];
    GetPrivateProfileStringW(sec, key, def, buf, 1024, ConfigPath().c_str());
    return buf;
}
static void IniSet(const wchar_t* sec, const wchar_t* key, const std::wstring& v) {
    WritePrivateProfileStringW(sec, key, v.c_str(), ConfigPath().c_str());
}

static std::wstring AppPath(const wchar_t* exe) {
    std::wstring key = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\"; key += exe;
    wchar_t buf[MAX_PATH]; DWORD sz = sizeof(buf);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, key.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, buf, &sz) == ERROR_SUCCESS) return buf;
    sz = sizeof(buf);
    if (RegGetValueW(HKEY_CURRENT_USER, key.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, buf, &sz) == ERROR_SUCCESS) return buf;
    return L"";
}

static std::vector<std::wstring> DefaultPinned() {
    std::vector<std::wstring> v;
    wchar_t win[MAX_PATH]; GetWindowsDirectoryW(win, MAX_PATH);
    v.push_back(std::wstring(win) + L"\\explorer.exe");
    std::wstring edge = AppPath(L"msedge.exe"); if (!edge.empty()) v.push_back(edge);
    std::wstring chrome = AppPath(L"chrome.exe"); if (!chrome.empty()) v.push_back(chrome);
    v.push_back(L"shell:AppsFolder\\Microsoft.WindowsTerminal_8wekyb3d8bbwe!App");
    v.push_back(std::wstring(win) + L"\\System32\\notepad.exe");
    v.push_back(L"shell:AppsFolder\\Microsoft.WindowsCalculator_8wekyb3d8bbwe!App");
    v.push_back(L"shell:AppsFolder\\windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel");
    return v;
}

static void EnsureUnicodeIni() {
    std::wstring p = ConfigPath();
    if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) return;
    HANDLE f = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f != INVALID_HANDLE_VALUE) {
        const char* hdr =
            "\xFF\xFE"; // BOM UTF-16LE
        DWORD wr; WriteFile(f, hdr, 2, &wr, nullptr);
        const wchar_t* body =
            L"; MacBar - configuracoes. Edite e use \"Recarregar configuracoes\" no menu do logo.\r\n";
        WriteFile(f, body, (DWORD)(wcslen(body) * 2), &wr, nullptr);
        CloseHandle(f);
    }
}

void LoadConfig() {
    EnsureUnicodeIni();
    bool fresh = IniInt(L"Geral", L"Versao", 0) == 0;
    Config& c = g_cfg;
    c.hideTaskbar   = IniInt(L"Geral", L"OcultarBarraDeTarefas", 1) != 0;
    c.blur          = IniInt(L"Geral", L"Desfoque", 1) != 0;
    c.eco           = IniInt(L"Geral", L"ModoEco", 1) != 0;
    c.theme         = IniInt(L"Geral", L"Tema", 0);
    c.searchHotkey  = IniInt(L"Geral", L"AtalhoBusca", 1) != 0;
    c.barHeight     = std::clamp(IniInt(L"Barra", L"Altura", 28), 20, 48);
    c.showBattery   = IniInt(L"Barra", L"MostrarBateria", 1) != 0;
    c.showSeconds   = IniInt(L"Barra", L"MostrarSegundos", 0) != 0;
    c.showBatteryPct = IniInt(L"Barra", L"PorcentagemBateria", 1) != 0;
    c.showSound     = IniInt(L"Barra", L"MostrarSom", 1) != 0;
    c.showMonitor   = IniInt(L"Barra", L"MonitorRecursos", 1) != 0;
    c.monitorInterval = std::clamp(IniInt(L"Barra", L"IntervaloMonitor", 2), 1, 10);
    c.ownTray       = IniInt(L"Barra", L"IconesBandeja", 1) != 0;
    c.trayMax       = std::clamp(IniInt(L"Barra", L"MaxIconesBandeja", 10), 0, 40);
    c.iconSize      = std::clamp(IniInt(L"Dock", L"TamanhoIcone", 48), 24, 96);
    c.magnification = std::clamp((float)_wtof(IniStr(L"Dock", L"Ampliacao", L"1.6").c_str()), 1.0f, 2.5f);
    {
        int legacy = IniInt(L"Dock", L"OcultarAutomaticamente", 0);
        c.dockMode = std::clamp(IniInt(L"Dock", L"Modo", legacy ? 2 : 1), 0, 2);
    }
    c.dockOthers    = std::clamp(IniInt(L"Monitores", L"DockOutrosMonitores", 1), 0, 2);
    c.barMirror     = IniInt(L"Monitores", L"EspelharBarra", 0) != 0;
    c.clickMinimizes = IniInt(L"Dock", L"CliqueMinimiza", 1) != 0;
    c.origTaskbarState = IniInt(L"Interno", L"EstadoOriginalBarraTarefas", -1);

    c.pinned.clear();
    std::vector<wchar_t> buf(32768);
    DWORD n = GetPrivateProfileSectionW(L"Fixados", buf.data(), (DWORD)buf.size(), ConfigPath().c_str());
    for (const wchar_t* p = buf.data(); p < buf.data() + n && *p; p += wcslen(p) + 1) {
        const wchar_t* eq = wcschr(p, L'=');
        std::wstring v = eq ? eq + 1 : p;
        if (!v.empty()) c.pinned.push_back(v);
    }
    if (fresh && c.pinned.empty()) {
        c.pinned = DefaultPinned();
        SaveConfig();
        SavePinned();
    }
}

void SaveConfig() {
    Config& c = g_cfg;
    IniSet(L"Geral", L"Versao", L"1");
    IniSet(L"Geral", L"OcultarBarraDeTarefas", c.hideTaskbar ? L"1" : L"0");
    IniSet(L"Geral", L"Desfoque", c.blur ? L"1" : L"0");
    IniSet(L"Geral", L"ModoEco", c.eco ? L"1" : L"0");
    IniSet(L"Geral", L"Tema", std::to_wstring(c.theme));
    IniSet(L"Geral", L"AtalhoBusca", c.searchHotkey ? L"1" : L"0");
    IniSet(L"Barra", L"Altura", std::to_wstring(c.barHeight));
    IniSet(L"Barra", L"MostrarBateria", c.showBattery ? L"1" : L"0");
    IniSet(L"Barra", L"MostrarSegundos", c.showSeconds ? L"1" : L"0");
    IniSet(L"Barra", L"PorcentagemBateria", c.showBatteryPct ? L"1" : L"0");
    IniSet(L"Barra", L"MostrarSom", c.showSound ? L"1" : L"0");
    IniSet(L"Barra", L"MonitorRecursos", c.showMonitor ? L"1" : L"0");
    IniSet(L"Barra", L"IntervaloMonitor", std::to_wstring(c.monitorInterval));
    IniSet(L"Barra", L"IconesBandeja", c.ownTray ? L"1" : L"0");
    IniSet(L"Barra", L"MaxIconesBandeja", std::to_wstring(c.trayMax));
    IniSet(L"Dock", L"TamanhoIcone", std::to_wstring(c.iconSize));
    wchar_t mg[32]; swprintf(mg, 32, L"%.2f", c.magnification);
    IniSet(L"Dock", L"Ampliacao", mg);
    IniSet(L"Dock", L"Modo", std::to_wstring(c.dockMode));
    IniSet(L"Monitores", L"DockOutrosMonitores", std::to_wstring(c.dockOthers));
    IniSet(L"Monitores", L"EspelharBarra", c.barMirror ? L"1" : L"0");
    WritePrivateProfileStringW(L"Dock", L"OcultarAutomaticamente", nullptr, ConfigPath().c_str());
    IniSet(L"Dock", L"CliqueMinimiza", c.clickMinimizes ? L"1" : L"0");
}

void SavePinned() {
    std::wstring sec;
    for (size_t i = 0; i < g_cfg.pinned.size(); ++i) {
        sec += std::to_wstring(i + 1) + L"=" + g_cfg.pinned[i];
        sec.push_back(L'\0');
    }
    sec.push_back(L'\0');
    WritePrivateProfileSectionW(L"Fixados", sec.c_str(), ConfigPath().c_str());
}
