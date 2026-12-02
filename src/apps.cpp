// Enumeração de janelas, identificação de apps, ícones.
#include "app.h"
#include <dwmapi.h>
#include <propsys.h>
#include <propvarutil.h>
#include <shobjidl.h>
#include <set>
#include <commctrl.h>

static const PROPERTYKEY PK_AUMID = { { 0x9F4C2855, 0x9F79, 0x4B39, { 0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3 } }, 5 };

std::wstring ToLower(std::wstring s) {
    if (!s.empty()) CharLowerBuffW(&s[0], (DWORD)s.size());
    return s;
}

std::wstring FileNameLower(const std::wstring& path) {
    size_t p = path.find_last_of(L"\\/");
    return ToLower(p == std::wstring::npos ? path : path.substr(p + 1));
}

std::wstring WindowTitle(HWND h) {
    wchar_t buf[512]; int n = GetWindowTextW(h, buf, 512);
    return std::wstring(buf, n > 0 ? n : 0);
}

std::wstring WindowClass(HWND h) {
    wchar_t buf[256]; int n = GetClassNameW(h, buf, 256);
    return std::wstring(buf, n > 0 ? n : 0);
}

bool IsOwnWindow(HWND h) {
    DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
    return pid == GetCurrentProcessId();
}

bool IsDesktopOrShell(HWND h) {
    std::wstring c = WindowClass(h);
    return c == L"Progman" || c == L"WorkerW" || c == L"Shell_TrayWnd" || c == L"Shell_SecondaryTrayWnd";
}

// ---------------------------------------------------------------- process info cache
struct ProcInfo { std::wstring path, name, aumid; };
static std::map<DWORD, ProcInfo> s_proc;

typedef LONG(WINAPI* GetAumidFn)(HANDLE, UINT32*, PWSTR);
static GetAumidFn pGetAumid = (GetAumidFn)(void*)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetApplicationUserModelId");

static const ProcInfo& Proc(DWORD pid) {
    auto it = s_proc.find(pid);
    if (it != s_proc.end()) return it->second;
    ProcInfo pi;
    if (HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        wchar_t buf[1024]; DWORD n = 1024;
        if (QueryFullProcessImageNameW(hp, 0, buf, &n)) pi.path.assign(buf, n);
        if (pGetAumid) {
            wchar_t a[512]; UINT32 len = 512;
            if (pGetAumid(hp, &len, a) == ERROR_SUCCESS) pi.aumid = a;
        }
        CloseHandle(hp);
    }
    pi.name = FileNameLower(pi.path);
    return s_proc[pid] = pi;
}

static std::wstring WindowAumid(HWND h) {
    std::wstring r;
    IPropertyStore* ps = nullptr;
    if (SUCCEEDED(SHGetPropertyStoreForWindow(h, IID_IPropertyStore, (void**)&ps)) && ps) {
        PROPVARIANT v; PropVariantInit(&v);
        if (SUCCEEDED(ps->GetValue(PK_AUMID, &v)) && v.vt == VT_LPWSTR && v.pwszVal) r = v.pwszVal;
        PropVariantClear(&v);
        ps->Release();
    }
    return r;
}

std::wstring WindowAppId(HWND h) { return WindowAumid(h); }

struct FrameChildCtx { DWORD hostPid; DWORD found; };
static BOOL CALLBACK FrameChild(HWND c, LPARAM lp) {
    auto ctx = (FrameChildCtx*)lp;
    DWORD pid = 0; GetWindowThreadProcessId(c, &pid);
    if (pid && pid != ctx->hostPid) { ctx->found = pid; return FALSE; }
    return TRUE;
}

