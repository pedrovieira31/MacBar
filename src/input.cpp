// Janelas com campo de texto: senha de Wi-Fi e Busca (estilo Spotlight).
// Usam pintura normal (não "layered") porque o controle EDIT nativo precisa disso.
#include "app.h"
#include <commctrl.h>
#include <dwmapi.h>

namespace {
const UINT WM_INPUT_NAV = WM_APP + 300;

COLORREF Panel() { return g_theme.dark ? RGB(38, 38, 40) : RGB(246, 246, 248); }
COLORREF Field() { return g_theme.dark ? RGB(56, 56, 60) : RGB(255, 255, 255); }
COLORREF Ink() { return g_theme.dark ? RGB(240, 240, 240) : RGB(20, 20, 20); }
G::Color GC(COLORREF c, int a = 255) { return G::Color((BYTE)a, GetRValue(c), GetGValue(c), GetBValue(c)); }

void StyleWindow(HWND h) {
    DWORD pref = 2; DwmSetWindowAttribute(h, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &pref, sizeof(pref));
    BOOL dark = g_theme.dark; DwmSetWindowAttribute(h, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));
}

HFONT MakeHFont(float px, bool bold = false) {
    return CreateFontW(-S(px), 0, 0, 0, bold ? FW_SEMIBOLD : FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
}

LRESULT CALLBACK EditSub(HWND h, UINT m, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (m == WM_KEYDOWN) {
        switch (wp) {
        case VK_RETURN: PostMessageW(GetParent(h), WM_COMMAND, IDOK, 0); return 0;
        case VK_ESCAPE: PostMessageW(GetParent(h), WM_COMMAND, IDCANCEL, 0); return 0;
        case VK_UP: PostMessageW(GetParent(h), WM_INPUT_NAV, (WPARAM)-1, 0); return 0;
        case VK_DOWN: PostMessageW(GetParent(h), WM_INPUT_NAV, 1, 0); return 0;
        }
    }
    if (m == WM_CHAR && (wp == VK_RETURN || wp == VK_ESCAPE)) return 0; // sem "bip"
    if (m == WM_GETDLGCODE) return DLGC_WANTALLKEYS;
    return DefSubclassProc(h, m, wp, lp);
}

template <typename F> void DoubleBuffered(HWND h, F draw) {
    PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
    RECT rc; GetClientRect(h, &rc);
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
    HGDIOBJ old = SelectObject(mem, bmp);
    {
        G::Graphics g(mem);
        SetupGraphics(g);
        g.SetTextRenderingHint(G::TextRenderingHintClearTypeGridFit);
        g.Clear(GC(Panel()));
        draw(g, (float)rc.right, (float)rc.bottom);
    }
    BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old); DeleteObject(bmp); DeleteDC(mem);
    EndPaint(h, &ps);
}

void Button(G::Graphics& g, const RECT& r, const wchar_t* text, bool primary, bool hover) {
    G::Color bg = primary ? g_theme.accent : (g_theme.dark ? G::Color(255, 70, 70, 74) : G::Color(255, 228, 228, 232));
    if (hover) bg = primary ? G::Color(255, 40, 150, 255) : (g_theme.dark ? G::Color(255, 86, 86, 90) : G::Color(255, 215, 215, 220));
    FillRoundRect(g, bg, (float)r.left, (float)r.top, (float)(r.right - r.left), (float)(r.bottom - r.top), SF(7));
    DrawTextCentered(g, text, g_fonts.text, primary ? G::Color(255, 255, 255, 255) : GC(Ink()),
                     (float)r.left, (float)r.top, (float)(r.right - r.left), (float)(r.bottom - r.top));
}
bool In(const RECT& r, int x, int y) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; }

// ================================================================== senha do Wi-Fi
struct Prompt {
    HWND hwnd = nullptr, edit = nullptr;
    HFONT font = nullptr; HBRUSH field = nullptr;
    std::wstring ssid;
    std::function<void(const std::wstring&)> ok;
    RECT bOk{}, bCancel{}, fieldRc{};
    int hover = 0;
} s_pw;

