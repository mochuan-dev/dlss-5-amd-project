#pragma once
// Minimal runtime shim for the standalone XeFGUnlock.asi plugin.
//
// The patch/pacing headers are adapted from OptiScaler (GPL-3.0, commit bb1619ec:
// OptiScaler/proxies/XeFGUnlock.h + OptiScaler/proxies/XeFGPacing.h). They only need two
// things from OptiScaler: logging and a few config toggles. This header provides both
// without pulling in OptiScaler itself, so the plugin can be loaded as a plain ASI
// module next to the HelixSR Scaler OptiScaler fork.

#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cctype>
#include <string>
#include <sstream>
#include <type_traits>
#include <algorithm>
#include <mutex>

namespace xefg_shim
{
inline std::wstring g_logPath;
inline std::mutex g_logMutex;

inline void SetLogPath(const std::wstring& path)
{
    std::lock_guard<std::mutex> lock(g_logMutex);
    g_logPath = path;
}

inline void LogWrite(const char* level, const std::string& msg)
{
    SYSTEMTIME st {};
    GetLocalTime(&st);

    char head[80];
    snprintf(head, sizeof(head), "[%04u-%02u-%02u %02u:%02u:%02u.%03u] [%s] ", st.wYear, st.wMonth, st.wDay, st.wHour,
             st.wMinute, st.wSecond, st.wMilliseconds, level);

    std::string line = head + msg + "\r\n";

    std::lock_guard<std::mutex> lock(g_logMutex);
    if (!g_logPath.empty())
    {
        FILE* f = _wfopen(g_logPath.c_str(), L"ab");
        if (f != nullptr)
        {
            fwrite(line.data(), 1, line.size(), f);
            fclose(f);
        }
    }
    OutputDebugStringA(line.c_str());
}

template <typename T>
inline std::string FmtValue(const T& v, const std::string& spec)
{
    using D = std::decay_t<T>;
    char buf[96];

    if constexpr (std::is_same_v<D, std::string>)
    {
        return v;
    }
    else if constexpr (std::is_same_v<D, const char*> || std::is_same_v<D, char*>)
    {
        return v != nullptr ? std::string(v) : std::string();
    }
    else if constexpr (std::is_floating_point_v<D>)
    {
        int prec = -1;
        const auto dot = spec.find('.');
        if (dot != std::string::npos && dot + 1 < spec.size() && std::isdigit(static_cast<unsigned char>(spec[dot + 1])))
            prec = std::atoi(spec.c_str() + dot + 1);

        if (prec >= 0)
        {
            snprintf(buf, sizeof(buf), "%.*f", prec, static_cast<double>(v));
            return buf;
        }
        std::ostringstream os;
        os << v;
        return os.str();
    }
    else if constexpr (std::is_integral_v<D>)
    {
        if (spec.find('x') != std::string::npos)
        {
            const bool prefix = spec.find('#') != std::string::npos;
            snprintf(buf, sizeof(buf), prefix ? "0x%llx" : "%llx", static_cast<unsigned long long>(v));
            return buf;
        }
        std::ostringstream os;
        if constexpr (sizeof(D) == 1)
            os << static_cast<int>(v);
        else
            os << v;
        return os.str();
    }
    else if constexpr (std::is_enum_v<D>)
    {
        return FmtValue(static_cast<long long>(v), spec);
    }
    else
    {
        std::ostringstream os;
        os << v;
        return os.str();
    }
}

inline void FormatInto(std::string&, const char*)
{
}

template <typename T, typename... Rest>
inline void FormatInto(std::string& out, const char* pat, const T& value, const Rest&... rest)
{
    const char* open = strchr(pat, '{');
    if (open == nullptr)
    {
        out += pat;
        return;
    }

    const char* close = strchr(open, '}');
    if (close == nullptr)
    {
        out += pat;
        return;
    }

    out.append(pat, static_cast<size_t>(open - pat));
    out += FmtValue(value, std::string(open + 1, close - open - 1));
    FormatInto(out, close + 1, rest...);
}

inline std::string FormatMsg(const char* pat)
{
    return std::string(pat);
}

template <typename... Args>
inline std::string FormatMsg(const char* pat, const Args&... args)
{
    std::string out;
    out.reserve(160);
    FormatInto(out, pat, args...);
    return out;
}
} // namespace xefg_shim

#define LOG_INFO(...) ::xefg_shim::LogWrite("INFO", ::xefg_shim::FormatMsg(__VA_ARGS__))
#define LOG_WARN(...) ::xefg_shim::LogWrite("WARN", ::xefg_shim::FormatMsg(__VA_ARGS__))
#define LOG_ERROR(...) ::xefg_shim::LogWrite("ERROR", ::xefg_shim::FormatMsg(__VA_ARGS__))