bool GetWindowInfoEx(HWND h, WinInfo& out) {
    out = WinInfo{}; out.hwnd = h;
    GetWindowThreadProcessId(h, &out.pid);
    const ProcInfo& p = Proc(out.pid);
    out.exePath = p.path; out.exeName = p.name; out.aumid = p.aumid;
    if (p.name == L"applicationframehost.exe") { // apps UWP: o processo real fica numa janela filha
        FrameChildCtx ctx{ out.pid, 0 };
        EnumChildWindows(h, FrameChild, (LPARAM)&ctx);
        if (ctx.found) {
            const ProcInfo& c = Proc(ctx.found);
            out.pid = ctx.found; out.exePath = c.path; out.exeName = c.name; out.aumid = c.aumid;
        } else { out.exePath.clear(); out.exeName.clear(); }
    }
    std::wstring wa = WindowAumid(h);
    if (!wa.empty() && (out.aumid.empty() || p.name == L"applicationframehost.exe")) {
        // só usamos o AUMID da janela para apps empacotados/UWP (evita separar perfis do Chrome)
        if (!p.aumid.empty() || p.name == L"applicationframehost.exe") out.aumid = wa;
    }
    return true;
}

static bool IsAppWindow(HWND h) {
    if (!IsWindowVisible(h)) return false;
    LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    bool appw = (ex & WS_EX_APPWINDOW) != 0;
    if ((ex & WS_EX_TOOLWINDOW) && !appw) return false;
    if ((ex & WS_EX_NOACTIVATE) && !appw) return false;
    if (GetWindow(h, GW_OWNER) && !appw) return false;
    int cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(h, 14 /*DWMWA_CLOAKED*/, &cloaked, sizeof(cloaked))) && cloaked) return false;
    if (GetWindowTextLengthW(h) == 0) return false;
    if (IsOwnWindow(h) || IsDesktopOrShell(h)) return false;
    if (!IsIconic(h)) {
        RECT r; GetWindowRect(h, &r);
        if (r.right - r.left <= 1 || r.bottom - r.top <= 1) return false;
    }
    return true;
}

static BOOL CALLBACK EnumTop(HWND h, LPARAM lp) {
    if (IsAppWindow(h)) ((std::vector<HWND>*)lp)->push_back(h);
    return TRUE;
}

std::vector<WinInfo> EnumAppWindows() {
    std::vector<HWND> hw;
    EnumWindows(EnumTop, (LPARAM)&hw);
    std::vector<WinInfo> out;
    std::set<DWORD> seen;
    for (HWND h : hw) {
        WinInfo wi; GetWindowInfoEx(h, wi);
        seen.insert(wi.pid);
        DWORD host = 0; GetWindowThreadProcessId(h, &host); seen.insert(host);
        out.push_back(std::move(wi));
    }
    for (auto it = s_proc.begin(); it != s_proc.end();) { // descarta PIDs que não existem mais
        if (!seen.count(it->first)) it = s_proc.erase(it); else ++it;
    }
    return out;
}

// ---------------------------------------------------------------- display names
static std::map<std::wstring, std::wstring> s_names;

static std::wstring FileDescription(const std::wstring& exe) {
    DWORD dummy = 0, sz = GetFileVersionInfoSizeW(exe.c_str(), &dummy);
    if (!sz) return L"";
    std::vector<BYTE> buf(sz);
    if (!GetFileVersionInfoW(exe.c_str(), 0, sz, buf.data())) return L"";
    struct LANGCP { WORD lang, cp; }* tr = nullptr; UINT len = 0;
    if (!VerQueryValueW(buf.data(), L"\\VarFileInfo\\Translation", (void**)&tr, &len) || len < sizeof(LANGCP)) return L"";
    wchar_t q[128];
    swprintf(q, 128, L"\\StringFileInfo\\%04x%04x\\FileDescription", tr[0].lang, tr[0].cp);
    wchar_t* val = nullptr;
    if (VerQueryValueW(buf.data(), q, (void**)&val, &len) && val && len > 1) return val;
    return L"";
}

static std::wstring ShellDisplayName(const std::wstring& parsing) {
    std::wstring r;
    IShellItem* it = nullptr;
    if (SUCCEEDED(SHCreateItemFromParsingName(parsing.c_str(), nullptr, IID_IShellItem, (void**)&it)) && it) {
        wchar_t* n = nullptr;
        if (SUCCEEDED(it->GetDisplayName(SIGDN_NORMALDISPLAY, &n)) && n) { r = n; CoTaskMemFree(n); }
        it->Release();
    }
    return r;
}

