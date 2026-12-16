// XeFGUnlock.asi - standalone OptiScaler plugin for the HelixSR Scaler package.
//
// Intel locks XeSS frame generation multi-frame (3X+) behind "am I the igxess_fg.dll build?".
// On an AMD card the shipped libxess_fg.dll reports maxSupportedInterpolations = 1, so
// OptiScaler only ever offers 2X. This plugin patches the already-mapped libxess_fg.dll in
// memory (the file on disk is never touched) and hooks its present thunk so generated frames
// above 2X are paced individually.
//
// Ported from OptiScaler upstream commit bb1619ec "XeFG: unlock multi frame generation and fix
// >2X pacing" (OptiScaler/proxies/XeFGUnlock.h + XeFGPacing.h, GPL-3.0). Changes for this
// standalone plugin:
//   - config is read from OptiScaler.ini [XeFG] UnlockMFG / MaxInterpolatedFrames / ExtraPacing
//   - the unlock is capped at 6X (5 interpolated frames), the range validated upstream; in game
//     the XeFG slider then offers 2X, 3X, 4X, 5X and 6X (anything above 6X is intentionally not
//     exposed: quality and frame pacing get much worse and it is untested upstream)
//   - logs go to OptiScaler's game folder as XeFGUnlock.log
//
// Settings (OptiScaler.ini, [XeFG]):
//   UnlockMFG=true            enable the memory patches (false/0 = leave the provider alone)
//   MaxInterpolatedFrames=5   1 = 2X only (no patches), 5 = 6X ceiling (clamped to 5); the game
//                             menu then lets the user pick 2X, 3X, 4X, 5X or 6X freely
//   ExtraPacing=true          pace each generated frame above 2X (needed for usable MFG)
//
// The plugin fails safe: if any byte at the expected RVAs differs (another libxess_fg build),
// all patches are rolled back and XeFG keeps its stock 2X behaviour.

#include "XeFGStub.h"
#include "XeFGUnlockPatches.h"

#include <map>
#include <vector>

namespace
{
constexpr int kMaxInterpolatedFrames = 5; // 5 interpolated frames = 6X ceiling (2X..6X in game)

struct Settings
{
    bool unlock = true;
    int maxInterp = kMaxInterpolatedFrames;
    bool extraPacing = true;
    std::wstring iniPath;
    std::wstring logPath;
};

HINSTANCE g_hinst = nullptr;
LONG g_started = 0;

std::wstring ModuleDir(HMODULE module)
{
    wchar_t buf[MAX_PATH * 4];
    DWORD n = GetModuleFileNameW(module, buf, static_cast<DWORD>(sizeof(buf) / sizeof(buf[0])));
    if (n == 0 || n >= sizeof(buf) / sizeof(buf[0]))
        return std::wstring();

    std::wstring s(buf, n);
    const auto slash = s.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring(L".") : s.substr(0, slash);
}

std::wstring Join(const std::wstring& dir, const wchar_t* tail)
{
    if (dir.empty())
        return tail;
    if (dir.back() == L'\\' || dir.back() == L'/')
        return dir + tail;
    return dir + L"\\" + tail;
}

bool FileExists(const std::wstring& path)
{
    return !path.empty() && GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

std::string Narrow(const std::wstring& w)
{
    if (w.empty())
        return std::string();

    const int need = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (need <= 0)
        return std::string();

    std::string out(static_cast<size_t>(need), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), need, nullptr, nullptr);
    return out;
}

bool ReadAllBytes(const std::wstring& path, std::string& out)
{
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (f == nullptr)
        return false;

    fseek(f, 0, SEEK_END);
    const long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0 || sz > 4 * 1024 * 1024)
    {
        fclose(f);
        return false;
    }

    out.resize(static_cast<size_t>(sz));
    const size_t got = fread(out.data(), 1, out.size(), f);
    fclose(f);
    out.resize(got);
    return true;
}

std::string Trim(const std::string& s)
{
    size_t a = 0;
    size_t b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n'))
        a++;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n'))
        b--;
    return s.substr(a, b - a);
}