static MonInfo s_smon;    // monitor onde a busca aparece (o do ponteiro)
static MonInfo s_pmon;    // monitor da janela de senha

void ClosePrompt() {
    if (s_pw.hwnd) DestroyWindow(s_pw.hwnd);
    s_pw.hwnd = s_pw.edit = nullptr;
    if (s_pw.font) { DeleteObject(s_pw.font); s_pw.font = nullptr; }
    if (s_pw.field) { DeleteObject(s_pw.field); s_pw.field = nullptr; }
}

LRESULT CALLBACK PromptProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    ScaleScope ss(s_pmon.scale);
    switch (m) {
    case WM_PAINT:
        DoubleBuffered(h, [](G::Graphics& g, float w, float) {
            DrawWifiIcon(g, g_theme.accent, WithAlpha(g_theme.accent, 90), SF(38), SF(40), 3, 1.3f);
            DrawTextAt(g, L"Conectar a “" + s_pw.ssid + L"”", g_fonts.bold, GC(Ink()), SF(64), SF(32));
            DrawTextAt(g, L"Digite a senha da rede Wi-Fi.", g_fonts.small, g_theme.textDim, SF(64), SF(52));
            const RECT& f = s_pw.fieldRc;
            FillRoundRect(g, GC(Field()), (float)f.left, (float)f.top, (float)(f.right - f.left), (float)(f.bottom - f.top), SF(7));
            StrokeRoundRect(g, WithAlpha(g_theme.accent, 200), SF(1.5f), (float)f.left, (float)f.top, (float)(f.right - f.left), (float)(f.bottom - f.top), SF(7));
            Button(g, s_pw.bCancel, L"Cancelar", false, s_pw.hover == 1);
            Button(g, s_pw.bOk, L"Conectar", true, s_pw.hover == 2);
            (void)w;
        });
        return 0;
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)wp, Ink()); SetBkColor((HDC)wp, Field());
        return (LRESULT)s_pw.field;
    case WM_MOUSEMOVE: {
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        int hv = In(s_pw.bCancel, x, y) ? 1 : In(s_pw.bOk, x, y) ? 2 : 0;
        if (hv != s_pw.hover) { s_pw.hover = hv; InvalidateRect(h, nullptr, FALSE); }
        TRACKMOUSEEVENT t{ sizeof(t), TME_LEAVE, h, 0 }; TrackMouseEvent(&t);
        return 0;
    }
    case WM_MOUSELEAVE: if (s_pw.hover) { s_pw.hover = 0; InvalidateRect(h, nullptr, FALSE); } return 0;
    case WM_LBUTTONUP: {
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        if (In(s_pw.bOk, x, y)) PostMessageW(h, WM_COMMAND, IDOK, 0);
        else if (In(s_pw.bCancel, x, y)) PostMessageW(h, WM_COMMAND, IDCANCEL, 0);
        return 0;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK) {
            wchar_t buf[256] = {}; GetWindowTextW(s_pw.edit, buf, 256);
            std::wstring pw = buf;
            SecureZeroMemory(buf, sizeof(buf));
            if (pw.size() < 8) { MessageBeep(MB_ICONWARNING); return 0; } // WPA exige 8+ caracteres
            auto ok = s_pw.ok;
            ClosePrompt();
            if (ok) ok(pw);
            SecureZeroMemory(&pw[0], pw.size() * sizeof(wchar_t));
        } else if (LOWORD(wp) == IDCANCEL) ClosePrompt();
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

// ================================================================== Busca
struct AppEntry { std::wstring name, lower, parsing; bool isPath = false; };
struct Result { int kind; std::wstring title, sub, parsing; double value = 0; bool isPath = false; }; // 0 app, 1 conta, 2 web

