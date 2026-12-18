// Menus suspensos estilo macOS (substituem os menus nativos do Windows).
// Os hooks de mouse/teclado de baixo nível existem SÓ enquanto um menu está aberto: custo zero no resto do tempo.
#include "app.h"

namespace Menu {
std::function<int(POINT)> BarHit;
std::function<bool(POINT)> BarPass;
int BarCurrent = -1;
bool ClosedByEsc = false;

Row Item(const std::wstring& text, std::function<void(Row&)> act, const std::wstring& right) {
    Row r; r.type = Row::Item; r.text = text; r.act = std::move(act); r.right = right; return r;
}
Row Sep() { Row r; r.type = Row::Sep; return r; }
Row Header(const std::wstring& text, const std::wstring& right) { Row r; r.type = Row::Header; r.text = text; r.right = right; return r; }
Row Toggle(const std::wstring& text, bool on, std::function<void(Row&)> act) {
    Row r; r.type = Row::Toggle; r.text = text; r.on = on; r.act = std::move(act); return r;
}
Row Slider(float value, wchar_t glyph, std::function<void(Row&)> act) {
    Row r; r.type = Row::Slider; r.value = value; r.glyph = glyph; r.act = std::move(act); return r;
}
Row Info(const std::wstring& text, const std::wstring& right, const std::wstring& sub) {
    Row r; r.type = Row::Info; r.text = text; r.right = right; r.sub = sub; return r;
}
Row Sub(const std::wstring& text, std::vector<Row> children) {
    Row r; r.type = Row::Item; r.text = text; r.children = std::move(children); return r;
}

namespace {
enum : UINT { WM_MENU_MOVE = WM_APP + 200, WM_MENU_DOWN, WM_MENU_UP, WM_MENU_WHEEL, WM_MENU_KEY, WM_MENU_CLOSE };

struct Level {
    HWND hwnd = nullptr;
    std::vector<Row> rows;
    std::vector<float> tops;
    float contentH = 0, textLeft = 0;
    int x = 0, y = 0, w = 0, h = 0;
    int rgnW = 0, rgnH = 0;
    float scroll = 0;
    int hover = -1;
    int parentRow = -1;
    Surface surf;
};

std::vector<Level*> s_lv;
Builder s_builder;
RECT s_anchor{};
int s_flags = 0;
float s_minW = 0;
bool s_open = false;
int s_result = 0;
std::function<void(Row&)> s_resultAct;
Row s_resultRow;
int s_switch = -1;
bool s_armed = false;
bool s_passive = false;   // um menu/janela de outro app está aberto sobre o nosso: não interceptamos mais o mouse/teclado
HHOOK s_mh = nullptr, s_kh = nullptr;
HWND s_sink = nullptr;
int s_dragL = -1, s_dragR = -1;
LONG s_movePending = 0;
POINT s_movePt{};
float s_scale = 1.0f;     // escala do monitor onde o menu abriu
RECT s_monRc{};           // monitor onde o menu abriu

float P() { return SF(5); }

float RowH(const Row& r) {
    switch (r.type) {
    case Row::Item: return SF(r.sub.empty() ? 24.0f : 38.0f);
    case Row::Sep: return SF(11);
    case Row::Header: return SF(26);
    case Row::Toggle: return SF(34);
    case Row::Slider: return SF(34);
    case Row::Info: return SF(r.sub.empty() ? 22.0f : 38.0f);
    case Row::Graph: return SF(68);
    case Row::Calendar: return SF(236);
    }
    return SF(24);
}

bool HasIcon(const Row& r) { return r.glyph || r.bmp || r.wifi >= 0; }
bool Hoverable(const Row& r) { return r.enabled && (r.type == Row::Item || r.type == Row::Toggle); }

void Measure(Level* lv) {
    bool icons = false;
    for (auto& r : lv->rows) if (r.type == Row::Item && HasIcon(r)) icons = true;
    lv->textLeft = SF(icons ? 50.0f : 26.0f);
    float maxW = 0, y = 0;
    lv->tops.clear();
    for (auto& r : lv->rows) {
        lv->tops.push_back(y);
        y += RowH(r);
        float w = 0;
        switch (r.type) {
        case Row::Item: {
            float tw = std::max(TextWidth(r.text, r.bold ? g_fonts.bold : g_fonts.text), TextWidth(r.sub, g_fonts.small));
            w = lv->textLeft + tw + SF(14);
            if (!r.right.empty()) w += SF(26) + TextWidth(r.right, g_fonts.text);
            if (!r.children.empty()) w += SF(20);
            if (r.lock) w += SF(20);
            break;
        }
        case Row::Header: w = SF(14) + TextWidth(r.text, g_fonts.smallBold) + SF(24) + TextWidth(r.right, g_fonts.small) + SF(14); break;
        case Row::Toggle: w = SF(14) + TextWidth(r.text, g_fonts.bold) + SF(64); break;
        case Row::Info: {
            float left = HasIcon(r) ? SF(40) : SF(14);
            w = left + std::max(TextWidth(r.text, g_fonts.text), TextWidth(r.sub, g_fonts.small)) + SF(24) + TextWidth(r.right, g_fonts.text) + SF(14);
            break;
        }
        case Row::Slider: case Row::Graph: w = SF(250); break;
        case Row::Calendar: w = SF(258); break;
        default: break;
        }
        maxW = std::max(maxW, w);
    }
    lv->contentH = y;
    lv->w = (int)std::ceil(std::clamp(std::max(maxW, s_minW), SF(190), SF(480)));
    float maxH = (float)(s_monRc.bottom - s_monRc.top) - SF((float)g_cfg.barHeight) - SF(20);
    lv->h = (int)std::ceil(std::min(lv->contentH + P() * 2, maxH));
    lv->scroll = std::clamp(lv->scroll, 0.0f, std::max(0.0f, lv->contentH - (lv->h - P() * 2)));
}

void ClampToMonitor(Level* lv) {
    lv->x = std::clamp(lv->x, (int)s_monRc.left + 4, (int)s_monRc.right - 4 - lv->w);
    lv->y = std::clamp(lv->y, (int)s_monRc.top, (int)s_monRc.bottom - lv->h);
}

void PositionRoot(Level* lv) {
    if (s_flags & SIDE) {
        lv->x = s_anchor.left - lv->w - S(8);
        if (lv->x < s_monRc.left + 4) lv->x = s_anchor.right + S(8);
        lv->y = s_anchor.top - S(5);
    } else if (s_flags & UP) {
        lv->x = (s_flags & CENTER) ? (s_anchor.left + s_anchor.right) / 2 - lv->w / 2 : s_anchor.left;
        lv->y = s_anchor.top - lv->h - S(8);
    } else {
        lv->x = (s_flags & CENTER) ? (s_anchor.left + s_anchor.right) / 2 - lv->w / 2 : s_anchor.left - ((s_flags & BAR) ? S(5) : 0);
        lv->y = s_anchor.bottom + S((s_flags & BAR) ? 1.0f : 4.0f);
    }
    ClampToMonitor(lv);
}

LRESULT CALLBACK LevelProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (m == WM_SETCURSOR) { SetCursor(LoadCursor(nullptr, IDC_ARROW)); return TRUE; }
    return DefWindowProcW(h, m, wp, lp);
}

void SunIcon(G::Graphics& g, const G::Color& c, float cx, float cy) {
    G::SolidBrush b(c);
    float r = SF(3.2f);
    g.FillEllipse(&b, cx - r, cy - r, r * 2, r * 2);
    G::Pen p(c, SF(1.3f)); p.SetStartCap(G::LineCapRound); p.SetEndCap(G::LineCapRound);
    for (int i = 0; i < 8; ++i) {
        float a = i * 3.14159265f / 4;
        g.DrawLine(&p, cx + std::cos(a) * SF(5.2f), cy + std::sin(a) * SF(5.2f), cx + std::cos(a) * SF(7), cy + std::sin(a) * SF(7));
    }
}

static const wchar_t* kMonths[] = { L"Janeiro", L"Fevereiro", L"Março", L"Abril", L"Maio", L"Junho", L"Julho",
                                    L"Agosto", L"Setembro", L"Outubro", L"Novembro", L"Dezembro" };

int DaysIn(int y, int m) {
    static const int d[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) return 29;
    return d[m - 1];
}
int Weekday1(int y, int m) {
    SYSTEMTIME st{}; st.wYear = (WORD)y; st.wMonth = (WORD)m; st.wDay = 1;
    FILETIME ft; SystemTimeToFileTime(&st, &ft); FileTimeToSystemTime(&ft, &st);
    return st.wDayOfWeek;
}

void DrawCalendar(G::Graphics& g, const Row& r, float w, float y) {
    const Theme& t = g_theme;
    std::wstring title = std::wstring(kMonths[r.month - 1]) + L" " + std::to_wstring(r.year);
    DrawTextAt(g, title, g_fonts.bold, t.text, SF(16), y + SF(18));
    // setas
    G::Pen p(t.text, SF(1.7f)); p.SetStartCap(G::LineCapRound); p.SetEndCap(G::LineCapRound); p.SetLineJoin(G::LineJoinRound);
    float ax = w - SF(52), bx = w - SF(24), ay = y + SF(18);
    G::PointF l[] = { { ax + SF(2.5f), ay - SF(5) }, { ax - SF(2.5f), ay }, { ax + SF(2.5f), ay + SF(5) } };
    G::PointF rr[] = { { bx - SF(2.5f), ay - SF(5) }, { bx + SF(2.5f), ay }, { bx - SF(2.5f), ay + SF(5) } };
    g.DrawLines(&p, l, 3); g.DrawLines(&p, rr, 3);
    static const wchar_t* wd[] = { L"D", L"S", L"T", L"Q", L"Q", L"S", L"S" };
    float gx = SF(12), cw = (w - SF(24)) / 7, ch = SF(28);
    for (int i = 0; i < 7; ++i) DrawTextCentered(g, wd[i], g_fonts.small, t.textDim, gx + i * cw, y + SF(36), cw, SF(18));
    SYSTEMTIME now; GetLocalTime(&now);
    int first = Weekday1(r.year, r.month), days = DaysIn(r.year, r.month);
    int py = r.month == 1 ? r.year - 1 : r.year, pm = r.month == 1 ? 12 : r.month - 1;
    int prevDays = DaysIn(py, pm);
    for (int cell = 0; cell < 42; ++cell) {
        int col = cell % 7, row = cell / 7;
        int day = cell - first + 1;
        bool inMonth = day >= 1 && day <= days;
        int shown = inMonth ? day : (day < 1 ? prevDays + day : day - days);
        float cx = gx + col * cw, cy = y + SF(56) + row * ch;
        bool today = inMonth && now.wYear == r.year && now.wMonth == r.month && now.wDay == day;
        if (today) {
            float d = SF(26);
            G::SolidBrush b(t.accent);
            g.FillEllipse(&b, cx + cw / 2 - d / 2, cy + ch / 2 - d / 2, d, d);
        }
        G::Color c = today ? t.onAccent : inMonth ? t.text : WithAlpha(t.textDim, 80);
        DrawTextCentered(g, std::to_wstring(shown), today ? g_fonts.smallBold : g_fonts.small, c, cx, cy, cw, ch);
    }
}

void DrawRow(G::Graphics& g, Level* lv, int i, float y) {
    const Theme& t = g_theme;
    Row& r = lv->rows[i];
    float rh = RowH(r), w = (float)lv->w, cy = y + rh / 2;
    bool hov = lv->hover == i;
    switch (r.type) {
    case Row::Sep: {
        G::Pen p(t.menuSep, std::max(1.0f, SF(1)));
        g.DrawLine(&p, SF(12), cy, w - SF(12), cy);
        break;
    }
    case Row::Header:
        DrawTextAt(g, r.text, g_fonts.smallBold, t.textDim, SF(14), cy + SF(1));
        if (!r.right.empty()) DrawTextRight(g, r.right, g_fonts.small, t.textDim, w - SF(14), cy + SF(1));
        break;
    case Row::Item: {
        bool active = hov && r.enabled;
        if (active) FillRoundRect(g, t.accent, P(), y, w - P() * 2, rh, SF(5));
        G::Color tc = active ? t.onAccent : r.enabled ? t.text : WithAlpha(t.textDim, 90);
        G::Color dc = active ? WithAlpha(t.onAccent, 210) : t.textDim;
        if (r.checked) DrawCheck(g, tc, SF(16), cy);
        float ix = SF(37);
        if (r.bmp) {
            float s = SF(16);
            g.DrawImage(r.bmp, G::RectF(ix - s / 2, cy - s / 2, s, s));
        } else if (r.wifi >= 0) {
            DrawWifiIcon(g, tc, WithAlpha(tc, 70), ix, cy - SF(1), r.wifi, 0.8f);
        } else if (r.glyph) {
            DrawGlyph(g, r.glyph, g_fonts.icon, tc, ix, cy);
        }
        float rightEdge = w - SF(14);
        if (!r.children.empty()) { DrawChevronRight(g, tc, w - SF(16), cy); rightEdge -= SF(16); }
        if (r.lock) { DrawLock(g, dc, rightEdge - SF(5), cy); rightEdge -= SF(18); }
        float maxText = rightEdge - lv->textLeft - (r.right.empty() ? 0 : TextWidth(r.right, g_fonts.text) + SF(20));
        if (r.sub.empty()) {
            DrawTextAt(g, Ellipsize(r.text, r.bold ? g_fonts.bold : g_fonts.text, maxText), r.bold ? g_fonts.bold : g_fonts.text, tc, lv->textLeft, cy);
        } else {
            DrawTextAt(g, Ellipsize(r.text, r.bold ? g_fonts.bold : g_fonts.text, maxText), r.bold ? g_fonts.bold : g_fonts.text, tc, lv->textLeft, y + SF(13));
            DrawTextAt(g, Ellipsize(r.sub, g_fonts.small, maxText), g_fonts.small, dc, lv->textLeft, y + SF(28));
        }
        if (!r.right.empty()) DrawTextRight(g, r.right, g_fonts.text, dc, rightEdge, cy);
        break;
    }
    case Row::Toggle:
        if (hov) FillRoundRect(g, t.tileHover, P(), y, w - P() * 2, rh, SF(6));
        DrawTextAt(g, r.text, g_fonts.bold, r.enabled ? t.text : t.textDim, SF(14), cy);
        DrawSwitch(g, w - SF(14) - SF(30), cy, r.on, r.enabled);
        break;
    case Row::Slider: {
        float tx = SF(14), tw = w - SF(28), th = SF(20), ty = cy - th / 2;
        FillRoundRect(g, t.track, tx, ty, tw, th, th / 2);
        float v = std::clamp(r.value, 0.0f, 1.0f);
        float fw = th + (tw - th) * v;
        FillRoundRect(g, r.enabled ? G::Color(245, 255, 255, 255) : G::Color(90, 255, 255, 255), tx, ty, fw, th, th / 2);
        G::SolidBrush kb(G::Color(255, 255, 255, 255)); G::Pen ring(G::Color(45, 0, 0, 0), SF(1));
        g.FillEllipse(&kb, tx + fw - th, ty, th, th); g.DrawEllipse(&ring, tx + fw - th, ty, th, th);
        G::Color ic(190, 50, 50, 50);
        if (r.glyph == 1) DrawSpeaker(g, ic, tx + th / 2 + SF(1), cy, v, false, 0.6f);
        else if (r.glyph == 2) SunIcon(g, ic, tx + th / 2, cy);
        else if (r.glyph) DrawGlyph(g, r.glyph, g_fonts.small, ic, tx + th / 2, cy);
        break;
    }
    case Row::Info: {
        float left = SF(14);
        if (r.bmp) { float s = SF(16); g.DrawImage(r.bmp, G::RectF(SF(16), cy - s / 2, s, s)); left = SF(40); }
        else if (r.glyph) { DrawGlyph(g, r.glyph, g_fonts.icon, t.textDim, SF(24), cy); left = SF(40); }
        float rightW = r.right.empty() ? 0 : TextWidth(r.right, g_fonts.text) + SF(16);
        float maxText = w - left - SF(14) - rightW;
        if (r.sub.empty()) DrawTextAt(g, Ellipsize(r.text, r.bold ? g_fonts.bold : g_fonts.text, maxText), r.bold ? g_fonts.bold : g_fonts.text, t.text, left, cy);
        else {
            DrawTextAt(g, Ellipsize(r.text, r.bold ? g_fonts.bold : g_fonts.text, maxText), r.bold ? g_fonts.bold : g_fonts.text, t.text, left, y + SF(13));
            DrawTextAt(g, Ellipsize(r.sub, g_fonts.small, maxText), g_fonts.small, t.textDim, left, y + SF(28));
        }
        if (!r.right.empty()) DrawTextRight(g, r.right, g_fonts.text, t.textDim, w - SF(14), r.sub.empty() ? cy : y + SF(13));
        break;
    }
    case Row::Graph: {
        DrawTextAt(g, r.text, g_fonts.smallBold, t.text, SF(14), y + SF(14));
        if (!r.right.empty()) DrawTextRight(g, r.right, g_fonts.small, t.textDim, w - SF(14), y + SF(14));
        float gx = SF(14), gy = y + SF(26), gw = w - SF(28), gh = SF(36);
        FillRoundRect(g, WithAlpha(t.track, t.track.GetA() / 2), gx, gy, gw, gh, SF(5));
        G::GraphicsState st = g.Save();
        G::GraphicsPath clip; RoundRectPath(clip, gx, gy, gw, gh, SF(5)); g.SetClip(&clip, G::CombineModeIntersect);
        DrawSparkline(g, r.graph, 60, gx, gy + SF(2), gw, gh - SF(2), r.color, true);
        g.Restore(st);
        break;
    }
    case Row::Calendar: DrawCalendar(g, r, w, y); break;
    }
}

void Render(Level* lv) {
    if (!lv->hwnd) return;
    ScaleScope ss(s_scale);
    if (!lv->surf.Ensure(lv->w, lv->h)) return;
    lv->surf.Clear(lv->w, lv->h);
    G::Bitmap* bmp = lv->surf.Wrap(lv->w, lv->h);
    {
        G::Graphics g(bmp);
        SetupGraphics(g);
        float R = SF(10);
        FillRoundRect(g, g_theme.menuTint, 0, 0, (float)lv->w, (float)lv->h, R);
        StrokeRoundRect(g, g_theme.panelBorder, SF(1), SF(0.5f), SF(0.5f), lv->w - SF(1), lv->h - SF(1), R - SF(0.5f));
        g.SetClip(G::RectF(0, P(), (float)lv->w, lv->h - P() * 2));
        for (size_t i = 0; i < lv->rows.size(); ++i) {
            float y = P() + lv->tops[i] - lv->scroll;
            float rh = RowH(lv->rows[i]);
            if (y + rh < 0 || y > lv->h) continue;
            DrawRow(g, lv, (int)i, y);
        }
        g.ResetClip();
        if (lv->contentH > lv->h - P() * 2) { // indicador de rolagem
            float vis = lv->h - P() * 2, frac = vis / lv->contentH;
            float bh = std::max(SF(20), vis * frac), by = P() + (vis - bh) * (lv->scroll / (lv->contentH - vis));
            FillRoundRect(g, WithAlpha(g_theme.text, 60), lv->w - SF(5), by, SF(3), bh, SF(1.5f));
        }
    }
    delete bmp;
    lv->surf.Present(lv->hwnd, lv->x, lv->y, lv->w, lv->h);
}

void CreateLevelWindow(Level* lv) {
    lv->hwnd = CreatePopup(L"MacBarMenu", LevelProc, WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, nullptr, nullptr);
}

void CloseFrom(size_t idx) {
    while (s_lv.size() > idx) {
        Level* lv = s_lv.back(); s_lv.pop_back();
        if (lv->hwnd) DestroyWindow(lv->hwnd);
        lv->surf.Free();
        delete lv;
        if (!s_lv.empty() && s_lv.size() == idx && s_lv.back()->hover >= 0) {}
    }
    if (s_dragL >= (int)s_lv.size()) s_dragL = -1;
}

void OpenSub(size_t li, int r) {
    CloseFrom(li + 1);
    Level* p = s_lv[li];
    Row& row = p->rows[r];
    if (row.children.empty() || !row.enabled) return;
    Level* lv = new Level();
    lv->rows = row.children;
    lv->parentRow = r;
    Measure(lv);
    lv->x = p->x + p->w - S(5);
    if (lv->x + lv->w > s_monRc.right - 4) lv->x = p->x - lv->w + S(5);
    lv->y = (int)(p->y + p->tops[r] - p->scroll);
    ClampToMonitor(lv);
    CreateLevelWindow(lv);
    s_lv.push_back(lv);
    Render(lv);
    lv->surf.PresentAlpha(lv->hwnd, lv->x, lv->y, lv->w, lv->h, 0);
    ShowWindow(lv->hwnd, SW_SHOWNA);
    FadeWindow(lv->surf, lv->hwnd, lv->x, lv->y, lv->w, lv->h, true, 70, 0);
}

// O ponto está sobre uma das NOSSAS janelas de menu (e não sobre algo de outro app que esteja por cima)?
bool OverOurLevel(POINT pt) {
    HWND w = WindowFromPoint(pt);
    if (!w) return false;
    w = GetAncestor(w, GA_ROOT);
    for (auto lv : s_lv) if (lv->hwnd == w) return true;
    return false;
}

int LevelAt(POINT pt) {
    for (int i = (int)s_lv.size() - 1; i >= 0; --i) {
        Level* lv = s_lv[i];
        if (pt.x >= lv->x && pt.x < lv->x + lv->w && pt.y >= lv->y && pt.y < lv->y + lv->h) return i;
    }
    return -1;
}

int RowAt(Level* lv, POINT pt) {
    float ly = pt.y - lv->y - P() + lv->scroll;
    if (pt.y < lv->y + P() || pt.y >= lv->y + lv->h - P()) return -1;
    for (size_t i = 0; i < lv->rows.size(); ++i)
        if (ly >= lv->tops[i] && ly < lv->tops[i] + RowH(lv->rows[i])) return (int)i;
    return -1;
}

void EnsureVisible(Level* lv, int i) {
    if (i < 0) return;
    float vis = lv->h - P() * 2;
    float top = lv->tops[i], bot = top + RowH(lv->rows[i]);
    if (top < lv->scroll) lv->scroll = top;
    else if (bot > lv->scroll + vis) lv->scroll = bot - vis;
}

void SliderAt(int li, int ri, int px) {
    Level* lv = s_lv[li];
    Row& r = lv->rows[ri];
    float tx = lv->x + SF(14), tw = lv->w - SF(28), th = SF(20);
    float v = std::clamp((px - tx - th / 2) / (tw - th), 0.0f, 1.0f);
    r.value = v;
    Render(lv);
    if (r.act) { auto act = r.act; Row c = r; act(c); }
}

void CalendarClick(Level* lv, int ri, POINT pt) {
    Row& r = lv->rows[ri];
    float lx = (float)(pt.x - lv->x), ly = pt.y - lv->y - P() + lv->scroll - lv->tops[ri];
    if (ly > SF(34)) return;
    float w = (float)lv->w;
    int dir = 0;
    if (std::fabs(lx - (w - SF(52))) < SF(12)) dir = -1;
    else if (std::fabs(lx - (w - SF(24))) < SF(12)) dir = 1;
    if (!dir || !r.act) return;
    auto act = r.act; Row c = r; c.value = (float)dir; act(c);
    Rebuild();
}

void Activate(size_t li, int ri) {
    Level* lv = s_lv[li];
    Row& row = lv->rows[ri];
    if (!row.enabled) return;
    if (row.type == Row::Item) {
        if (!row.children.empty()) {
            if (li + 1 >= s_lv.size() || s_lv[li + 1]->parentRow != ri) OpenSub(li, ri);
            return;
        }
        if (row.passive) {
            // a ação abre algo de outro app (ex.: opções de um ícone da bandeja): o menu continua na tela
            if (row.act) { auto act = row.act; Row c = row; s_passive = true; act(c); }
            return;
        }
        if (row.keepOpen) {
            if (row.act) { auto act = row.act; Row c = row; act(c); }
            Rebuild();
            return;
        }
        s_result = row.id ? row.id : 1;
        s_resultAct = row.act;
        s_resultRow = row;
        Close();
        return;
    }
    if (row.type == Row::Toggle) {
        row.on = !row.on;
        if (row.act) { auto act = row.act; Row c = row; act(c); }
        Rebuild();
    }
}

void MoveHover(Level* lv, int dir) {
    int n = (int)lv->rows.size();
    if (!n) return;
    int i = lv->hover;
    for (int k = 0; k < n; ++k) {
        i = (i < 0) ? (dir > 0 ? 0 : n - 1) : (i + dir + n) % n;
        if (Hoverable(lv->rows[i])) { lv->hover = i; EnsureVisible(lv, i); Render(lv); return; }
    }
}

void OnMove(POINT pt) {
    if (!s_open || s_lv.empty()) return;
    if (s_dragL >= 0) { SliderAt(s_dragL, s_dragR, pt.x); return; }
    int li = LevelAt(pt);
    if (li < 0) {
        if ((s_flags & BAR) && BarHit && !s_passive) {
            int hb = BarHit(pt);
            if (hb >= 0 && hb != BarCurrent) { s_switch = hb; Close(); return; }
        }
        Level* d = s_lv.back();
        if (d->hover >= 0 && s_lv.size() == 1) { d->hover = -1; Render(d); }
        return;
    }
    Level* lv = s_lv[li];
    int r = RowAt(lv, pt);
    if (r >= 0) s_armed = true;
    int nh = (r >= 0 && Hoverable(lv->rows[r])) ? r : -1;
    if ((size_t)li + 1 < s_lv.size() && s_lv[li + 1]->parentRow != nh) CloseFrom(li + 1);
    if (nh != lv->hover) { lv->hover = nh; Render(lv); }
    if (nh >= 0 && !lv->rows[nh].children.empty() && (size_t)li + 1 >= s_lv.size()) OpenSub(li, nh);
}

void OnDown(POINT pt) {
    if (s_passive && !OverOurLevel(pt)) { Close(); return; } // clicou fora: fecha (o clique segue para o destino)
    int li = LevelAt(pt);
    if (li < 0) {
        if ((s_flags & BAR) && BarHit) {
            int hb = BarHit(pt);
            if (hb >= 0) { s_switch = (hb == BarCurrent) ? -1 : hb; Close(); return; }
        }
        Close();
        return;
    }
    s_armed = true;
    Level* lv = s_lv[li];
    int r = RowAt(lv, pt);
    if (r < 0) return;
    Row& row = lv->rows[r];
    if (row.type == Row::Slider && row.enabled) { s_dragL = li; s_dragR = r; SliderAt(li, r, pt.x); }
    else if (row.type == Row::Calendar) CalendarClick(lv, r, pt);
}

void OnUp(POINT pt, UINT btn) {
    if (s_dragL >= 0) { s_dragL = -1; return; }
    if (!s_armed) return;
    if (s_passive && !OverOurLevel(pt)) return;
    int li = LevelAt(pt);
    if (li < 0) return;
    int r = RowAt(s_lv[li], pt);
    if (r < 0) return;
    Row& row = s_lv[li]->rows[r];
    if (btn == WM_RBUTTONUP && row.actRight && row.enabled) { // botão direito com ação própria
        if (row.passive) { auto act = row.actRight; Row c = row; s_passive = true; act(c); return; }
        s_result = row.id ? row.id : 1;
        s_resultAct = row.actRight;
        s_resultRow = row;
        Close();
        return;
    }
    Activate(li, r);
}

void OnWheel(POINT pt, int delta) {
    int li = LevelAt(pt);
    if (li < 0) return;
    Level* lv = s_lv[li];
    int r = RowAt(lv, pt);
    if (r >= 0 && lv->rows[r].type == Row::Slider) {
        Row& row = lv->rows[r];
        row.value = std::clamp(row.value + delta / 120.0f * 0.04f, 0.0f, 1.0f);
        Render(lv);
        if (row.act) { auto act = row.act; Row c = row; act(c); }
        return;
    }
    float vis = lv->h - P() * 2;
    if (lv->contentH > vis) {
        lv->scroll = std::clamp(lv->scroll - delta / 120.0f * SF(48), 0.0f, lv->contentH - vis);
        Render(lv);
    }
}

void OnKey(UINT vk) {
    if (s_lv.empty()) return;
    size_t li = s_lv.size() - 1;
    Level* d = s_lv.back();
    switch (vk) {
    case VK_DOWN: MoveHover(d, 1); break;
    case VK_UP: MoveHover(d, -1); break;
    case VK_RIGHT:
        if (d->hover >= 0 && !d->rows[d->hover].children.empty()) {
            OpenSub(li, d->hover);
            if (s_lv.size() > li + 1) MoveHover(s_lv.back(), 1);
        } else if (s_flags & BAR) { s_switch = SWITCH_NEXT; Close(); }
        break;
    case VK_LEFT:
        if (s_lv.size() > 1) CloseFrom(li);
        else if (s_flags & BAR) { s_switch = SWITCH_PREV; Close(); }
        break;
    case VK_RETURN: case VK_SPACE:
        if (d->hover >= 0) Activate(li, d->hover);
        break;
    case VK_ESCAPE:
        if (s_lv.size() > 1) CloseFrom(li); else { ClosedByEsc = true; Close(); }
        break;
    default:
        if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) { // busca por letra
            int n = (int)d->rows.size();
            for (int k = 1; k <= n; ++k) {
                int i = (std::max(d->hover, -1) + k) % n;
                auto& row = d->rows[i];
                if (Hoverable(row) && !row.text.empty() && towupper(row.text[0]) == (wchar_t)vk) {
                    d->hover = i; EnsureVisible(d, i); Render(d); break;
                }
            }
        }
    }
}

