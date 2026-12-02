// "Tocando agora": lê a sessão de mídia atual do Windows (Windows.Media.Control / SMTC) —
// a mesma fonte usada pelo painel de mídia do próprio Windows. Título, artista, app, estado e capa do álbum.
// Só é consultado enquanto a Central de Controle está aberta; roda na thread de trabalho.
#include "app.h"

MediaInfo g_media;

namespace {
typedef struct HSTRING__* HSTR;
typedef HRESULT(WINAPI* RoGetActivationFactoryFn)(HSTR, REFIID, void**);
typedef HRESULT(WINAPI* WindowsCreateStringFn)(PCWSTR, UINT32, HSTR*);
typedef HRESULT(WINAPI* WindowsDeleteStringFn)(HSTR);
typedef PCWSTR(WINAPI* WindowsGetStringRawBufferFn)(HSTR, UINT32*);
typedef HRESULT(WINAPI* CreateStreamOverRASFn)(IUnknown*, REFIID, void**);

const GUID IID_ManagerStatics = { 0x2050C4EE, 0x11A0, 0x57DE, { 0xAE, 0xD7, 0xC9, 0x7C, 0x70, 0x33, 0x82, 0x45 } };
const GUID IID_Session        = { 0x7148C835, 0x9B14, 0x5AE2, { 0xAB, 0x85, 0xDC, 0x9B, 0x1C, 0x14, 0xE1, 0xA8 } };
const GUID IID_MediaProps     = { 0x68856CF6, 0xADB4, 0x54B2, { 0xAC, 0x16, 0x05, 0x83, 0x79, 0x07, 0xAC, 0xB6 } };
const GUID IID_PlaybackInfo   = { 0x94B4B6CF, 0xE8BA, 0x51AD, { 0x87, 0xA7, 0xC1, 0x0A, 0xDE, 0x10, 0x61, 0x27 } };
const GUID IID_StreamRef      = { 0x33EE3134, 0x1DD6, 0x4E3A, { 0x80, 0x67, 0xD1, 0xC1, 0x62, 0xE8, 0x64, 0x2B } };
const GUID IID_AsyncInfo      = { 0x00000036, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };

template <typename... A> HRESULT VCall(void* obj, int slot, A... a) {
    typedef HRESULT(STDMETHODCALLTYPE * F)(void*, A...);
    return ((F)((*(void***)obj)[slot]))(obj, a...);
}
void Rel(void* o) { if (o) ((IUnknown*)o)->Release(); }

// Confere o tipo do objeto antes de usar a tabela de métodos (evita chamar a interface errada).
void* As(void* o, const GUID& iid) {
    if (!o) return nullptr;
    void* r = nullptr;
    if (FAILED(((IUnknown*)o)->QueryInterface(iid, &r))) r = nullptr;
    return r;
}

struct Api {
    RoGetActivationFactoryFn getAf = nullptr;
    WindowsCreateStringFn mk = nullptr;
    WindowsDeleteStringFn del = nullptr;
    WindowsGetStringRawBufferFn raw = nullptr;
    CreateStreamOverRASFn toStream = nullptr;
    bool ok = false;
    Api() {
        HMODULE cb = LoadLibraryExW(L"combase.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        HMODULE sc = LoadLibraryExW(L"shcore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (cb) {
            getAf = (RoGetActivationFactoryFn)(void*)GetProcAddress(cb, "RoGetActivationFactory");
            mk = (WindowsCreateStringFn)(void*)GetProcAddress(cb, "WindowsCreateString");
            del = (WindowsDeleteStringFn)(void*)GetProcAddress(cb, "WindowsDeleteString");
            raw = (WindowsGetStringRawBufferFn)(void*)GetProcAddress(cb, "WindowsGetStringRawBuffer");
        }
        if (sc) toStream = (CreateStreamOverRASFn)(void*)GetProcAddress(sc, "CreateStreamOverRandomAccessStream");
        ok = getAf && mk && del && raw;
    }
};
Api& A() { static Api a; return a; }

std::wstring Str(HSTR h) {
    if (!h) return L"";
    UINT32 n = 0; PCWSTR p = A().raw(h, &n);
    std::wstring s = p ? std::wstring(p, n) : L"";
    A().del(h);
    return s;
}

bool Await(void* op, int timeoutMs) {
    void* info = As(op, IID_AsyncInfo);
    if (!info) return false;
    int st = 0;
    for (int t = 0; t < timeoutMs; t += 10) { VCall(info, 7, &st); if (st != 0) break; Sleep(10); }
    Rel(info);
    return st == 1; // Completed
}

void* AwaitResult(void* op, int timeoutMs) {
    void* r = nullptr;
    if (op && Await(op, timeoutMs)) VCall(op, 8, &r); // GetResults
    Rel(op);
    return r;
}

void* s_manager = nullptr; // vive na thread de trabalho
std::wstring s_lastKey;

void* Manager() {
    if (s_manager) return s_manager;
    if (!A().ok) return nullptr;
    const wchar_t* cls = L"Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager";
    HSTR hs = nullptr;
    if (FAILED(A().mk(cls, (UINT32)wcslen(cls), &hs))) return nullptr;
    void* statics = nullptr;
    A().getAf(hs, IID_ManagerStatics, &statics);
    A().del(hs);
    if (!statics) return nullptr;
    void* op = nullptr;
    VCall(statics, 6, &op);                 // RequestAsync
    s_manager = AwaitResult(op, 3000);
    Rel(statics);
    return s_manager;
}

G::Bitmap* LoadArt(void* props) {
    if (!A().toStream) return nullptr;
    void* ref = nullptr;
    VCall(props, 15, &ref);                 // get_Thumbnail
    void* sref = As(ref, IID_StreamRef);
    Rel(ref);
    if (!sref) return nullptr;
    void* op = nullptr;
    VCall(sref, 6, &op);                    // OpenReadAsync
    Rel(sref);
    void* ras = AwaitResult(op, 3000);
    if (!ras) return nullptr;
    IStream* st = nullptr;
    A().toStream((IUnknown*)ras, IID_IStream, (void**)&st);
    Rel(ras);
    if (!st) return nullptr;
    G::Bitmap* out = nullptr;
    G::Bitmap* src = G::Bitmap::FromStream(st);
    if (src && src->GetLastStatus() == G::Ok && src->GetWidth() > 0) {
        const int N = 160;
        out = new G::Bitmap(N, N, PixelFormat32bppPARGB);
        G::Graphics g(out);
        g.SetInterpolationMode(G::InterpolationModeHighQualityBicubic);
        g.SetPixelOffsetMode(G::PixelOffsetModeHalf);
        float w = (float)src->GetWidth(), h = (float)src->GetHeight(), side = std::min(w, h);
        // recorte quadrado central (algumas capas, como as do YouTube, são 16:9)
        g.DrawImage(src, G::RectF(0, 0, (float)N, (float)N), (w - side) / 2, (h - side) / 2, side, side, G::UnitPixel);
    }
    delete src;
    st->Release();
    return out;
}

int Status(void* sess) {
    int st = 0;
    void* pi0 = nullptr;
    VCall(sess, 9, &pi0);                   // GetPlaybackInfo
    if (void* pi = As(pi0, IID_PlaybackInfo)) { VCall(pi, 7, &st); Rel(pi); } // get_PlaybackStatus
    Rel(pi0);
    return st;
}

void Query(MediaInfo& out, bool& artChanged) {
    out = MediaInfo{};
    artChanged = false;
    void* mgr = Manager();
    if (!mgr) return;
    void* sess0 = nullptr;
    VCall(mgr, 6, &sess0);                  // GetCurrentSession
    void* sess = As(sess0, IID_Session);
    Rel(sess0);
    // A sessão "atual" do Windows nem sempre é a que está tocando (ex.: Spotify pausado e um vídeo tocando
    // no navegador). Se ela não estiver tocando, usa a primeira sessão que estiver.
    if (!sess || Status(sess) != 4) {
        void* list = nullptr;
        if (SUCCEEDED(VCall(mgr, 7, &list)) && list) { // GetSessions -> IVectorView<Session>
            UINT32 n = 0; VCall(list, 7, &n);       // get_Size
            for (UINT32 i = 0; i < n && i < 32; ++i) {
                void* s0 = nullptr;
                if (FAILED(VCall(list, 6, i, &s0)) || !s0) continue; // GetAt
                void* s = As(s0, IID_Session); Rel(s0);
                if (s && Status(s) == 4) { Rel(sess); sess = s; break; }
                Rel(s);
            }
            Rel(list);
        }
    }
    if (!sess) { if (!s_lastKey.empty()) { s_lastKey.clear(); artChanged = true; } return; }
    HSTR hs = nullptr;
    VCall(sess, 6, &hs);                    // get_SourceAppUserModelId
    out.aumid = Str(hs);
    out.status = Status(sess);
    void* op = nullptr;
    VCall(sess, 7, &op);                    // TryGetMediaPropertiesAsync
    void* props0 = AwaitResult(op, 3000);
    void* props = As(props0, IID_MediaProps);
    Rel(props0);
    if (props) {
        HSTR t = nullptr, ar = nullptr, aa = nullptr;
        VCall(props, 6, &t);                // get_Title
        VCall(props, 9, &ar);               // get_Artist
        out.title = Str(t);
        out.artist = Str(ar);
        if (out.artist.empty()) { VCall(props, 8, &aa); out.artist = Str(aa); } // get_AlbumArtist
        std::wstring key = out.aumid + L"|" + out.title + L"|" + out.artist;
        if (key != s_lastKey) {
            s_lastKey = key;
            artChanged = true;
            out.art = LoadArt(props);
        }
        Rel(props);
    }
    out.has = !out.title.empty() || out.status == 4 || out.status == 5;
    Rel(sess);
}

bool s_busy = false;
} // namespace

std::wstring MediaAppName(const std::wstring& aumid) {
    if (aumid.empty()) return L"";
    if (aumid.find(L'!') != std::wstring::npos) return GetAppDisplayName(L"", aumid);
    std::wstring n = aumid;
    size_t s = n.find_last_of(L"\\/"); if (s != std::wstring::npos) n = n.substr(s + 1);
    if (n.size() > 4 && _wcsicmp(n.c_str() + n.size() - 4, L".exe") == 0) n.resize(n.size() - 4);
    std::wstring l = ToLower(n);
    if (l == L"msedge") return L"Microsoft Edge";
    if (l == L"chrome") return L"Google Chrome";
    if (l == L"firefox" || l.find(L"firefox") == 0) return L"Firefox";
    if (!n.empty()) n[0] = towupper(n[0]);
    return n;
}

void Media_Refresh(std::function<void()> done) {
    if (s_busy) return;
    s_busy = true;
    RunAsync([done]() {
        MediaInfo m; bool artChanged = false;
        Query(m, artChanged);
        PostUi([m, artChanged, done]() mutable {
            s_busy = false;
            G::Bitmap* keepArt = g_media.art;
            if (artChanged) { delete keepArt; keepArt = m.art; }
            else { delete m.art; }
            m.art = keepArt;
            m.app = MediaAppName(m.aumid);
            g_media = m;
            if (done) done();
        });
    });
}