std::wstring GetAppDisplayName(const std::wstring& exePath, const std::wstring& aumid) {
    std::wstring key = !aumid.empty() ? L"a:" + ToLower(aumid) : L"e:" + ToLower(exePath);
    auto it = s_names.find(key);
    if (it != s_names.end()) return it->second;
    std::wstring n;
    if (!aumid.empty()) n = ShellDisplayName(L"shell:AppsFolder\\" + aumid);
    if (n.empty() && !exePath.empty()) {
        std::wstring lower = ToLower(exePath);
        if (lower.size() > 4 && lower.compare(lower.size() - 4, 4, L".exe") == 0) n = FileDescription(exePath);
        if (n.empty()) n = ShellDisplayName(exePath);
        if (n.empty()) {
            size_t p = exePath.find_last_of(L"\\/");
            n = p == std::wstring::npos ? exePath : exePath.substr(p + 1);
            size_t d = n.rfind(L'.'); if (d != std::wstring::npos && d > 0) n = n.substr(0, d);
        }
    }
    if (n.empty()) n = L"App";
    // Algumas descrições são longas ("Microsoft Edge WebView2..."): mantém curto
    if (n.size() > 40) n = n.substr(0, 40);
    return s_names[key] = n;
}

std::wstring ResolveLnk(const std::wstring& lnk) {
    std::wstring r;
    IShellLinkW* sl = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&sl))) {
        IPersistFile* pf = nullptr;
        if (SUCCEEDED(sl->QueryInterface(IID_IPersistFile, (void**)&pf))) {
            if (SUCCEEDED(pf->Load(lnk.c_str(), STGM_READ))) {
                wchar_t path[MAX_PATH] = {};
                if (SUCCEEDED(sl->GetPath(path, MAX_PATH, nullptr, SLGP_RAWPATH))) {
                    wchar_t exp[MAX_PATH]; ExpandEnvironmentStringsW(path, exp, MAX_PATH); r = exp;
                }
            }
            pf->Release();
        }
        sl->Release();
    }
    return r;
}

// ---------------------------------------------------------------- icons
// Converte o HBITMAP do shell em bitmap PARGB quadrado de `size`, aparando margens transparentes exageradas.
static G::Bitmap* FromHBitmap(HBITMAP hb, int size) {
    BITMAP bm{}; GetObject(hb, sizeof(bm), &bm);
    int w = bm.bmWidth, h = std::abs(bm.bmHeight);
    if (w <= 0 || h <= 0) return nullptr;
    std::vector<DWORD> px((size_t)w * h);
    BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h; bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    HDC dc = GetDC(nullptr);
    int ok = GetDIBits(dc, hb, 0, h, px.data(), &bi, DIB_RGB_COLORS);
    ReleaseDC(nullptr, dc);
    if (!ok) return nullptr;
    if (w <= 2 || h <= 2) return nullptr;
    bool anyAlpha = false, needPremul = false, anyColor = false;
    for (DWORD p : px) {
        if (p & 0xFFFFFF) anyColor = true;
        BYTE a = p >> 24;
        if (a) anyAlpha = true;
        if (((p >> 16) & 255) > a || ((p >> 8) & 255) > a || (p & 255) > a) needPremul = true;
    }
    if (!anyAlpha && !anyColor) return nullptr; // bitmap vazio: usa o caminho alternativo
    if (!anyAlpha) { for (DWORD& p : px) p |= 0xFF000000; }
    else if (needPremul) {
        for (DWORD& p : px) {
            DWORD a = p >> 24;
            DWORD r = ((p >> 16) & 255) * a / 255, g = ((p >> 8) & 255) * a / 255, b = (p & 255) * a / 255;
            p = (a << 24) | (r << 16) | (g << 8) | b;
        }
    }
    // caixa delimitadora do conteúdo
    int minx = w, miny = h, maxx = -1, maxy = -1;
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x)
        if ((px[(size_t)y * w + x] >> 24) > 12) { minx = std::min(minx, x); maxx = std::max(maxx, x); miny = std::min(miny, y); maxy = std::max(maxy, y); }
    G::RectF srcR(0, 0, (float)w, (float)h);
    float fill = 1.0f;
    if (maxx >= 0) {
        int bw = maxx - minx + 1, bh = maxy - miny + 1;
        int side = std::max(bw, bh);
        if (side < w * 0.78f) { // ícone pequeno dentro de um quadro grande (comum em apps UWP)
            float cx = (minx + maxx + 1) / 2.0f, cy = (miny + maxy + 1) / 2.0f;
            srcR = G::RectF(cx - side / 2.0f, cy - side / 2.0f, (float)side, (float)side);
            fill = 0.86f;
        }
    }
    G::Bitmap src(w, h, w * 4, PixelFormat32bppPARGB, (BYTE*)px.data());
    G::Bitmap* out = new G::Bitmap(size, size, PixelFormat32bppPARGB);
    G::Graphics g(out);
    g.SetInterpolationMode(G::InterpolationModeHighQualityBicubic);
    g.SetPixelOffsetMode(G::PixelOffsetModeHalf);
    g.SetCompositingMode(G::CompositingModeSourceCopy);
    float d = size * fill, o = (size - d) / 2;
    G::ImageAttributes ia; ia.SetWrapMode(G::WrapModeTileFlipXY);
    g.DrawImage(&src, G::RectF(o, o, d, d), srcR.X, srcR.Y, srcR.Width, srcR.Height, G::UnitPixel, &ia);
    return out;
}

