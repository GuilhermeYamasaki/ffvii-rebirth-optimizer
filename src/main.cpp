// ============================================================================
// FF7RebirthOptimizer - Native UE4.26 Engine & 8GB VRAM Optimizer (Always-On)
// Target: FINAL FANTASY VII REBIRTH (ff7rebirth_.exe - DirectX 12)
//
// Reverse-engineered architecture:
//   1. System dwmapi.dll proxy (zero game files modified).
//   2. Resolves FConsoleManager singleton via verified RVA (0x08640AF0) with
//      automatic .text RIP-relative signature scan fallback across updates.
//   3. Subclasses main UnrealWindow (GWLP_WNDPROC) so 100% of CVar reads and
//      writes execute on UE4's actual GameThread (TLS[0]+0x398 == 2).
//      This guarantees UE4's IConsoleThreadPropagation updates the RenderThread
//      shadow copy ([cvar+0x48] -> [cvar+0x4C]) for all ECVF_RenderThreadSafe CVars.
//   4. Applies CVars automatically with ECVF_SetByConsole (0x09000000), preventing
//      Square Enix's hardcoded runtime setters (ECVF_SetByCode = 0x08000000)
//      from overwriting optimized VRAM, Fog, Particles, and Meshlet settings.
//   5. Logs DXGI Local VRAM (8GB GDDR6) & Non-Local (PCIe shared RAM spillover)
//      via IDXGIAdapter3::QueryVideoMemoryInfo.
// ============================================================================

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dxgi1_4.h>
#include <cstdint>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>
#include <mutex>
#include <atomic>

// ============================================================================
// 1. System dwmapi.dll proxy forwarding table (matches dwmapi_proxy.S)
// ============================================================================
extern "C" void* g_real_dwmapi_ptrs[44];

static const char* kDwmExportNames[44] = {
    "DllCanUnloadNow",
    "DllGetClassObject",
    "DwmAttachMilContent",
    "DwmDefWindowProc",
    "DwmDetachMilContent",
    "DwmEnableBlurBehindWindow",
    "DwmEnableComposition",
    "DwmEnableMMCSS",
    "DwmExtendFrameIntoClientArea",
    "DwmFlush",
    "DwmGetColorizationColor",
    "DwmGetCompositionTimingInfo",
    "DwmGetGraphicsStreamClient",
    "DwmGetGraphicsStreamTransformHint",
    "DwmGetTransportAttributes",
    "DwmGetUnmetTabRequirements",
    "DwmGetWindowAttribute",
    "DwmInvalidateIconicBitmaps",
    "DwmIsCompositionEnabled",
    "DwmModifyPreviousDxFrameDuration",
    "DwmQueryThumbnailSourceSize",
    "DwmRegisterThumbnail",
    "DwmRenderGesture",
    "DwmSetDxFrameDuration",
    "DwmSetIconicLivePreviewBitmap",
    "DwmSetIconicThumbnail",
    "DwmSetPresentParameters",
    "DwmSetWindowAttribute",
    "DwmShowContact",
    "DwmTetherContact",
    "DwmTetherTextContact",
    "DwmTransitionOwnedWindow",
    "DwmUnregisterThumbnail",
    "DwmUpdateThumbnailProperties",
    "DwmpAllocateSecurityDescriptor",
    "DwmpDxGetWindowSharedSurface",
    "DwmpDxUpdateWindowSharedSurface",
    "DwmpDxgiIsThreadDesktopComposited",
    "DwmpEnableDDASupport",
    "DwmpFreeSecurityDescriptor",
    "DwmpGetColorizationParameters",
    "DwmpRenderFlick",
    "DwmpSetColorizationParameters",
    "DwmpUpdateProxyWindowForCapture"
};

static HMODULE g_realDwmapi   = nullptr;
static HMODULE g_selfModule   = nullptr;
static HANDLE  g_workerThread = nullptr;
static std::atomic<bool> g_running{false};

