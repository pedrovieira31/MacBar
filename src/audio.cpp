// Áudio: volume/mudo do dispositivo padrão, notificações de mudança (sem polling), troca de saída.
#include "app.h"
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <propsys.h>
#include <functiondiscoverykeys_devpkey.h>

static const GUID kCLSID_MMDeviceEnumerator = { 0xBCDE0395, 0xE52F, 0x467C, { 0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E } };
static const GUID kIID_IMMDeviceEnumerator  = { 0xA95664D2, 0x9614, 0x4F35, { 0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6 } };
static const GUID kIID_IAudioEndpointVolume = { 0x5CDF2C82, 0x841E, 0x4546, { 0x97, 0x22, 0x0C, 0xF7, 0x40, 0x78, 0x22, 0x9A } };
static const GUID kIID_IAudioEndpointVolumeCallback = { 0x657804FA, 0xD6AD, 0x4496, { 0x8A, 0x60, 0x35, 0x27, 0x52, 0xAF, 0x4F, 0x89 } };
static const GUID kIID_IMMNotificationClient = { 0x7991EEC9, 0x7E89, 0x4D85, { 0x83, 0x90, 0x6C, 0x70, 0x3C, 0xEC, 0x60, 0xC0 } };
static const PROPERTYKEY kPKEY_FriendlyName = { { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 14 };

// IPolicyConfig (não documentada, estável desde o Windows 7) — usada pelo próprio painel de som para trocar a saída padrão
static const GUID kCLSID_PolicyConfig = { 0x870af99c, 0x171d, 0x4f9e, { 0xaf, 0x0d, 0xe6, 0x3d, 0xf4, 0x0c, 0x2b, 0xc9 } };
static const GUID kIID_IPolicyConfig  = { 0xf8679f50, 0x850a, 0x41cf, { 0x9c, 0x72, 0x43, 0x0f, 0x29, 0x02, 0x90, 0xc8 } };
struct IPolicyConfig : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetMixFormat(PCWSTR, void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat(PCWSTR, INT, void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat(PCWSTR) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat(PCWSTR, void*, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod(PCWSTR, INT, PINT64, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod(PCWSTR, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetShareMode(PCWSTR, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetShareMode(PCWSTR, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR, ERole) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility(PCWSTR, INT) = 0;
};

static HWND s_notify = nullptr;
static IMMDeviceEnumerator* s_en = nullptr;
static IAudioEndpointVolume* s_ep = nullptr;

class VolCallback : public IAudioEndpointVolumeCallback {
    LONG ref = 1;
public:
    virtual ~VolCallback() {}
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&ref); }
    ULONG STDMETHODCALLTYPE Release() override { LONG r = InterlockedDecrement(&ref); if (!r) delete this; return r; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** p) override {
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, kIID_IAudioEndpointVolumeCallback)) { *p = this; AddRef(); return S_OK; }
        *p = nullptr; return E_NOINTERFACE;
    }
    HRESULT STDMETHODCALLTYPE OnNotify(PAUDIO_VOLUME_NOTIFICATION_DATA) override {
        PostMessageW(s_notify, WM_APP_AUDIO, 0, 0);
        return S_OK;
    }
};

class DevCallback : public IMMNotificationClient {
    LONG ref = 1;
public:
    virtual ~DevCallback() {}
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&ref); }
    ULONG STDMETHODCALLTYPE Release() override { LONG r = InterlockedDecrement(&ref); if (!r) delete this; return r; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** p) override {
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, kIID_IMMNotificationClient)) { *p = this; AddRef(); return S_OK; }
        *p = nullptr; return E_NOINTERFACE;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override {
        if (flow == eRender && role == eConsole) PostMessageW(s_notify, WM_APP_AUDIO, 1, 0);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }
};

static VolCallback* s_volCb = nullptr;
static DevCallback* s_devCb = nullptr;

static void ReleaseEndpoint() {
    if (s_ep) {
        if (s_volCb) s_ep->UnregisterControlChangeNotify(s_volCb);
        s_ep->Release(); s_ep = nullptr;
    }
}

void Audio_Reacquire() {
    ReleaseEndpoint();
    if (!s_en) return;
    IMMDevice* dev = nullptr;
    if (SUCCEEDED(s_en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) && dev) {
        dev->Activate(kIID_IAudioEndpointVolume, CLSCTX_ALL, nullptr, (void**)&s_ep);
        dev->Release();
    }
    if (s_ep) {
        if (!s_volCb) s_volCb = new VolCallback();
        s_ep->RegisterControlChangeNotify(s_volCb);
    }
}