// O clique deve seguir para o destino em vez de ser engolido pelo menu?
//  - modo passivo: clique fora de nós (menu de outro app aberto por cima, janela do app...) é do destino;
//  - clique num item da barra que não é menu (ícone da bandeja, busca, Central de Controle): o menu fecha e o clique vale.
bool PassClick(POINT p) {
    if (s_passive) return !OverOurLevel(p);
    if (BarPass && !OverOurLevel(p)) return BarPass(p);
    return false;
}

LRESULT CALLBACK MouseLL(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION && s_open) {
        auto m = (MSLLHOOKSTRUCT*)lp;
        LPARAM pt = MAKELPARAM((short)m->pt.x, (short)m->pt.y);
        switch (wp) {
        case WM_MOUSEMOVE:
            s_movePt = m->pt;
            if (!s_movePending) { s_movePending = 1; PostMessageW(s_sink, WM_MENU_MOVE, 0, 0); }
            break;
        case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: case WM_MBUTTONDOWN: case WM_XBUTTONDOWN:
            PostMessageW(s_sink, WM_MENU_DOWN, wp, pt);
            if (PassClick(m->pt)) break;
            return 1;
        case WM_LBUTTONUP: case WM_RBUTTONUP: case WM_MBUTTONUP: case WM_XBUTTONUP:
            PostMessageW(s_sink, WM_MENU_UP, wp, pt);
            if (PassClick(m->pt)) break;
            return 1;
        case WM_MOUSEWHEEL:
            PostMessageW(s_sink, WM_MENU_WHEEL, (WPARAM)(LONG_PTR)(short)HIWORD(m->mouseData), pt); return 1;
        }
    }
    return CallNextHookEx(s_mh, code, wp, lp);
}