static bool InitRealDwmapi() {
    wchar_t sysDir[MAX_PATH] = {};
    if (!GetSystemDirectoryW(sysDir, MAX_PATH)) return false;
    std::wstring path = std::wstring(sysDir) + L"\\dwmapi.dll";
    g_realDwmapi = LoadLibraryW(path.c_str());
    if (!g_realDwmapi) return false;
    for (int i = 0; i < 44; ++i) {
        g_real_dwmapi_ptrs[i] = reinterpret_cast<void*>(
            GetProcAddress(g_realDwmapi, kDwmExportNames[i]));
    }
    return true;
}

// ============================================================================
// 2. Thread-safe Logger
// ============================================================================
static FILE*        g_logFile = nullptr;
static std::mutex   g_logMutex;
static std::wstring g_moduleDir;

static void LogOpen() {
    std::lock_guard<std::mutex> lock(g_logMutex);
    wchar_t modPath[MAX_PATH] = {};
    GetModuleFileNameW(g_selfModule, modPath, MAX_PATH);
    std::wstring p(modPath);
    size_t slash = p.find_last_of(L"\\/");
    g_moduleDir = (slash != std::wstring::npos) ? p.substr(0, slash + 1) : L"";
    std::wstring logPath = g_moduleDir + L"RebirthOptimizer.log";
    g_logFile = _wfopen(logPath.c_str(), L"w");
}

static void LogClose() {
    std::lock_guard<std::mutex> lock(g_logMutex);
    if (g_logFile) {
        fclose(g_logFile);
        g_logFile = nullptr;
    }
}

static void Logf(const char* fmt, ...) {
    std::lock_guard<std::mutex> lock(g_logMutex);
    if (!g_logFile) return;

    SYSTEMTIME st = {};
    GetLocalTime(&st);
    fprintf(g_logFile, "[%02u:%02u:%02u.%03u] ",
            st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);

    va_list args;
    va_start(args, fmt);
    vfprintf(g_logFile, fmt, args);
    fprintf(g_logFile, "\n");
    fflush(g_logFile);
    va_end(args);
}

static std::string NarrowUtf8(const std::wstring& ws) {
    if (ws.empty()) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), static_cast<int>(ws.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), static_cast<int>(ws.size()), &out[0], needed, nullptr, nullptr);
    return out;
}

// ============================================================================
// 3. Reverse-engineered UE4.26 IConsoleManager / IConsoleVariable ABI
// ============================================================================
static constexpr uint32_t ECVF_Cheat        = 0x00000001u;
static constexpr uint32_t ECVF_ReadOnly     = 0x00000004u;
static constexpr uint32_t ECVF_SetByMask    = 0xFF000000u;
static constexpr uint32_t ECVF_SetByConsole = 0x09000000u;

using FnFindCVar   = void*    (__fastcall*)(void* mgr, const wchar_t* name, uint8_t bTrackFrequentCalls);
using FnGetFlags   = uint32_t (__fastcall*)(void* cvar);
using FnSetFlags   = void     (__fastcall*)(void* cvar, uint32_t flags);
using FnAsVarTyped = void*    (__fastcall*)(void* cvar);
using FnSetString  = void     (__fastcall*)(void* cvar, const wchar_t* val, uint32_t setBy);
using FnGetInt     = int32_t  (__fastcall*)(void* cvar);
using FnGetFloat   = float    (__fastcall*)(void* cvar);

static void** g_pConsoleManagerSingleton = nullptr;

struct SectionRange {
    uintptr_t start = 0;
    uintptr_t end   = 0;
};

static bool IsReadablePtr(const void* ptr, size_t bytes) {
    if (!ptr) return false;
    MEMORY_BASIC_INFORMATION mbi = {};
    if (VirtualQuery(ptr, &mbi, sizeof(mbi)) == 0) return false;
    if (mbi.State != MEM_COMMIT) return false;
    constexpr DWORD kReadableMask = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
                                    PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    if ((mbi.Protect & kReadableMask) == 0 || (mbi.Protect & PAGE_GUARD) != 0) return false;
    uintptr_t regionEnd = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    uintptr_t targetEnd = reinterpret_cast<uintptr_t>(ptr) + bytes;
    return targetEnd <= regionEnd;
}