std::vector<AppEntry> s_apps;
bool s_appsLoading = false;
ULONGLONG s_appsAt = 0;
std::map<std::wstring, G::Bitmap*> s_icons;
std::vector<Result> s_res;
int s_sel = 0;
HWND s_search = nullptr, s_sedit = nullptr;
HFONT s_sfont = nullptr; HBRUSH s_sbrush = nullptr;
ULONGLONG s_hiddenAt = 0;

const GUID BHID_EnumItems_ = { 0x94F60519, 0x2850, 0x4924, { 0xAA, 0x5A, 0xD1, 0x5E, 0x84, 0x86, 0x80, 0x39 } };
const GUID IID_IEnumShellItems_ = { 0x70629033, 0xe363, 0x4a28, { 0xa5, 0x67, 0x0d, 0xb7, 0x80, 0x06, 0xe6, 0xd7 } };

void LoadApps() {
    if (s_appsLoading) return;
    s_appsLoading = true;
    RunAsync([] {
        std::vector<AppEntry> out;
        IShellItem* folder = nullptr;
        if (SUCCEEDED(SHGetKnownFolderItem(FOLDERID_AppsFolder, KF_FLAG_DEFAULT, nullptr, IID_IShellItem, (void**)&folder)) && folder) {
            IEnumShellItems* en = nullptr;
            if (SUCCEEDED(folder->BindToHandler(nullptr, BHID_EnumItems_, IID_IEnumShellItems_, (void**)&en)) && en) {
                IShellItem* it = nullptr;
                while (en->Next(1, &it, nullptr) == S_OK && it) {
                    wchar_t* n = nullptr; wchar_t* p = nullptr;
                    if (SUCCEEDED(it->GetDisplayName(SIGDN_NORMALDISPLAY, &n)) && SUCCEEDED(it->GetDisplayName((SIGDN)0x80058000 /*SIGDN_PARSINGNAME*/, &p)) && n && p)
                        out.push_back({ n, ToLower(n), p });
                    if (n) CoTaskMemFree(n);
                    if (p) CoTaskMemFree(p);
                    it->Release(); it = nullptr;
                }
                en->Release();
            }
            folder->Release();
        }
        if (out.size() < 5) { // alternativa: atalhos do menu Iniciar
            std::function<void(const std::wstring&, int)> walk = [&](const std::wstring& dir, int depth) {
                WIN32_FIND_DATAW fd; HANDLE fh = FindFirstFileW((dir + L"\\*").c_str(), &fd);
                if (fh == INVALID_HANDLE_VALUE) return;
                do {
                    std::wstring n = fd.cFileName;
                    if (n == L"." || n == L"..") continue;
                    std::wstring full = dir + L"\\" + n;
                    if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { if (depth < 4) walk(full, depth + 1); }
                    else if (n.size() > 4 && _wcsicmp(n.c_str() + n.size() - 4, L".lnk") == 0) {
                        std::wstring name = n.substr(0, n.size() - 4);
                        AppEntry e; e.name = name; e.lower = ToLower(name); e.parsing = full; e.isPath = true;
                        out.push_back(e);
                    }
                } while (FindNextFileW(fh, &fd));
                FindClose(fh);
            };
            const KNOWNFOLDERID* ids[] = { &FOLDERID_CommonPrograms, &FOLDERID_Programs };
            for (auto id : ids) { wchar_t* p = nullptr; if (SUCCEEDED(SHGetKnownFolderPath(*id, 0, nullptr, &p)) && p) { walk(p, 0); CoTaskMemFree(p); } }
        }
        PostUi([out]() { s_apps = out; s_appsLoading = false; s_appsAt = GetTickCount64(); });
    });
}