LRESULT CALLBACK KeyLL(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION && s_open) {
        auto k = (KBDLLHOOKSTRUCT*)lp;
        DWORD vk = k->vkCode;
        bool down = wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN;
        if (s_passive) { // o teclado é do menu/janela do outro app
            if (down && vk == VK_ESCAPE) PostMessageW(s_sink, WM_MENU_CLOSE, 0, 0);
            return CallNextHookEx(s_kh, code, wp, lp);
        }
        switch (vk) {
        case VK_LWIN: case VK_RWIN: case VK_MENU: case VK_LMENU: case VK_RMENU:
            if (down) PostMessageW(s_sink, WM_MENU_CLOSE, 0, 0);
            return CallNextHookEx(s_kh, code, wp, lp);
        case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT: case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL:
        case VK_CAPITAL: case VK_NUMLOCK: case VK_VOLUME_MUTE: case VK_VOLUME_UP: case VK_VOLUME_DOWN:
        case VK_MEDIA_PLAY_PAUSE: case VK_MEDIA_NEXT_TRACK: case VK_MEDIA_PREV_TRACK: case VK_MEDIA_STOP: case VK_SNAPSHOT:
            return CallNextHookEx(s_kh, code, wp, lp);
        }
        if (down) PostMessageW(s_sink, WM_MENU_KEY, vk, 0);
        return 1;
    }
    return CallNextHookEx(s_kh, code, wp, lp);
}