static bool GetSectionRange(HMODULE mod, const char* secName, SectionRange& out) {
    auto* base = reinterpret_cast<uint8_t*>(mod);
    auto* dos  = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;

    auto* sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        char nameBuf[9] = {};
        std::memcpy(nameBuf, sec[i].Name, 8);
        if (std::strcmp(nameBuf, secName) == 0) {
            out.start = reinterpret_cast<uintptr_t>(base) + sec[i].VirtualAddress;
            out.end   = out.start + sec[i].Misc.VirtualSize;
            return true;
        }
    }
    return false;
}

static bool ValidateConsoleManagerPtr(void** candidate, const SectionRange& rdataRange) {
    if (!IsReadablePtr(candidate, sizeof(void*))) return false;
    void* mgr = *candidate;
    if (!IsReadablePtr(mgr, sizeof(uintptr_t))) return false;
    uintptr_t vft = *reinterpret_cast<uintptr_t*>(mgr);
    return (vft >= rdataRange.start && vft < rdataRange.end);
}

static void** ResolveConsoleManagerSingleton(HMODULE exeMod) {
    auto* base = reinterpret_cast<uint8_t*>(exeMod);
    SectionRange textRange{}, rdataRange{}, dataRange{};
    if (!GetSectionRange(exeMod, ".text", textRange) ||
        !GetSectionRange(exeMod, ".rdata", rdataRange) ||
        !GetSectionRange(exeMod, ".data", dataRange)) {
        return nullptr;
    }

    // 1. Fast path: verified RVA 0x08640AF0
    auto** direct = reinterpret_cast<void**>(base + 0x08640AF0);
    if (reinterpret_cast<uintptr_t>(direct) >= dataRange.start &&
        reinterpret_cast<uintptr_t>(direct) < dataRange.end &&
        ValidateConsoleManagerPtr(direct, rdataRange)) {
        Logf("[ABI] IConsoleManager singleton verified at RVA 0x08640AF0 (ptr=%p)", *direct);
        return direct;
    }

    // 2. Automatic fallback across game updates
    const auto* p = reinterpret_cast<const uint8_t*>(textRange.start);
    const size_t len = textRange.end - textRange.start;
    for (size_t i = 0; i + 18 < len; ++i) {
        if (p[i]     == 0x48 && p[i + 1] == 0x8B && p[i + 2] == 0x0D &&
            p[i + 7] == 0x48 && p[i + 8] == 0x85 && p[i + 9] == 0xC9 &&
            p[i + 10] == 0x75 &&
            p[i + 12] == 0xB9 && p[i + 13] == 0xF8 && p[i + 14] == 0x00 &&
            p[i + 15] == 0x00 && p[i + 16] == 0x00) {
            int32_t disp = 0;
            std::memcpy(&disp, p + i + 3, sizeof(int32_t));
            uintptr_t targetAddr = reinterpret_cast<uintptr_t>(p + i + 7) + static_cast<intptr_t>(disp);
            if (targetAddr >= dataRange.start && targetAddr < dataRange.end) {
                auto** cand = reinterpret_cast<void**>(targetAddr);
                if (ValidateConsoleManagerPtr(cand, rdataRange)) {
                    Logf("[ABI] IConsoleManager singleton found via pattern scan at RVA 0x%llX (ptr=%p)",
                         static_cast<unsigned long long>(targetAddr - reinterpret_cast<uintptr_t>(base)),
                         *cand);
                    return cand;
                }
            }
        }
    }

    return nullptr;
}

template <typename Fn>
static Fn GetVFunc(void* obj, size_t byteOffset) {
    auto* vft = *reinterpret_cast<uintptr_t**>(obj);
    return reinterpret_cast<Fn>(vft[byteOffset / sizeof(uintptr_t)]);
}

