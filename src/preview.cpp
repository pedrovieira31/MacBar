// Pré-visualização das janelas de um app do Dock.
// As miniaturas são "ao vivo" e desenhadas pelo próprio DWM (DwmRegisterThumbnail): custo de CPU zero para o MacBar.
#include "app.h"
#include <dwmapi.h>

namespace {
struct Card {
    HWND hwnd = nullptr;
    HTHUMBNAIL thumb = nullptr;
    RECT card{}, thumbRc{}, closeRc{};
    std::wstring title;
    bool minimized = false;
};

HWND s_wnd = nullptr;
std::vector<Card> s_cards;
std::function<std::vector<HWND>()> s_source;
G::Bitmap* s_icon = nullptr;    // cópia (o Dock pode descartar o original)
std::wstring s_app;
int s_item = -1;
int s_hover = -1;
bool s_hoverClose = false;
bool s_tracking = false;
RECT s_anchor{};
int s_w = 0, s_h = 0;
MonInfo s_mon;            // monitor do Dock que abriu a pré-visualização
Dock* s_dock = nullptr;

enum : UINT_PTR { T_HIDE = 1, T_REFRESH = 2 };

G::Color Bg() { return g_theme.dark ? G::Color(255, 40, 40, 43) : G::Color(255, 246, 246, 248); }
G::Color Ink() { return g_theme.dark ? G::Color(255, 240, 240, 240) : G::Color(255, 25, 25, 25); }

void ClearThumbs() {
    for (auto& c : s_cards) if (c.thumb) DwmUnregisterThumbnail(c.thumb);
    s_cards.clear();
}

void UpdateThumbProps() {
    for (auto& c : s_cards) {
        if (!c.thumb) continue;
        DWM_THUMBNAIL_PROPERTIES p{};
        p.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_SOURCECLIENTAREAONLY | DWM_TNP_OPACITY;
        p.rcDestination = c.thumbRc;
        p.fVisible = TRUE;
        p.fSourceClientAreaOnly = FALSE;
        p.opacity = 255;
        DwmUpdateThumbnailProperties(c.thumb, &p);
    }
}

void Layout(bool keepUnderCursor = false) {
    ScaleScope ss(s_mon.scale);
    const RECT& g_mon = s_mon.rc;
    std::vector<HWND> wins;
    if (s_source) for (HWND w : s_source()) if (IsWindow(w) && IsWindowVisible(w)) wins.push_back(w); // ignora janelas que acabaram de fechar
    if (wins.empty()) { Preview_Hide(); return; }
    ClearThumbs();
    const int pad = S(8), gap = S(6), titleH = S(26), maxW = S(220), maxH = S(138), minCardW = S(150);
    for (HWND w : wins) {
        Card c; c.hwnd = w; c.title = WindowTitle(w); c.minimized = IsIconic(w) != FALSE;
        int tw = S(170), th = S(104);
        if (!c.minimized && SUCCEEDED(DwmRegisterThumbnail(s_wnd, w, &c.thumb))) {
            SIZE src{};
            if (SUCCEEDED(DwmQueryThumbnailSourceSize(c.thumb, &src)) && src.cx > 0 && src.cy > 0) {
                double k = std::min((double)maxW / src.cx, (double)maxH / src.cy);
                tw = std::max(S(60), (int)(src.cx * k)); th = std::max(S(40), (int)(src.cy * k));
            }
        }
        int cw = std::max(tw, minCardW) + S(12);
        c.card = RECT{ 0, 0, cw, titleH + th + S(10) };
        c.thumbRc = RECT{ (cw - tw) / 2, titleH, (cw - tw) / 2 + tw, titleH + th };
        s_cards.push_back(c);
    }
    // distribui em linhas sem passar de ~90% da largura do monitor
    int maxRow = (int)((g_mon.right - g_mon.left) * 0.9);
    int x = pad, y = pad, rowH = 0, totalW = 0;
    for (auto& c : s_cards) {
        int cw = c.card.right, ch = c.card.bottom;
        if (x > pad && x + cw + pad > maxRow) { x = pad; y += rowH + gap; rowH = 0; }
        OffsetRect(&c.card, x, y);
        OffsetRect(&c.thumbRc, x, y);
        c.closeRc = RECT{ c.card.right - S(26), c.card.top + S(4), c.card.right - S(6), c.card.top + S(22) };
        x += cw + gap;
        rowH = std::max(rowH, ch);
        totalW = std::max(totalW, x - gap + pad);
    }
    s_w = totalW; s_h = y + rowH + pad;
    int cx = (s_anchor.left + s_anchor.right) / 2;
    int px = std::clamp(cx - s_w / 2, (int)g_mon.left + 6, (int)g_mon.right - 6 - s_w);
    int py = std::max((int)g_mon.top + S((float)g_cfg.barHeight) + 6, (int)s_anchor.top - s_h - S(12));
    if (keepUnderCursor) { // depois de fechar uma janela, o pop-up encolhe: mantém-no sob o ponteiro
        POINT pt; GetCursorPos(&pt);
        if (pt.x < px + S(10) || pt.x > px + s_w - S(10))
            px = std::clamp((int)pt.x - s_w / 2, (int)g_mon.left + 6, (int)g_mon.right - 6 - s_w);
    }
    SetWindowPos(s_wnd, HWND_TOPMOST, px, py, s_w, s_h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    if (g_build < 22000) { // Windows 10: arredonda via região (o 11 arredonda pelo DWM)
        int r = S(12) * 2;
        SetWindowRgn(s_wnd, CreateRoundRectRgn(0, 0, s_w + 1, s_h + 1, r, r), TRUE);
    }
    UpdateThumbProps();
    if (s_hover >= (int)s_cards.size()) s_hover = -1;
    InvalidateRect(s_wnd, nullptr, FALSE);
}

void DrawClose(G::Graphics& g, const RECT& r, bool hot) {
    float cx = (r.left + r.right) / 2.0f, cy = (r.top + r.bottom) / 2.0f, d = (float)(r.right - r.left);
    if (hot) { G::SolidBrush b(G::Color(255, 232, 72, 64)); g.FillEllipse(&b, cx - d / 2, cy - d / 2, d, d); }
    G::Pen p(hot ? G::Color(255, 255, 255, 255) : Ink(), SF(1.5f)); p.SetStartCap(G::LineCapRound); p.SetEndCap(G::LineCapRound);
    float k = SF(3.6f);
    g.DrawLine(&p, cx - k, cy - k, cx + k, cy + k);
    g.DrawLine(&p, cx + k, cy - k, cx - k, cy + k);
}

void Paint(HWND h) {
    ScaleScope ss(s_mon.scale);
    PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
    RECT rc; GetClientRect(h, &rc);
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
    HGDIOBJ old = SelectObject(mem, bmp);
    {
        G::Graphics g(mem);
        SetupGraphics(g);
        g.SetTextRenderingHint(G::TextRenderingHintClearTypeGridFit);
        g.Clear(Bg());
        if (g_build < 22000) StrokeRoundRect(g, g_theme.panelBorder, SF(1), SF(0.5f), SF(0.5f), rc.right - SF(1), rc.bottom - SF(1), SF(12));
        for (int i = 0; i < (int)s_cards.size(); ++i) {
            const Card& c = s_cards[i];
            bool hot = i == s_hover;
            float x = (float)c.card.left, y = (float)c.card.top, w = (float)(c.card.right - c.card.left), hh = (float)(c.card.bottom - c.card.top);
            if (hot) FillRoundRect(g, g_theme.dark ? G::Color(255, 64, 64, 70) : G::Color(255, 226, 228, 234), x, y, w, hh, SF(9));
            float ty = y + SF(13);
            float tx = x + SF(8);
            if (s_icon) { float s = SF(16); g.DrawImage(s_icon, G::RectF(tx, ty - s / 2, s, s)); tx += SF(22); }
            float maxT = (float)c.card.right - tx - (hot ? SF(30) : SF(8));
            DrawTextAt(g, Ellipsize(c.title.empty() ? s_app : c.title, g_fonts.small, maxT), g_fonts.small, Ink(), tx, ty);
            if (hot) DrawClose(g, c.closeRc, s_hoverClose);
            const RECT& t = c.thumbRc;
            G::Color ph = g_theme.dark ? G::Color(255, 28, 28, 30) : G::Color(255, 218, 218, 222);
            FillRoundRect(g, ph, (float)t.left, (float)t.top, (float)(t.right - t.left), (float)(t.bottom - t.top), SF(4));
            if (c.minimized) { // janela minimizada não tem imagem ao vivo
                float s = SF(40), cx = (t.left + t.right) / 2.0f, cy = (t.top + t.bottom) / 2.0f - SF(8);
                if (s_icon) g.DrawImage(s_icon, G::RectF(cx - s / 2, cy - s / 2, s, s));
                DrawTextCentered(g, L"Minimizada", g_fonts.small, g_theme.textDim, (float)t.left, cy + s / 2, (float)(t.right - t.left), SF(20));
            }
        }
    }
    BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old); DeleteObject(bmp); DeleteDC(mem);
    EndPaint(h, &ps);
}

int CardAt(int x, int y, bool& onClose) {
    onClose = false;
    for (int i = 0; i < (int)s_cards.size(); ++i) {
        const RECT& r = s_cards[i].card;
        if (x >= r.left && x < r.right && y >= r.top && y < r.bottom) {
            const RECT& c = s_cards[i].closeRc;
            onClose = x >= c.left && x < c.right && y >= c.top && y < c.bottom;
            return i;
        }
    }
    return -1;
}

LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_PAINT: Paint(h); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_MOUSEMOVE: {
        ScaleScope ss(s_mon.scale);
        KillTimer(h, T_HIDE);
        if (!s_tracking) { TRACKMOUSEEVENT t{ sizeof(t), TME_LEAVE, h, 0 }; TrackMouseEvent(&t); s_tracking = true; }
        bool oc; int i = CardAt((short)LOWORD(lp), (short)HIWORD(lp), oc);
        if (i != s_hover || oc != s_hoverClose) { s_hover = i; s_hoverClose = oc; InvalidateRect(h, nullptr, FALSE); }
        return 0;
    }
    case WM_MOUSELEAVE:
        s_tracking = false;
        if (s_hover != -1) { s_hover = -1; InvalidateRect(h, nullptr, FALSE); }
        Preview_ScheduleHide(300);
        return 0;
    case WM_LBUTTONUP:
    case WM_MBUTTONUP: {
        bool oc; int i = CardAt((short)LOWORD(lp), (short)HIWORD(lp), oc);
        if (i < 0) return 0;
        HWND w = s_cards[i].hwnd;
        if (oc || m == WM_MBUTTONUP) { // fechar a janela
            PostMessageW(w, WM_SYSCOMMAND, SC_CLOSE, 0);
            SetTimer(h, T_REFRESH, 450, nullptr);
        } else {
            Preview_Hide();
            ActivateWindow(w);
        }
        return 0;
    }
    case WM_TIMER:
        KillTimer(h, wp);
        if (wp == T_HIDE) {
            // só esconde se o ponteiro realmente não estiver sobre o pop-up nem sobre o ícone do app
            POINT pt; GetCursorPos(&pt);
            RECT wr; GetWindowRect(h, &wr);
            bool overPopup = PtInRect(&wr, pt) != FALSE;
            bool overIcon = s_dock && s_dock->hover && s_dock->hoverItem == s_item;
            if (overPopup) {
                if (!s_tracking) { TRACKMOUSEEVENT t{ sizeof(t), TME_LEAVE, h, 0 }; TrackMouseEvent(&t); s_tracking = true; }
            } else if (!overIcon) Preview_Hide();
        }
        else if (wp == T_REFRESH && s_item >= 0) {
            POINT pt; GetCursorPos(&pt); RECT wr; GetWindowRect(h, &wr);
            Layout(PtInRect(&wr, pt) != FALSE);
        }
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

void Ensure() {
    if (s_wnd) return;
    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = Proc; wc.hInstance = g_hInst; wc.lpszClassName = L"MacBarPreview";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassExW(&wc);
    s_wnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, wc.lpszClassName, L"", WS_POPUP,
                            0, 0, 10, 10, nullptr, nullptr, g_hInst, nullptr);
    DWORD round = 2; // DWMWCP_ROUND: cantos arredondados com sombra suave do próprio Windows 11
    DwmSetWindowAttribute(s_wnd, 33, &round, sizeof(round));
}
} // namespace