static G::Bitmap* FromShellItem(IShellItem* item, int size) {
    G::Bitmap* r = nullptr;
    IShellItemImageFactory* f = nullptr;
    if (SUCCEEDED(item->QueryInterface(IID_IShellItemImageFactory, (void**)&f)) && f) {
        HBITMAP hb = nullptr;
        int req = size <= 32 ? 32 : size <= 48 ? 48 : size <= 64 ? 64 : size <= 96 ? 96 : size <= 128 ? 128 : 256;
        if (SUCCEEDED(f->GetImage(SIZE{ req, req }, SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK, &hb)) && hb) {
            r = FromHBitmap(hb, size);
            DeleteObject(hb);
        }
        f->Release();
    }
    return r;
}

// HICON -> bitmap PARGB (usa o alpha do ícone; ícones antigos usam a máscara)
G::Bitmap* IconToBitmap(HICON hi, int size) {
    if (!hi) return nullptr;
    ICONINFO ii{}; GetIconInfo(hi, &ii);
    BITMAP bm{}; if (ii.hbmColor) GetObject(ii.hbmColor, sizeof(bm), &bm);
    if (ii.hbmColor) DeleteObject(ii.hbmColor);
    if (ii.hbmMask) DeleteObject(ii.hbmMask);
    int n = bm.bmWidth > 0 ? bm.bmWidth : 48;
    BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = n; bi.bmiHeader.biHeight = -n; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    HDC dc = CreateCompatibleDC(nullptr);
    void* cb = nullptr; void* mb = nullptr;
    HBITMAP col = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &cb, nullptr, 0);
    HBITMAP msk = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &mb, nullptr, 0);
    G::Bitmap* out = nullptr;
    if (col && msk) {
        HGDIOBJ o = SelectObject(dc, col);
        DrawIconEx(dc, 0, 0, hi, n, n, 0, nullptr, DI_NORMAL);
        SelectObject(dc, msk);
        DrawIconEx(dc, 0, 0, hi, n, n, 0, nullptr, DI_MASK);
        SelectObject(dc, o);
        GdiFlush();
        DWORD* c = (DWORD*)cb; DWORD* m = (DWORD*)mb;
        bool anyAlpha = false;
        for (int i = 0; i < n * n; ++i) if (c[i] >> 24) { anyAlpha = true; break; }
        if (!anyAlpha) for (int i = 0; i < n * n; ++i) c[i] = (m[i] & 0xFFFFFF) ? 0 : (c[i] | 0xFF000000);
        out = FromHBitmap(col, size);
    }
    if (col) DeleteObject(col);
    if (msk) DeleteObject(msk);
    DeleteDC(dc);
    return out;
}