static std::wstring ReadCurrentCVarValueString(void* cvar) {
    void* asInt = GetVFunc<FnAsVarTyped>(cvar, 0x58)(cvar);
    if (asInt != nullptr) {
        int32_t v = GetVFunc<FnGetInt>(cvar, 0x90)(cvar);
        wchar_t buf[32] = {};
        swprintf(buf, 32, L"%d", v);
        return buf;
    }

    float fv = GetVFunc<FnGetFloat>(cvar, 0x98)(cvar);
    wchar_t buf[48] = {};
    swprintf(buf, 48, L"%.6g", static_cast<double>(fv));
    return buf;
}

// ============================================================================
// 4. Configuration Loader
// ============================================================================
struct CVarEntry {
    std::wstring name;
    std::wstring targetValue;
    std::wstring category;
};

static uint32_t g_autoReapplySec  = 5;
static uint32_t g_logTelemetrySec = 15;
static std::vector<CVarEntry> g_entries;

static std::wstring TrimWide(const std::wstring& s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == L' ' || s[a] == L'\t' || s[a] == L'\r' || s[a] == L'\n')) ++a;
    size_t b = s.size();
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t' || s[b - 1] == L'\r' || s[b - 1] == L'\n')) --b;
    return s.substr(a, b - a);
}

static void ParseIniSectionCVars(const std::wstring& iniPath, const wchar_t* sectionName,
                                 const wchar_t* categoryLabel, std::vector<CVarEntry>& out) {
    std::vector<wchar_t> buf(32768, L'\0');
    DWORD readLen = GetPrivateProfileSectionW(sectionName, buf.data(), static_cast<DWORD>(buf.size()), iniPath.c_str());
    if (readLen == 0) return;

    const wchar_t* p = buf.data();
    while (*p != L'\0') {
        std::wstring line = TrimWide(p);
        p += std::wcslen(p) + 1;

        if (line.empty() || line[0] == L';' || line[0] == L'#') continue;

        size_t semi = line.find(L';');
        if (semi != std::wstring::npos) {
            line = TrimWide(line.substr(0, semi));
        }
        size_t eq = line.find(L'=');
        if (eq == std::wstring::npos) continue;

        std::wstring key = TrimWide(line.substr(0, eq));
        std::wstring val = TrimWide(line.substr(eq + 1));
        if (!key.empty() && !val.empty()) {
            out.push_back(CVarEntry{key, val, categoryLabel});
        }
    }
}

static void LoadOptimizerIni() {
    std::wstring iniPath = g_moduleDir + L"RebirthOptimizer.ini";

    g_autoReapplySec  = static_cast<uint32_t>(GetPrivateProfileIntW(L"General", L"AutoReapplySeconds", 5, iniPath.c_str()));
    g_logTelemetrySec = static_cast<uint32_t>(GetPrivateProfileIntW(L"General", L"LogTelemetrySeconds", 15, iniPath.c_str()));
    g_entries.clear();

    struct SectionToggle {
        const wchar_t* toggleKey;
        const wchar_t* sectionName;
        const wchar_t* label;
        int            defaultOn;
    };

    static const SectionToggle kSections[] = {
        { L"Enable_VRAM_8GB",        L"CVars.VRAM_8GB",        L"VRAM_8GB",        1 },
        { L"Enable_D3D12",           L"CVars.D3D12",           L"D3D12",           1 },
        { L"Enable_FogAndLighting",  L"CVars.FogAndLighting",  L"FogAndLighting",  1 },
        { L"Enable_WorldAndShadows", L"CVars.WorldAndShadows", L"WorldAndShadows", 1 },
        { L"Enable_PostProcess",     L"CVars.PostProcess",     L"PostProcess",     1 },
        { L"Enable_Custom",          L"CVars.Custom",          L"Custom",          1 }
    };

    for (const auto& s : kSections) {
        if (GetPrivateProfileIntW(L"Modules", s.toggleKey, s.defaultOn, iniPath.c_str()) != 0) {
            ParseIniSectionCVars(iniPath, s.sectionName, s.label, g_entries);
        }
    }

    Logf("[CFG] Loaded RebirthOptimizer.ini: %zu active CVars (AutoReapply=%us, Telemetry=%us)",
         g_entries.size(), g_autoReapplySec, g_logTelemetrySec);
}