void Audio_Init(HWND notify) {
    s_notify = notify;
    if (FAILED(CoCreateInstance(kCLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL, kIID_IMMDeviceEnumerator, (void**)&s_en))) { s_en = nullptr; return; }
    s_devCb = new DevCallback();
    s_en->RegisterEndpointNotificationCallback(s_devCb);
    Audio_Reacquire();
}

void Audio_Shutdown() {
    ReleaseEndpoint();
    if (s_en) {
        if (s_devCb) s_en->UnregisterEndpointNotificationCallback(s_devCb);
        s_en->Release(); s_en = nullptr;
    }
    if (s_devCb) { s_devCb->Release(); s_devCb = nullptr; }
    if (s_volCb) { s_volCb->Release(); s_volCb = nullptr; }
}

float Volume_Get(bool* muted) {
    float v = 0; BOOL m = FALSE;
    if (s_ep) { s_ep->GetMasterVolumeLevelScalar(&v); s_ep->GetMute(&m); }
    if (muted) *muted = m != FALSE;
    return v;
}
void Volume_Set(float v) {
    if (!s_ep) return;
    s_ep->SetMasterVolumeLevelScalar(std::clamp(v, 0.0f, 1.0f), nullptr);
    if (v > 0.001f) s_ep->SetMute(FALSE, nullptr);
}
void Volume_ToggleMute() {
    if (!s_ep) return;
    BOOL m = FALSE; s_ep->GetMute(&m); s_ep->SetMute(!m, nullptr);
}

std::vector<AudioDev> Audio_Devices() {
    std::vector<AudioDev> out;
    if (!s_en) return out;
    std::wstring defId;
    IMMDevice* def = nullptr;
    if (SUCCEEDED(s_en->GetDefaultAudioEndpoint(eRender, eConsole, &def)) && def) {
        LPWSTR id = nullptr; if (SUCCEEDED(def->GetId(&id)) && id) { defId = id; CoTaskMemFree(id); }
        def->Release();
    }
    IMMDeviceCollection* col = nullptr;
    if (FAILED(s_en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col)) || !col) return out;
    UINT n = 0; col->GetCount(&n);
    for (UINT i = 0; i < n; ++i) {
        IMMDevice* d = nullptr;
        if (FAILED(col->Item(i, &d)) || !d) continue;
        AudioDev ad;
        LPWSTR id = nullptr; if (SUCCEEDED(d->GetId(&id)) && id) { ad.id = id; CoTaskMemFree(id); }
        IPropertyStore* ps = nullptr;
        if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, &ps)) && ps) {
            PROPVARIANT v; PropVariantInit(&v);
            if (SUCCEEDED(ps->GetValue(kPKEY_FriendlyName, &v)) && v.vt == VT_LPWSTR && v.pwszVal) ad.name = v.pwszVal;
            PropVariantClear(&v);
            ps->Release();
        }
        ad.isDefault = ad.id == defId;
        if (ad.name.empty()) ad.name = L"Dispositivo de áudio";
        out.push_back(ad);
        d->Release();
    }
    col->Release();
    return out;
}

void Audio_SetDefault(const std::wstring& id) {
    IPolicyConfig* pc = nullptr;
    if (FAILED(CoCreateInstance(kCLSID_PolicyConfig, nullptr, CLSCTX_ALL, kIID_IPolicyConfig, (void**)&pc)) || !pc) return;
    pc->SetDefaultEndpoint(id.c_str(), eConsole);
    pc->SetDefaultEndpoint(id.c_str(), eMultimedia);
    pc->SetDefaultEndpoint(id.c_str(), eCommunications);
    pc->Release();
}

// ================================================================== Bluetooth: conectar/desconectar fones e caixas de som
// Mesmo mecanismo do botão "Conectar" do painel de Som: propriedade KS "one-shot reconnect" do driver de áudio Bluetooth.
#include <devicetopology.h>