// calculadora simples: + - * / ^ % ( ), vírgula ou ponto decimal
struct Calc {
    const wchar_t* p; bool ok = true;
    void ws() { while (*p == L' ') ++p; }
    double num() {
        ws();
        if (*p == L'(') { ++p; double v = expr(); ws(); if (*p == L')') ++p; else ok = false; return v; }
        if (*p == L'-') { ++p; return -num(); }
        std::wstring s;
        while ((*p >= L'0' && *p <= L'9') || *p == L',' || *p == L'.') { s += (*p == L',') ? L'.' : *p; ++p; }
        if (s.empty()) { ok = false; return 0; }
        return _wtof(s.c_str());
    }
    double pw() { double v = num(); ws(); if (*p == L'^') { ++p; v = std::pow(v, pw()); } ws(); if (*p == L'%') { ++p; v /= 100; } return v; }
    double term() { double v = pw(); for (;;) { ws(); if (*p == L'*' || *p == L'x') { ++p; v *= pw(); } else if (*p == L'/') { ++p; double d = pw(); if (d == 0) ok = false; else v /= d; } else return v; } }
    double expr() { double v = term(); for (;;) { ws(); if (*p == L'+') { ++p; v += term(); } else if (*p == L'-') { ++p; v -= term(); } else return v; } }
};
bool Evaluate(const std::wstring& q, double& out) {
    if (q.find_first_of(L"+-*/^x%") == std::wstring::npos || q.find_first_of(L"0123456789") == std::wstring::npos) return false;
    for (wchar_t c : q) if (!wcschr(L"0123456789.,+-*/^x%() ", c)) return false;
    Calc c{ q.c_str() };
    out = c.expr(); c.ws();
    return c.ok && *c.p == 0 && std::isfinite(out);
}
std::wstring FormatNum(double v) {
    wchar_t b[64]; swprintf(b, 64, L"%.10g", v);
    std::wstring s = b; std::replace(s.begin(), s.end(), L'.', L',');
    return s;
}

int SearchW() { return S(640); }
int RowH() { return S(46); }
int HeaderH() { return S(58); }

void Resize() {
    ScaleScope ss(s_smon.scale);
    const RECT& g_mon = s_smon.rc;
    int n = (int)s_res.size();
    int h = HeaderH() + (n ? S(1) + S(8) + n * RowH() + S(8) : 0);
    int x = (g_mon.left + g_mon.right) / 2 - SearchW() / 2;
    int y = g_mon.top + (g_mon.bottom - g_mon.top) / 5;
    SetWindowPos(s_search, HWND_TOPMOST, x, y, SearchW(), h, SWP_NOACTIVATE);
    InvalidateRect(s_search, nullptr, FALSE);
}

void UpdateResults() {
    wchar_t buf[256] = {}; GetWindowTextW(s_sedit, buf, 256);
    std::wstring q = buf;
    while (!q.empty() && q.back() == L' ') q.pop_back();
    while (!q.empty() && q.front() == L' ') q.erase(q.begin());
    s_res.clear(); s_sel = 0;
    if (!q.empty()) {
        double v;
        if (Evaluate(q, v)) s_res.push_back({ 1, L"= " + FormatNum(v), L"Calculadora — Enter copia o resultado", L"", v });
        std::wstring lq = ToLower(q);
        struct Sc { int score; const AppEntry* a; };
        std::vector<Sc> sc;
        for (auto& a : s_apps) {
            int s = -1;
            if (a.lower.compare(0, lq.size(), lq) == 0) s = 0;
            else if (a.lower.find(L" " + lq) != std::wstring::npos) s = 1;
            else if (a.lower.find(lq) != std::wstring::npos) s = 2;
            else {
                std::wstring ini; bool start = true;
                for (wchar_t c : a.lower) { if (start && c != L' ') ini += c; start = c == L' '; }
                if (lq.size() >= 2 && ini.compare(0, lq.size(), lq) == 0) s = 3;
            }
            if (s >= 0) sc.push_back({ s, &a });
        }
        std::sort(sc.begin(), sc.end(), [](const Sc& x, const Sc& y) { return x.score != y.score ? x.score < y.score : x.a->name.size() < y.a->name.size(); });
        for (size_t i = 0; i < sc.size() && i < 7; ++i) {
            Result r{ 0, sc[i].a->name, L"Aplicativo", sc[i].a->parsing };
            r.isPath = sc[i].a->isPath;
            s_res.push_back(r);
        }
        if (s_apps.empty() && s_appsLoading) s_res.push_back({ 3, L"Carregando aplicativos...", L"", L"" });
        s_res.push_back({ 2, L"Pesquisar “" + q + L"” na web", L"Abre no navegador padrão", q });
    }
    // ícones dos resultados visíveis (carregados fora da thread da interface)
    for (auto& r : s_res) {
        if (r.kind != 0 || s_icons.count(r.parsing)) continue;
        s_icons[r.parsing] = nullptr;
        std::wstring p = r.parsing; int size = S(30); bool isPath = r.isPath;
        RunAsync([p, size, isPath]() {
            G::Bitmap* b = LoadIconBitmap(isPath ? p : L"shell:AppsFolder\\" + p, size);
            PostUi([p, b]() { s_icons[p] = b; if (s_search) InvalidateRect(s_search, nullptr, FALSE); });
        });
    }
    Resize();
}