// ============================================================================
// 5. GameThread CVar Dispatcher (executed inside UnrealWindow WndProc)
// ============================================================================
static constexpr UINT   WM_APP_OPTIMIZER_CMD = WM_APP + 0x4647;
static constexpr WPARAM CMD_APPLY_INITIAL    = 1;
static constexpr WPARAM CMD_APPLY_SILENT     = 2;

static HWND    g_gameHwnd    = nullptr;
static WNDPROC g_origWndProc = nullptr;

static bool CheckUE4GameThreadTLS() {
    auto** tlsArray = reinterpret_cast<uint8_t**>(__readgsqword(0x58));
    if (!IsReadablePtr(tlsArray, sizeof(uint8_t*))) return false;
    uint8_t* slot0 = tlsArray[0];
    if (!IsReadablePtr(slot0 + 0x398, sizeof(uint32_t))) return false;
    uint32_t tag = *reinterpret_cast<uint32_t*>(slot0 + 0x398);
    return (tag == 2u);
}

static void ApplyOptimizedCVarsOnGameThread(bool verboseLog) {
    if (!g_pConsoleManagerSingleton || !*g_pConsoleManagerSingleton) return;
    void* mgr = *g_pConsoleManagerSingleton;
    auto findCVar = GetVFunc<FnFindCVar>(mgr, 0xB0);

    size_t appliedCount = 0;
    size_t missingCount = 0;

    for (const auto& e : g_entries) {
        void* cvar = findCVar(mgr, e.name.c_str(), 0);
        if (!cvar) {
            ++missingCount;
            if (verboseLog) {
                Logf("[WARN] CVar not found in binary: %s", NarrowUtf8(e.name).c_str());
            }
            continue;
        }

        auto getFlags  = GetVFunc<FnGetFlags>(cvar, 0x18);
        auto setFlags  = GetVFunc<FnSetFlags>(cvar, 0x20);
        auto setString = GetVFunc<FnSetString>(cvar, 0x80);

        uint32_t curFlags = getFlags(cvar);
        std::wstring curVal = ReadCurrentCVarValueString(cvar);

        if (!verboseLog && curVal == e.targetValue &&
            ((curFlags & ECVF_SetByMask) >= ECVF_SetByConsole)) {
            continue;
        }

        uint32_t unlockedFlags = curFlags & ~(ECVF_Cheat | ECVF_ReadOnly | ECVF_SetByMask);
        setFlags(cvar, unlockedFlags);
        setString(cvar, e.targetValue.c_str(), ECVF_SetByConsole);

        if (verboseLog) {
            std::wstring afterVal = ReadCurrentCVarValueString(cvar);
            uint32_t afterFlags = getFlags(cvar);
            Logf("[APPLY] %-48s : %s -> %s (flags 0x%08X -> 0x%08X) [%s]",
                 NarrowUtf8(e.name).c_str(),
                 NarrowUtf8(curVal).c_str(),
                 NarrowUtf8(afterVal).c_str(),
                 curFlags, afterFlags,
                 NarrowUtf8(e.category).c_str());
        }
        ++appliedCount;
    }

    if (verboseLog) {
        Logf("[OK] GameThread (TLS_GT=%d) applied %zu CVars (%zu not found).",
             CheckUE4GameThreadTLS() ? 1 : 0, appliedCount, missingCount);
    }
}

static LRESULT CALLBACK SubclassedGameWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_APP_OPTIMIZER_CMD) {
        if (wParam == CMD_APPLY_INITIAL) {
            ApplyOptimizedCVarsOnGameThread(true);
        } else if (wParam == CMD_APPLY_SILENT) {
            ApplyOptimizedCVarsOnGameThread(false);
        }
        return 0;
    }
    return CallWindowProcW(g_origWndProc, hwnd, msg, wParam, lParam);
}

