// Monitor de recursos: CPU (GetSystemTimes) e RAM (GlobalMemoryStatusEx) — duas chamadas baratas por amostra.
// A lista de processos (NtQuerySystemInformation) só é lida enquanto o menu de recursos está aberto.
#include "app.h"
#include <cstddef>

ResData g_res;

static ULONGLONG FT(const FILETIME& f) { return ((ULONGLONG)f.dwHighDateTime << 32) | f.dwLowDateTime; }

void Monitor_Sample() {
    static ULONGLONG pi = 0, pk = 0, pu = 0;
    static bool first = true;
    FILETIME fi, fk, fu;
    if (GetSystemTimes(&fi, &fk, &fu)) {
        ULONGLONG i = FT(fi), k = FT(fk), u = FT(fu);
        if (!first) {
            ULONGLONG di = i - pi, total = (k - pk) + (u - pu);
            g_res.cpu = total ? std::clamp((float)(total - di) / (float)total, 0.0f, 1.0f) : 0.0f;
        }
        first = false; pi = i; pk = k; pu = u;
    }
    MEMORYSTATUSEX ms{ sizeof(ms) };
    if (GlobalMemoryStatusEx(&ms)) {
        g_res.ramTotal = ms.ullTotalPhys;
        g_res.ramUsed = ms.ullTotalPhys - ms.ullAvailPhys;
        g_res.ram = ms.ullTotalPhys ? (float)g_res.ramUsed / (float)ms.ullTotalPhys : 0.0f;
    }
    auto push = [](std::vector<float>& v, float x) { v.push_back(x); if (v.size() > 60) v.erase(v.begin()); };
    push(g_res.cpuHist, g_res.cpu);
    push(g_res.ramHist, g_res.ram);
}

namespace {
struct USTR { USHORT Length, MaximumLength; PWSTR Buffer; };
struct SPI {
    ULONG NextEntryOffset;
    ULONG NumberOfThreads;
    LARGE_INTEGER WorkingSetPrivateSize;
    ULONG HardFaultCount;
    ULONG NumberOfThreadsHighWatermark;
    ULONGLONG CycleTime;
    LARGE_INTEGER CreateTime;
    LARGE_INTEGER UserTime;
    LARGE_INTEGER KernelTime;
    USTR ImageName;
    LONG BasePriority;
    HANDLE UniqueProcessId;
    HANDLE InheritedFromUniqueProcessId;
    ULONG HandleCount;
    ULONG SessionId;
    ULONG_PTR UniqueProcessKey;
    SIZE_T PeakVirtualSize;
    SIZE_T VirtualSize;
    ULONG PageFaultCount;
    SIZE_T PeakWorkingSetSize;
    SIZE_T WorkingSetSize;
};
#ifdef _WIN64
static_assert(offsetof(SPI, ImageName) == 56, "layout");
static_assert(offsetof(SPI, UniqueProcessId) == 80, "layout");
static_assert(offsetof(SPI, WorkingSetSize) == 144, "layout");
#endif
typedef LONG(NTAPI* NtQSI)(ULONG, PVOID, ULONG, PULONG);
}

void Monitor_Processes(std::vector<ProcStat>& byCpu, std::vector<ProcStat>& byMem, int& total) {
    static auto fn = (NtQSI)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation");
    static std::vector<BYTE> buf(512 * 1024);
    static std::map<ULONG_PTR, ULONGLONG> prevTime;
    static LARGE_INTEGER prevWall{};
    byCpu.clear(); byMem.clear(); total = 0;
    if (!fn) return;
    ULONG need = 0; LONG st;
    while ((st = fn(5 /*SystemProcessInformation*/, buf.data(), (ULONG)buf.size(), &need)) == (LONG)0xC0000004L)
        buf.resize(std::max<size_t>(need + 64 * 1024, buf.size() * 2));
    if (st < 0) return;
    LARGE_INTEGER now, freq; QueryPerformanceCounter(&now); QueryPerformanceFrequency(&freq);
    double wall100ns = prevWall.QuadPart ? (double)(now.QuadPart - prevWall.QuadPart) * 1e7 / freq.QuadPart : 0;
    prevWall = now;
    SYSTEM_INFO si; GetSystemInfo(&si);
    double ncpu = std::max<DWORD>(1, si.dwNumberOfProcessors);
    std::map<std::wstring, ProcStat> groups;
    std::map<ULONG_PTR, ULONGLONG> cur;
    for (BYTE* p = buf.data();;) {
        SPI* e = (SPI*)p;
        ULONG_PTR pid = (ULONG_PTR)e->UniqueProcessId;
        if (pid != 0) {
            ++total;
            ULONGLONG t = (ULONGLONG)e->UserTime.QuadPart + (ULONGLONG)e->KernelTime.QuadPart;
            ULONG_PTR key = pid ^ ((ULONG_PTR)e->CreateTime.QuadPart << 20);
            cur[key] = t;
            float cpu = 0;
            auto it = prevTime.find(key);
            if (it != prevTime.end() && wall100ns > 0) cpu = (float)((t - it->second) / (wall100ns * ncpu));
            std::wstring name = e->ImageName.Buffer ? std::wstring(e->ImageName.Buffer, e->ImageName.Length / 2) : L"Sistema";
            if (name.size() > 4 && _wcsicmp(name.c_str() + name.size() - 4, L".exe") == 0) name.resize(name.size() - 4);
            std::wstring key2 = ToLower(name);
            ProcStat& g = groups[key2];
            if (g.name.empty()) g.name = name;
            g.cpu += cpu;
            ULONGLONG priv = (ULONGLONG)e->WorkingSetPrivateSize.QuadPart;
            g.mem += priv ? priv : (ULONGLONG)e->WorkingSetSize;
            g.count++;
        }
        if (!e->NextEntryOffset) break;
        p += e->NextEntryOffset;
    }
    prevTime.swap(cur);
    for (auto& kv : groups) { byCpu.push_back(kv.second); }
    byMem = byCpu;
    std::sort(byCpu.begin(), byCpu.end(), [](const ProcStat& a, const ProcStat& b) { return a.cpu > b.cpu; });
    std::sort(byMem.begin(), byMem.end(), [](const ProcStat& a, const ProcStat& b) { return a.mem > b.mem; });
    if (byCpu.size() > 5) byCpu.resize(5);
    if (byMem.size() > 5) byMem.resize(5);
}