void HideSearch() {
    if (!s_search || !IsWindowVisible(s_search)) return;
    ShowWindow(s_search, SW_HIDE);
    s_hiddenAt = GetTickCount64();
}

std::wstring UrlEncode(const std::wstring& s) {
    int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string u(n, '\0'); WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), &u[0], n, nullptr, nullptr);
    std::wstring r;
    for (unsigned char c : u) {
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') r += (wchar_t)c;
        else if (c == ' ') r += L'+';
        else { wchar_t b[4]; swprintf(b, 4, L"%%%02X", c); r += b; }
    }
    return r;
}

void Launch(int i) {
    if (i < 0 || i >= (int)s_res.size()) return;
    Result r = s_res[i];
    if (r.kind == 3) return;
    HideSearch();
    if (r.kind == 0) ShellExecuteW(nullptr, nullptr, (r.isPath ? r.parsing : L"shell:AppsFolder\\" + r.parsing).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    else if (r.kind == 2) OpenUri(L"https://www.google.com/search?q=" + UrlEncode(r.parsing));
    else if (r.kind == 1 && OpenClipboard(s_search)) {
        std::wstring s = FormatNum(r.value);
        EmptyClipboard();
        HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, (s.size() + 1) * 2);
        if (hg) { memcpy(GlobalLock(hg), s.c_str(), (s.size() + 1) * 2); GlobalUnlock(hg); SetClipboardData(CF_UNICODETEXT, hg); }
        CloseClipboard();
    }
}

void DrawMagnifier(G::Graphics& g, const G::Color& c, float cx, float cy, float k) {
    float r = SF(7) * k;
    G::Pen p(c, SF(2) * k); p.SetStartCap(G::LineCapRound); p.SetEndCap(G::LineCapRound);
    g.DrawEllipse(&p, cx - r - SF(1), cy - r - SF(1), r * 2, r * 2);
    g.DrawLine(&p, cx + r * 0.7f - SF(1), cy + r * 0.7f - SF(1), cx + r + SF(4), cy + r + SF(4));
}