void Preview_Show(Dock* dock, int item, std::function<std::vector<HWND>()> source, RECT anchor, G::Bitmap* icon, const std::wstring& app) {
    Ensure();
    KillTimer(s_wnd, T_HIDE);
    if (s_item == item && s_dock == dock && IsWindowVisible(s_wnd)) return;
    s_dock = dock;
    s_mon = MonitorAt(POINT{ (anchor.left + anchor.right) / 2, (anchor.top + anchor.bottom) / 2 });
    BOOL dark = g_theme.dark; DwmSetWindowAttribute(s_wnd, 20, &dark, sizeof(dark));
    s_item = item; s_source = std::move(source); s_anchor = anchor; s_app = app; s_hover = -1;
    delete s_icon; s_icon = nullptr;
    if (icon) s_icon = icon->Clone(0, 0, (INT)icon->GetWidth(), (INT)icon->GetHeight(), PixelFormat32bppPARGB);
    Layout();
}

void Preview_Hide() {
    if (!s_wnd) return;
    KillTimer(s_wnd, T_HIDE);
    bool was = s_item >= 0;
    ClearThumbs();
    ShowWindow(s_wnd, SW_HIDE);
    s_item = -1; s_source = nullptr; s_hover = -1; s_tracking = false;
    delete s_icon; s_icon = nullptr;
    Dock* d = s_dock; s_dock = nullptr;
    if (was && d) d->OnPreviewHidden();
}

bool Preview_Visible() { return s_wnd && s_item >= 0 && IsWindowVisible(s_wnd); }
int  Preview_Item() { return Preview_Visible() ? s_item : -1; }
Dock* Preview_Dock() { return Preview_Visible() ? s_dock : nullptr; }
void Preview_KeepAlive() { if (s_wnd) KillTimer(s_wnd, T_HIDE); }
void Preview_ScheduleHide(UINT ms) { if (Preview_Visible()) SetTimer(s_wnd, T_HIDE, ms, nullptr); }
void Preview_Refresh() { if (Preview_Visible()) SetTimer(s_wnd, T_REFRESH, 200, nullptr); }