std::string Lower(std::string s)
{
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool ParseBool(const std::string& raw, bool fallback)
{
    const std::string v = Lower(Trim(raw));
    if (v.empty() || v == "auto")
        return fallback;
    if (v == "true" || v == "1" || v == "on" || v == "yes")
        return true;
    if (v == "false" || v == "0" || v == "off" || v == "no")
        return false;
    return fallback;
}

int ParseInt(const std::string& raw, int fallback)
{
    const std::string v = Lower(Trim(raw));
    if (v.empty() || v == "auto")
        return fallback;

    char* end = nullptr;
    const long n = strtol(v.c_str(), &end, 10);
    if (end == v.c_str() || *end != '\0')
        return fallback;
    return static_cast<int>(n);
}

struct XeFgSection
{
    bool found = false;
    std::map<std::string, std::string> kv;
};

XeFgSection ReadXeFgSection(const std::wstring& path)
{
    XeFgSection out;
    std::string text;
    if (!ReadAllBytes(path, text))
        return out;

    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF)
        text.erase(0, 3);

    std::string section;
    size_t start = 0;
    while (start <= text.size())
    {
        size_t nl = text.find('\n', start);
        if (nl == std::string::npos)
            nl = text.size();

        const std::string line = Trim(text.substr(start, nl - start));
        start = nl + 1;

        if (line.empty() || line[0] == ';' || line[0] == '#')
            continue;

        if (line.front() == '[' && line.back() == ']')
        {
            section = Lower(Trim(line.substr(1, line.size() - 2)));
            if (section == "xefg")
                out.found = true;
            continue;
        }

        if (section != "xefg")
            continue;

        const auto eq = line.find('=');
        if (eq == std::string::npos)
            continue;

        const std::string key = Lower(Trim(line.substr(0, eq)));
        std::string val = Trim(line.substr(eq + 1));

        // Strip an inline comment only when it is not the whole value.
        const auto semi = val.find_first_of(";#");
        if (semi != std::string::npos)
            val = Trim(val.substr(0, semi));

        if (!key.empty())
            out.kv[key] = val;
    }
    return out;
}

std::wstring FindIniPath()
{
    std::vector<std::wstring> candidates;
    const std::wstring exeDir = ModuleDir(nullptr);
    const std::wstring pluginDir = ModuleDir(g_hinst);

    if (!exeDir.empty())
        candidates.push_back(Join(exeDir, L"OptiScaler.ini"));

    if (!pluginDir.empty())
    {
        const std::wstring optiDir = Join(pluginDir, L"..");
        candidates.push_back(Join(optiDir, L"OptiScaler.ini"));
        candidates.push_back(Join(Join(optiDir, L".."), L"OptiScaler.ini"));
        candidates.push_back(Join(pluginDir, L"OptiScaler.ini"));
    }

    for (const auto& c : candidates)
    {
        if (FileExists(c))
            return c;
    }
    return candidates.empty() ? std::wstring() : candidates.front();
}

Settings LoadSettings()
{
    Settings s;
    s.iniPath = FindIniPath();

    if (!s.iniPath.empty())
    {
        const auto slash = s.iniPath.find_last_of(L"\\/");
        const std::wstring root = slash == std::wstring::npos ? std::wstring(L".") : s.iniPath.substr(0, slash);
        s.logPath = Join(root, L"XeFGUnlock.log");
    }
    else
    {
        s.logPath = Join(ModuleDir(g_hinst), L"XeFGUnlock.log");
    }
    xefg_shim::SetLogPath(s.logPath);

    const XeFgSection sec = ReadXeFgSection(s.iniPath);
    if (sec.found)
    {
        auto get = [&](const char* key) -> const std::string* {
            const auto it = sec.kv.find(key);
            return it == sec.kv.end() ? nullptr : &it->second;
        };

        if (const std::string* v = get("unlockmfg"))
            s.unlock = ParseBool(*v, s.unlock);
        if (const std::string* v = get("maxinterpolatedframes"))
        {
            const int n = ParseInt(*v, s.maxInterp);
            if (n >= 1)
                s.maxInterp = n > kMaxInterpolatedFrames ? kMaxInterpolatedFrames : n;
        }
        if (const std::string* v = get("extrapacing"))
            s.extraPacing = ParseBool(*v, s.extraPacing);
    }

    if (s.maxInterp < 1)
        s.maxInterp = 1;
    if (s.maxInterp > kMaxInterpolatedFrames)
        s.maxInterp = kMaxInterpolatedFrames;
    return s;
}