LRESULT CALLBACK SinkProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    POINT pt{ (short)LOWORD(lp), (short)HIWORD(lp) };
    ScaleScope ss(s_scale);
    switch (m) {
    case WM_MENU_MOVE: s_movePending = 0; OnMove(s_movePt); return 0;
    case WM_MENU_DOWN: if (s_open) OnDown(pt); return 0;
    case WM_MENU_UP: if (s_open) OnUp(pt, (UINT)wp); return 0;
    case WM_MENU_WHEEL: if (s_open) OnWheel(pt, (int)(LONG_PTR)wp); return 0;
    case WM_MENU_KEY: if (s_open) OnKey((UINT)wp); return 0;
    case WM_MENU_CLOSE: Close(); return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}
} // namespace

bool IsOpen() { return s_open; }

void Close() {
    if (!s_open) return;
    s_open = false;
    if (s_sink) PostMessageW(s_sink, WM_NULL, 0, 0);
}

void Rebuild() {
    if (!s_open || s_lv.empty() || s_dragL >= 0) return;
    ScaleScope ss(s_scale);
    Level* root = s_lv[0];
    int hv = root->hover;
    int oldH = root->h;
    root->rows = s_builder();
    CloseFrom(1);
    Measure(root);
    if (s_flags & UP) root->y += oldH - root->h; // mantém a base no lugar
    ClampToMonitor(root);
    root->hover = (hv >= 0 && hv < (int)root->rows.size() && Hoverable(root->rows[hv])) ? hv : -1;
    Render(root);
}