namespace {
const GUID kIID_IDeviceTopology = { 0x2A07407E, 0x6497, 0x4A18, { 0x97, 0x87, 0x32, 0xF7, 0x9B, 0xD0, 0xD9, 0x8F } };
const GUID kIID_IKsControl      = { 0x28F54685, 0x06FD, 0x11D2, { 0xB2, 0x7A, 0x00, 0xA0, 0xC9, 0x22, 0x31, 0x96 } };
const GUID kKSPROPSETID_BtAudio = { 0x7FA06C40, 0xB8F6, 0x4C7E, { 0x85, 0x56, 0xE8, 0xC3, 0x3A, 0x12, 0xE5, 0x4D } };
const PROPERTYKEY kPKEY_DevIfaceFriendlyName = { { 0x026e516e, 0xb814, 0x414b, { 0x83, 0xcd, 0x85, 0x6d, 0x6f, 0xef, 0x48, 0x22 } }, 2 };

struct KsProp { GUID Set; ULONG Id; ULONG Flags; };

std::wstring PropStr(IPropertyStore* ps, const PROPERTYKEY& k) {
    std::wstring r;
    PROPVARIANT v; PropVariantInit(&v);
    if (SUCCEEDED(ps->GetValue(k, &v)) && v.vt == VT_LPWSTR && v.pwszVal) r = v.pwszVal;
    PropVariantClear(&v);
    return r;
}

bool BtAudioCommand(const std::wstring& name, bool connect) {
    IMMDeviceEnumerator* en = nullptr;
    if (FAILED(CoCreateInstance(kCLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL, kIID_IMMDeviceEnumerator, (void**)&en)) || !en) return false;
    std::wstring want = ToLower(name);
    bool sent = false;
    IMMDeviceCollection* col = nullptr;
    if (SUCCEEDED(en->EnumAudioEndpoints(eAll, DEVICE_STATE_ACTIVE | DEVICE_STATE_UNPLUGGED | DEVICE_STATE_NOTPRESENT, &col)) && col) {
        UINT n = 0; col->GetCount(&n);
        for (UINT i = 0; i < n; ++i) {
            IMMDevice* ep = nullptr;
            if (FAILED(col->Item(i, &ep)) || !ep) continue;
            bool match = false;
            IPropertyStore* ps = nullptr;
            if (SUCCEEDED(ep->OpenPropertyStore(STGM_READ, &ps)) && ps) {
                std::wstring a = ToLower(PropStr(ps, kPKEY_DevIfaceFriendlyName));
                std::wstring b = ToLower(PropStr(ps, kPKEY_FriendlyName));
                match = (!a.empty() && (a == want || a.find(want) != std::wstring::npos)) ||
                        (!b.empty() && b.find(L"(" + want + L")") != std::wstring::npos);
                ps->Release();
            }
            if (match) {
                IDeviceTopology* topo = nullptr;
                if (SUCCEEDED(ep->Activate(kIID_IDeviceTopology, CLSCTX_ALL, nullptr, (void**)&topo)) && topo) {
                    IConnector* conn = nullptr;
                    if (SUCCEEDED(topo->GetConnector(0, &conn)) && conn) {
                        LPWSTR devId = nullptr;
                        if (SUCCEEDED(conn->GetDeviceIdConnectedTo(&devId)) && devId) {
                            IMMDevice* dev = nullptr;
                            if (SUCCEEDED(en->GetDevice(devId, &dev)) && dev) {
                                IKsControl* ks = nullptr;
                                if (SUCCEEDED(dev->Activate(kIID_IKsControl, CLSCTX_ALL, nullptr, (void**)&ks)) && ks) {
                                    KsProp p{ kKSPROPSETID_BtAudio, connect ? 0u : 1u, 1u /*KSPROPERTY_TYPE_GET*/ };
                                    ULONG ret = 0;
                                    if (SUCCEEDED(ks->KsProperty((PKSPROPERTY)&p, sizeof(p), nullptr, 0, &ret))) sent = true;
                                    ks->Release();
                                }
                                dev->Release();
                            }
                            CoTaskMemFree(devId);
                        }
                        conn->Release();
                    }
                    topo->Release();
                }
            }
            ep->Release();
        }
        col->Release();
    }
    en->Release();
    return sent;
}
} // namespace

void Bt_AudioConnect(const std::wstring& name, bool connect, std::function<void(bool)> done) {
    RunAsync([name, connect, done]() {
        bool ok = BtAudioCommand(name, connect);
        PostUi([ok, done]() { if (done) done(ok); });
    });
}