LRESULT CALLBACK SearchProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    ScaleScope ss(s_smon.scale);
    switch (m) {
    case WM_PAINT:
        DoubleBuffered(h, [](G::Graphics& g, float w, float) {
            DrawMagnifier(g, g_theme.textDim, SF(28), HeaderH() / 2.0f, 1.0f);
            if (s_res.empty()) return;
            G::Pen sep(g_theme.menuSep, std::max(1.0f, SF(1)));
            g.DrawLine(&sep, 0.0f, (float)HeaderH(), w, (float)HeaderH());
            float y = (float)HeaderH() + SF(9);
            for (int i = 0; i < (int)s_res.size(); ++i, y += RowH()) {
                const Result& r = s_res[i];
                bool sel = i == s_sel;
                if (sel) FillRoundRect(g, g_theme.accent, SF(8), y, w - SF(16), (float)RowH(), SF(8));
                G::Color tc = sel ? G::Color(255, 255, 255, 255) : GC(Ink());
                G::Color dc = sel ? G::Color(210, 255, 255, 255) : g_theme.textDim;
                float cy = y + RowH() / 2.0f, ix = SF(36);
                if (r.kind == 0) {
                    auto it = s_icons.find(r.parsing);
                    if (it != s_icons.end() && it->second) { float s = SF(30); g.DrawImage(it->second, G::RectF(ix - s / 2, cy - s / 2, s, s)); }
                } else if (r.kind == 1) DrawTextCentered(g, L"=", g_fonts.big, tc, ix - SF(15), cy - SF(15), SF(30), SF(30));
                else if (r.kind == 2) DrawMagnifier(g, tc, ix, cy, 0.8f);
                DrawTextAt(g, Ellipsize(r.title, g_fonts.text, w - SF(80)), g_fonts.text, tc, SF(62), r.sub.empty() ? cy : cy - SF(8));
                if (!r.sub.empty()) DrawTextAt(g, r.sub, g_fonts.small, dc, SF(62), cy + SF(9));
            }
        });
        return 0;
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)wp, Ink()); SetBkColor((HDC)wp, Panel());
        return (LRESULT)s_sbrush;
    case WM_COMMAND:
        if (HIWORD(wp) == EN_CHANGE) { UpdateResults(); return 0; }
        if (LOWORD(wp) == IDOK) { Launch(s_sel); return 0; }
        if (LOWORD(wp) == IDCANCEL) { HideSearch(); if (g_bar->fg && IsWindow(g_bar->fg)) ActivateWindow(g_bar->fg); return 0; }
        return 0;
    case WM_INPUT_NAV:
        if (!s_res.empty()) { s_sel = (s_sel + (int)(INT_PTR)wp + (int)s_res.size()) % (int)s_res.size(); InvalidateRect(h, nullptr, FALSE); }
        return 0;
    case WM_MOUSEMOVE: {
        int y = (short)HIWORD(lp) - HeaderH() - S(9);
        int i = y >= 0 ? y / RowH() : -1;
        if (i >= 0 && i < (int)s_res.size() && i != s_sel) { s_sel = i; InvalidateRect(h, nullptr, FALSE); }
        return 0;
    }
    case WM_LBUTTONUP: {
        int y = (short)HIWORD(lp) - HeaderH() - S(9);
        if (y >= 0) Launch(y / RowH());
        return 0;
    }
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE) HideSearch();
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

HWND MakeWindow(const wchar_t* cls, WNDPROC proc) {
    WNDCLASSEXW wc{ sizeof(wc) };
    if (!GetClassInfoExW(g_hInst, cls, &wc)) {
        wc = WNDCLASSEXW{ sizeof(wc) };
        wc.lpfnWndProc = proc; wc.hInstance = g_hInst; wc.lpszClassName = cls;
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW); wc.style = CS_DROPSHADOW;
        RegisterClassExW(&wc);
    }
    HWND h = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, cls, APP_NAME, WS_POPUP | WS_CLIPCHILDREN, 0, 0, 10, 10, nullptr, nullptr, g_hInst, nullptr);
    StyleWindow(h);
    return h;
}
} // namespace