int Track(Builder b, RECT anchor, int flags, float minW, int* switchTo) {
    if (switchTo) *switchTo = -1;
    if (s_open) return 0;
    if (!s_sink) {
        WNDCLASSEXW wc{ sizeof(wc) };
        wc.lpfnWndProc = SinkProc; wc.hInstance = g_hInst; wc.lpszClassName = L"MacBarMenuSink";
        RegisterClassExW(&wc);
        s_sink = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, g_hInst, nullptr);
    }
    s_builder = std::move(b);
    {   // abre no monitor do item que pediu o menu, com a escala daquele monitor
        MonInfo mi = MonitorAt(POINT{ (anchor.left + anchor.right) / 2, (anchor.top + anchor.bottom) / 2 });
        s_monRc = mi.rc; s_scale = mi.scale;
    }
    ScaleScope ss(s_scale);
    s_anchor = anchor; s_flags = flags; s_minW = minW > 0 ? SF(minW) : 0;
    ClosedByEsc = false; s_passive = false; s_open = true; s_result = 0; s_resultAct = nullptr; s_switch = -1; s_armed = false; s_dragL = -1; s_movePending = 0;

    Level* root = new Level();
    root->rows = s_builder();
    Measure(root);
    PositionRoot(root);
    CreateLevelWindow(root);
    s_lv.push_back(root);
    Render(root);
    root->surf.PresentAlpha(root->hwnd, root->x, root->y, root->w, root->h, 0);
    ShowWindow(root->hwnd, SW_SHOWNA);
    FadeWindow(root->surf, root->hwnd, root->x, root->y, root->w, root->h, true, 110, (s_flags & UP) ? (int)SF(4) : -(int)SF(4));

    s_mh = SetWindowsHookExW(WH_MOUSE_LL, MouseLL, g_hInst, 0);
    s_kh = SetWindowsHookExW(WH_KEYBOARD_LL, KeyLL, g_hInst, 0);

    MSG msg; bool quit = false; WPARAM qcode = 0;
    while (s_open) {
        BOOL r = GetMessageW(&msg, nullptr, 0, 0);
        if (r <= 0) { quit = true; qcode = msg.wParam; break; }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    s_open = false;
    if (s_mh) { UnhookWindowsHookEx(s_mh); s_mh = nullptr; }
    if (s_kh) { UnhookWindowsHookEx(s_kh); s_kh = nullptr; }
    if (!quit) // some suavemente, como no macOS
        for (auto lv : s_lv) if (lv && lv->hwnd) FadeWindow(lv->surf, lv->hwnd, lv->x, lv->y, lv->w, lv->h, false, 90, 0);
    CloseFrom(0);
    s_builder = nullptr;
    BarPass = nullptr;
    if (quit) { PostQuitMessage((int)qcode); return 0; }
    if (switchTo) *switchTo = s_switch;
    int res = s_result;
    if (s_resultAct) {
        auto act = std::move(s_resultAct); s_resultAct = nullptr;
        Row r = s_resultRow;
        act(r);
    }
    return res;
}
} // namespace Menu