bool IsCloaked(HWND h) {
    int cloaked = 0;
    return SUCCEEDED(DwmGetWindowAttribute(h, 14 /*DWMWA_CLOAKED*/, &cloaked, sizeof(cloaked))) && cloaked;
}

// Caminho alternativo: ícone do sistema (lista de imagens "jumbo") desenhado com DrawIconEx, alpha da máscara.
static G::Bitmap* FromSystemImageList(const std::wstring& parsing, int size) {
    PIDLIST_ABSOLUTE pidl = nullptr;
    if (FAILED(SHParseDisplayName(parsing.c_str(), nullptr, &pidl, 0, nullptr)) || !pidl) return nullptr;
    SHFILEINFOW sfi{};
    DWORD_PTR ok = SHGetFileInfoW((LPCWSTR)pidl, 0, &sfi, sizeof(sfi), SHGFI_PIDL | SHGFI_SYSICONINDEX);
    CoTaskMemFree(pidl);
    if (!ok) return nullptr;
    static const GUID IID_IImageList_ = { 0x46EB5926, 0x582E, 0x4017, { 0x9F, 0xDF, 0xE8, 0x99, 0x8D, 0xAA, 0x09, 0x50 } };
    HICON hi = nullptr;
    int lists[] = { 4 /*SHIL_JUMBO*/, 2 /*SHIL_EXTRALARGE*/, 0 /*SHIL_LARGE*/ };
    for (int l : lists) {
        IUnknown* il = nullptr;
        if (SUCCEEDED(SHGetImageList(l, IID_IImageList_, (void**)&il)) && il) {
            hi = ImageList_GetIcon((HIMAGELIST)il, sfi.iIcon, ILD_TRANSPARENT);
            il->Release();
            if (hi) break;
        }
    }
    if (!hi) return nullptr;
    G::Bitmap* out = IconToBitmap(hi, size);
    DestroyIcon(hi);
    return out;
}

G::Bitmap* LoadIconBitmap(const std::wstring& parsing, int size) {
    G::Bitmap* r = nullptr;
    IShellItem* item = nullptr;
    if (SUCCEEDED(SHCreateItemFromParsingName(parsing.c_str(), nullptr, IID_IShellItem, (void**)&item)) && item) {
        r = FromShellItem(item, size);
        item->Release();
    }
    if (!r) r = FromSystemImageList(parsing, size);
    return r;
}

G::Bitmap* LoadRecycleBinIcon(int size, bool& full) {
    SHQUERYRBINFO qi{ sizeof(qi) };
    full = SUCCEEDED(SHQueryRecycleBinW(nullptr, &qi)) && qi.i64NumItems > 0;
    IShellItem* item = nullptr;
    G::Bitmap* r = nullptr;
    if (SUCCEEDED(SHGetKnownFolderItem(FOLDERID_RecycleBinFolder, KF_FLAG_DEFAULT, nullptr, IID_IShellItem, (void**)&item)) && item) {
        r = FromShellItem(item, size);
        item->Release();
    }
    if (!r) r = FromSystemImageList(L"::{645FF040-5081-101B-9F08-00AA002F954E}", size);
    return r;
}

// ---------------------------------------------------------------- activation
void ActivateWindow(HWND h) {
    if (IsIconic(h)) ShowWindow(h, SW_RESTORE);
    if (!SetForegroundWindow(h)) {
        typedef void(WINAPI* STTW)(HWND, BOOL);
        static STTW sttw = (STTW)(void*)GetProcAddress(GetModuleHandleW(L"user32.dll"), "SwitchToThisWindow");
        if (sttw) sttw(h, TRUE);
    }
}