// ============================================================================
// 6. DXGI RX 7600 VRAM & PCIe Shared Memory Spillover Telemetry
// ============================================================================
static IDXGIAdapter3* g_dxgiAdapter3 = nullptr;

static void InitDxgiTelemetry() {
    IDXGIFactory4* factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory4), reinterpret_cast<void**>(&factory))) || !factory) {
        return;
    }

    IDXGIAdapter1* bestAdapter = nullptr;
    SIZE_T bestVram = 0;

    for (UINT i = 0; ; ++i) {
        IDXGIAdapter1* ad = nullptr;
        if (factory->EnumAdapters1(i, &ad) == DXGI_ERROR_NOT_FOUND) break;
        DXGI_ADAPTER_DESC1 desc = {};
        if (SUCCEEDED(ad->GetDesc1(&desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
            if (desc.DedicatedVideoMemory > bestVram) {
                if (bestAdapter) bestAdapter->Release();
                bestAdapter = ad;
                bestVram = desc.DedicatedVideoMemory;
                ad = nullptr;
            }
        }
        if (ad) ad->Release();
    }

    if (bestAdapter) {
        DXGI_ADAPTER_DESC1 desc = {};
        bestAdapter->GetDesc1(&desc);
        bestAdapter->QueryInterface(__uuidof(IDXGIAdapter3), reinterpret_cast<void**>(&g_dxgiAdapter3));
        Logf("[GPU] Adapter: %s | Dedicated VRAM: %llu MB",
             NarrowUtf8(desc.Description).c_str(),
             static_cast<unsigned long long>(desc.DedicatedVideoMemory / (1024ull * 1024ull)));
        bestAdapter->Release();
    }
    factory->Release();
}

static void LogVramTelemetry(const char* tag) {
    if (!g_dxgiAdapter3) return;
    DXGI_QUERY_VIDEO_MEMORY_INFO localInfo = {};
    DXGI_QUERY_VIDEO_MEMORY_INFO nonLocalInfo = {};
    if (SUCCEEDED(g_dxgiAdapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &localInfo)) &&
        SUCCEEDED(g_dxgiAdapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &nonLocalInfo))) {
        double usedMB   = static_cast<double>(localInfo.CurrentUsage) / (1024.0 * 1024.0);
        double budgetMB = static_cast<double>(localInfo.Budget) / (1024.0 * 1024.0);
        double sharedMB = static_cast<double>(nonLocalInfo.CurrentUsage) / (1024.0 * 1024.0);
        double pct      = (budgetMB > 0.0) ? (usedMB * 100.0 / budgetMB) : 0.0;
        Logf("[%s] VRAM Local: %.0f / %.0f MB (%.1f%%) | PCIe Shared Spill: %.0f MB",
             tag, usedMB, budgetMB, pct, sharedMB);
    }
}

// ============================================================================
// 7. Find main UnrealWindow belonging to current process
// ============================================================================
struct FindWindowCtx {
    DWORD pid  = 0;
    HWND  hwnd = nullptr;
};

static BOOL CALLBACK EnumUnrealWindowProc(HWND hwnd, LPARAM lParam) {
    auto* ctx = reinterpret_cast<FindWindowCtx*>(lParam);
    DWORD winPid = 0;
    GetWindowThreadProcessId(hwnd, &winPid);
    if (winPid != ctx->pid || !IsWindowVisible(hwnd)) return TRUE;

    wchar_t clsName[64] = {};
    if (!GetClassNameW(hwnd, clsName, 64)) return TRUE;
    if (std::wcscmp(clsName, L"UnrealWindow") != 0) return TRUE;

    RECT rc = {};
    GetClientRect(hwnd, &rc);
    if ((rc.right - rc.left) >= 640 && (rc.bottom - rc.top) >= 360) {
        ctx->hwnd = hwnd;
        return FALSE;
    }
    return TRUE;
}

static HWND FindMainGameWindow() {
    FindWindowCtx ctx{ GetCurrentProcessId(), nullptr };
    EnumWindows(EnumUnrealWindowProc, reinterpret_cast<LPARAM>(&ctx));
    return ctx.hwnd;
}