void LogStartup(const Settings& s)
{
    LOG_INFO("XeFGUnlock.asi loaded (standalone port of OptiScaler XeFG MFG unlock + pacing)");
    LOG_INFO("XeFG unlock: ini={} UnlockMFG={} MaxInterpolatedFrames={} (menu ceiling {}X) ExtraPacing={}",
             s.iniPath.empty() ? std::string("(OptiScaler.ini not found)") : Narrow(s.iniPath), s.unlock, s.maxInterp,
             s.maxInterp + 1, s.extraPacing);
}

bool UnlockReady(const Settings& s)
{
    if (!s.unlock)
    {
        LOG_INFO("XeFG unlock: disabled by config (XeFG\\UnlockMFG=false); provider stays at 2X");
        return false;
    }

    if (s.maxInterp <= 1)
    {
        LOG_INFO("XeFG unlock: MaxInterpolatedFrames=1 (plain 2X), nothing to patch");
        return false;
    }
    return true;
}

void ApplyToProvider(HMODULE provider, const Settings& s)
{
    LOG_INFO("XeFG unlock: libxess_fg.dll module at {:#x}", static_cast<uint64_t>(reinterpret_cast<uintptr_t>(provider)));

    if (!XeFGUnlock::Apply(provider, s.maxInterp, s.extraPacing))
    {
        LOG_WARN("XeFG unlock: not applied (provider build mismatch or patches rejected); XeFG stays at 2X");
        return;
    }

    LOG_INFO("XeFG unlock: ready - in game Insert > Frame Generation, XeFG multiplier up to {}X", s.maxInterp + 1);
}

void WorkerWaitAndApply()
{
    const Settings s = LoadSettings();
    LogStartup(s);
    if (!UnlockReady(s))
        return;

    // libxess_fg.dll is normally mapped by OptiScaler's XeFG proxy before ASI plugins load. If it
    // is not there yet, wait up to 180 s for it to appear; OptiScaler calls its exports later,
    // when the swap chain is created.
    HMODULE provider = nullptr;
    for (int i = 0; i < 9000; i++)
    {
        provider = GetModuleHandleW(L"libxess_fg.dll");
        if (provider != nullptr)
            break;
        Sleep(20);
    }

    if (provider == nullptr)
    {
        LOG_WARN("XeFG unlock: libxess_fg.dll was not loaded within 180 s; XeFG stays at 2X");
        return;
    }

    ApplyToProvider(provider, s);
}

DWORD WINAPI WorkerProc(LPVOID)
{
    WorkerWaitAndApply();
    return 0;
}

DWORD WINAPI FallbackProc(LPVOID)
{
    // Used only when the loader does not call InitializeASI(): give it a second, then run.
    Sleep(1000);
    if (InterlockedCompareExchange(&g_started, 1, 0) == 0)
        WorkerWaitAndApply();
    return 0;
}
} // namespace

// OptiScaler's ASI plugin loader looks for these optional exports and calls InitializeASI()
// synchronously right after LoadLibrary, before the game's swap chain is created. Patch the
// provider there when it is already mapped, so the first xefgSwapChainGetProperties() already
// reports the raised ceiling. PatchResult is intentionally NOT exported (the loader treats
// exporters of PatchResult as OptiPatcher and disables spoofing).
extern "C" __declspec(dllexport) void InitializeASI()
{
    const HMODULE provider = GetModuleHandleW(L"libxess_fg.dll");

    if (InterlockedCompareExchange(&g_started, 1, 0) != 0)
        return;

    if (provider != nullptr)
    {
        const Settings s = LoadSettings();
        LogStartup(s);
        if (UnlockReady(s))
            ApplyToProvider(provider, s);
        return;
    }

    HANDLE th = CreateThread(nullptr, 0, WorkerProc, nullptr, 0, nullptr);
    if (th != nullptr)
        CloseHandle(th);
}

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        g_hinst = hinst;
        DisableThreadLibraryCalls(hinst);
        // Fallback only: if the loader never calls InitializeASI, patch from a worker thread.
        HANDLE th = CreateThread(nullptr, 0, FallbackProc, nullptr, 0, nullptr);
        if (th != nullptr)
            CloseHandle(th);
    }
    return TRUE;
}