void PromptPassword(const std::wstring& ssid, std::function<void(const std::wstring&)> onOk) {
    ClosePrompt();
    { POINT pt; GetCursorPos(&pt); s_pmon = MonitorAt(pt); }
    ScaleScope ss(s_pmon.scale);
    const RECT& g_mon = s_pmon.rc;
    s_pw.ssid = ssid; s_pw.ok = std::move(onOk); s_pw.hover = 0;
    s_pw.hwnd = MakeWindow(L"MacBarPrompt", PromptProc);
    int w = S(390), h = S(176);
    s_pw.fieldRc = RECT{ S(24), S(76), w - S(24), S(76) + S(36) };
    s_pw.bOk = RECT{ w - S(24) - S(112), S(126), w - S(24), S(126) + S(32) };
    s_pw.bCancel = RECT{ s_pw.bOk.left - S(10) - S(104), S(126), s_pw.bOk.left - S(10), S(126) + S(32) };
    s_pw.font = MakeHFont(14.5f);
    s_pw.field = CreateSolidBrush(Field());
    int eh = S(22);
    s_pw.edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_PASSWORD | ES_AUTOHSCROLL,
                                s_pw.fieldRc.left + S(10), s_pw.fieldRc.top + (S(36) - eh) / 2, s_pw.fieldRc.right - s_pw.fieldRc.left - S(20), eh,
                                s_pw.hwnd, (HMENU)100, g_hInst, nullptr);
    SendMessageW(s_pw.edit, WM_SETFONT, (WPARAM)s_pw.font, TRUE);
    SetWindowSubclass(s_pw.edit, EditSub, 1, 0);
    int x = (g_mon.left + g_mon.right) / 2 - w / 2, y = g_mon.top + (g_mon.bottom - g_mon.top) / 4;
    SetWindowPos(s_pw.hwnd, HWND_TOPMOST, x, y, w, h, SWP_SHOWWINDOW);
    SetForegroundWindow(s_pw.hwnd);
    SetFocus(s_pw.edit);
}

void Search_Toggle() {
    if (s_search && IsWindowVisible(s_search)) { HideSearch(); return; }
    if (GetTickCount64() - s_hiddenAt < 250) return; // clique que fechou a busca
    POINT cur; GetCursorPos(&cur);
    MonInfo mon = MonitorAt(cur);                     // abre no monitor onde está o ponteiro
    if (s_search && std::fabs(mon.scale - s_smon.scale) > 0.001f) { // DPI diferente: recria com a escala certa
        DestroyWindow(s_search); s_search = s_sedit = nullptr;
        if (s_sfont) { DeleteObject(s_sfont); s_sfont = nullptr; }
    }
    s_smon = mon;
    ScaleScope ss(s_smon.scale);
    if (!s_search) {
        s_search = MakeWindow(L"MacBarSearch", SearchProc);
        s_sfont = MakeHFont(21);
        s_sbrush = CreateSolidBrush(Panel());
        int eh = S(30);
        s_sedit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                  S(52), (HeaderH() - eh) / 2, SearchW() - S(72), eh, s_search, (HMENU)100, g_hInst, nullptr);
        SendMessageW(s_sedit, WM_SETFONT, (WPARAM)s_sfont, TRUE);
        SendMessageW(s_sedit, EM_SETCUEBANNER, TRUE, (LPARAM)L"Pesquisar apps, contas ou na web");
        SetWindowSubclass(s_sedit, EditSub, 1, 0);
    } else {
        // tema pode ter mudado
        StyleWindow(s_search);
        DeleteObject(s_sbrush); s_sbrush = CreateSolidBrush(Panel());
    }
    if (s_apps.empty() || GetTickCount64() - s_appsAt > 10 * 60 * 1000) LoadApps();
    SetWindowTextW(s_sedit, L"");
    s_res.clear();
    Resize();
    ShowWindow(s_search, SW_SHOW);
    SetForegroundWindow(s_search);
    SetFocus(s_sedit);
}

void Search_Hotkey(bool on) {
    if (!g_bar || !g_bar->hwnd) return;
    UnregisterHotKey(g_bar->hwnd, 1);
    if (on) RegisterHotKey(g_bar->hwnd, 1, MOD_ALT | 0x4000 /*MOD_NOREPEAT*/, VK_SPACE);
}