// ============================================================================
// 8. Automatic Background Coordinator Thread (No Hotkey Polling)
// ============================================================================
static DWORD WINAPI OptimizerThread(LPVOID) {
    wchar_t exePath[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    std::wstring exeLower(exePath);
    for (auto& ch : exeLower) ch = static_cast<wchar_t>(towlower(ch));
    if (exeLower.find(L"ff7rebirth_.exe") == std::wstring::npos) {
        return 0;
    }

    LogOpen();
    Logf("================================================================");
    Logf(" FF7 Rebirth Optimizer v1.0 (Always-On RX 7600 8GB / 1080p60)");
    Logf("================================================================");

    LoadOptimizerIni();
    InitDxgiTelemetry();

    HMODULE exeMod = GetModuleHandleW(nullptr);
    Logf("[INIT] ff7rebirth_.exe base: 0x%llX",
         static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(exeMod)));

    while (g_running.load()) {
        if (!g_pConsoleManagerSingleton) {
            g_pConsoleManagerSingleton = ResolveConsoleManagerSingleton(exeMod);
        }
        if (g_pConsoleManagerSingleton && *g_pConsoleManagerSingleton) {
            HWND hwnd = FindMainGameWindow();
            if (hwnd) {
                g_gameHwnd = hwnd;
                break;
            }
        }
        Sleep(250);
    }

    if (!g_running.load() || !g_gameHwnd) {
        LogClose();
        return 0;
    }

    // Allow startup DeviceProfile & GameUserSettings initialization to complete
    Sleep(1500);

    g_origWndProc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(g_gameHwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(SubclassedGameWndProc)));
    if (!g_origWndProc) {
        Logf("[ERR] SetWindowLongPtrW(GWLP_WNDPROC) failed (err=%lu)", GetLastError());
        LogClose();
        return 0;
    }

    Logf("[ACTIVE] Subclassed UnrealWindow (HWND=0x%llX). Applying optimizations automatically...",
         static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(g_gameHwnd)));

    LogVramTelemetry("VRAM-INIT");
    PostMessageW(g_gameHwnd, WM_APP_OPTIMIZER_CMD, CMD_APPLY_INITIAL, 0);

    ULONGLONG lastReapplyMs   = GetTickCount64();
    ULONGLONG lastTelemetryMs = lastReapplyMs;

    while (g_running.load()) {
        Sleep(1000);
        if (!g_running.load()) break;

        ULONGLONG now = GetTickCount64();

        if (g_autoReapplySec > 0 &&
            (now - lastReapplyMs >= static_cast<ULONGLONG>(g_autoReapplySec) * 1000ull)) {
            lastReapplyMs = now;
            if (IsWindow(g_gameHwnd)) {
                PostMessageW(g_gameHwnd, WM_APP_OPTIMIZER_CMD, CMD_APPLY_SILENT, 0);
            }
        }

        if (g_logTelemetrySec > 0 &&
            (now - lastTelemetryMs >= static_cast<ULONGLONG>(g_logTelemetrySec) * 1000ull)) {
            lastTelemetryMs = now;
            LogVramTelemetry("VRAM");
        }
    }

    if (g_gameHwnd && g_origWndProc && IsWindow(g_gameHwnd)) {
        SetWindowLongPtrW(g_gameHwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_origWndProc));
    }
    if (g_dxgiAdapter3) {
        g_dxgiAdapter3->Release();
        g_dxgiAdapter3 = nullptr;
    }
    LogClose();
    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_selfModule = hModule;
        DisableThreadLibraryCalls(hModule);
        if (!InitRealDwmapi()) return FALSE;
        g_running.store(true);
        g_workerThread = CreateThread(nullptr, 0, OptimizerThread, nullptr, 0, nullptr);
    } else if (reason == DLL_PROCESS_DETACH) {
        g_running.store(false);
        if (g_realDwmapi) {
            FreeLibrary(g_realDwmapi);
            g_realDwmapi = nullptr;
        }
    }
    return TRUE;
}
