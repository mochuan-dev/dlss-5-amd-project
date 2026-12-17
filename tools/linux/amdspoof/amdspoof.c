/* AmdSpoofing.asi - Linux/Proton replacement build of AmdSpoofing
 *
 * Reports the AMD GPU to the game as an NVIDIA card, so games that require an
 * NVIDIA adapter offer their DLSS (super resolution) option under Proton/Wine.
 *
 * Generic, not tied to one card model: every PCI id pair (VEN_1002 + DEV_xxxx)
 * and every AMD/Radeon/ATI name is rewritten to one NVIDIA identity, whatever
 * device id the real AMD GPU has.  The default identity is
 * NVIDIA GeForce RTX 5090 (10DE:2684, UMD nvwgf2umx.dll, the same 10DE:2684
 * OptiScaler's own [Spoofing] uses by default).  It can be overridden with the
 * upstream plugin's keys in OptiScaler.ini [Spoofing]:
 *   SpoofedVendorId / SpoofedDeviceId / SpoofedGPUName
 * ("auto" or missing keeps the default).  An AmdSpoofing.ini beside the plugin
 * is read too and wins over OptiScaler.ini.
 */
#include <windows.h>
#include <setupapi.h>
#include <devpropdef.h>
#include <devpkey.h>
#include <stddef.h>
static const GUID g_devprop_fmtid = {0xa45c254e,0xdf1c,0x4efd,{0x80,0x20,0x67,0xd1,0x46,0xa8,0x50,0xe0}};
static const GUID g_devprop_bus_fmtid = {0x540b947e,0x8b40,0x45bc,{0xa8,0xa2,0x6a,0x0b,0x89,0x4c,0xbd,0xa2}};
#define PID_DEVICEDESC 2
#define PID_HARDWAREIDS 3
#define PID_COMPATIBLEIDS 4
#define PID_MANUFACTURER 13
#define PID_FRIENDLYNAME 14
#define PID_BUSREPORTEDDESC 4
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <stdlib.h>
#include <MinHook.h>

/* ---------------- identity ---------------- */
static WCHAR g_name[160] = L"NVIDIA GeForce RTX 5090";
static char g_name_a[320] = "NVIDIA GeForce RTX 5090";
static WCHAR g_mfg[64] = L"NVIDIA";
static const WCHAR g_drv[] = L"nvwgf2umx.dll";
static unsigned g_vendor = 0x10DE;
static unsigned g_device = 0x2684;
static WCHAR g_ven_w[16], g_dev_w[16];
static char g_ven_a[16], g_dev_a[16];

/* ---------------- logging ---------------- */
static HMODULE g_self;
static int g_log_regprop, g_log_devprop, g_log_qai, g_log_edd;
static void logmsg(const char *fmt, ...) {
    char path[MAX_PATH];
    if (!GetModuleFileNameA(g_self, path, MAX_PATH)) return;
    char *slash = strrchr(path, '\\');
    if (slash) *slash = 0;
    strcat(path, "\\AmdSpoofing.log");
    FILE *f = fopen(path, "a");
    if (!f) return;
    SYSTEMTIME st; GetLocalTime(&st);
    fprintf(f, "%04u-%02u-%02uT%02u:%02u:%02uZ ", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
    fputc('\n', f); fclose(f);
}

/* ---------------- small string helpers ---------------- */
static WCHAR up_w(WCHAR c) { return (c >= L'a' && c <= L'z') ? (WCHAR)(c - 32) : c; }
static char up_a(char c) { return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c; }
static int is_alnum_w(WCHAR c) {
    return (c >= L'0' && c <= L'9') || (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z');
}
static int is_alnum_a(char c) {
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}
static WCHAR *wcsistr_(const WCHAR *hay, const WCHAR *needle) {
    size_t nl = wcslen(needle), i;
    if (!nl) return (WCHAR *)hay;
    for (; *hay; ++hay) {
        for (i = 0; i < nl; ++i) {
            if (!hay[i] || up_w(hay[i]) != up_w(needle[i])) break;
        }
        if (i == nl) return (WCHAR *)hay;
    }
    return NULL;
}
static char *stristr_(const char *hay, const char *needle) {
    size_t nl = strlen(needle), i;
    if (!nl) return (char *)hay;
    for (; *hay; ++hay) {
        for (i = 0; i < nl; ++i) {
            if (!hay[i] || up_a(hay[i]) != up_a(needle[i])) break;
        }
        if (i == nl) return (char *)hay;
    }
    return NULL;
}
static int has_word_w(const WCHAR *s, const WCHAR *word) {
    size_t n = wcslen(word);
    const WCHAR *p = s;
    while ((p = wcsistr_(p, word)) != NULL) {
        WCHAR prev = (p == s) ? L' ' : p[-1];
        if (!is_alnum_w(prev) && !is_alnum_w(p[n])) return 1;
        p++;
    }
    return 0;
}
static int has_word_a(const char *s, const char *word) {
    size_t n = strlen(word);
    const char *p = s;
    while ((p = stristr_(p, word)) != NULL) {
        char prev = (p == s) ? ' ' : p[-1];
        if (!is_alnum_a(prev) && !is_alnum_a(p[n])) return 1;
        p++;
    }
    return 0;
}
static int is_amd_w(const WCHAR *s) {
    if (!s) return 0;
    return wcsistr_(s, L"AMD") != NULL || wcsistr_(s, L"Radeon") != NULL ||
           wcsistr_(s, L"Advanced Micro Devices") != NULL || has_word_w(s, L"ATI");
}
static int is_amd_a(const char *s) {
    if (!s) return 0;
    return stristr_(s, "AMD") != NULL || stristr_(s, "Radeon") != NULL ||
           stristr_(s, "Advanced Micro Devices") != NULL || has_word_a(s, "ATI");
}
static void copy_w(WCHAR *dst, DWORD chars, const WCHAR *src) {
    DWORD i = 0;
    if (!dst || !chars) return;
    for (; i + 1 < chars && src[i]; ++i) dst[i] = src[i];
    dst[i] = 0;
}
static void copy_a(char *dst, DWORD chars, const char *src) {
    DWORD i = 0;
    if (!dst || !chars) return;
    for (; i + 1 < chars && src[i]; ++i) dst[i] = src[i];
    dst[i] = 0;
}

/* ---------------- string patching ---------------- */
static int is_hex_w(WCHAR c) {
    return (c >= L'0' && c <= L'9') || (c >= L'A' && c <= L'F') || (c >= L'a' && c <= L'f');
}
static int is_hex_a(char c) {
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f');
}

static void patch_w(WCHAR *s, DWORD chars) {
    if (s && chars && is_amd_w(s)) copy_w(s, chars, g_name);
}
static void patch_mfg_w(WCHAR *s, DWORD chars) {
    if (s && chars && is_amd_w(s)) copy_w(s, chars, g_mfg);
}
static void patch_a(char *s, DWORD chars) {
    if (s && chars && is_amd_a(s)) copy_a(s, chars, g_name_a);
}
static void patch_mfg_a(char *s, DWORD chars) {
    if (s && chars && is_amd_a(s)) copy_a(s, chars, "NVIDIA");
}

/* Rewrite any AMD PCI id string: VEN_1002 -> VEN_<vendor>, and, once the string
 * is known to be an AMD device, every DEV_xxxx -> DEV_<device>.  Case-insensitive
 * on input, always replaced with the upper-case configured ids. */
static void patch_ids_w(WCHAR *s, DWORD chars) {
    WCHAR *p;
    size_t len;
    int amd = 0;
    (void)chars;
    if (!s) return;
    len = wcslen(s);
    p = s;
    while ((p = wcsistr_(p, L"VEN_1002")) != NULL) {
        wmemcpy(p, g_ven_w, 8);
        amd = 1;
        p += 8;
    }
    if (!amd) return;
    p = s;
    while ((p = wcsistr_(p, L"DEV_")) != NULL) {
        if ((size_t)(p - s) + 8 <= len && is_hex_w(p[4]) && is_hex_w(p[5]) &&
            is_hex_w(p[6]) && is_hex_w(p[7])) {
            wmemcpy(p, g_dev_w, 8);
            p += 8;
        } else {
            p += 4;
        }
    }
}
static void patch_ids_a(char *s, DWORD chars) {
    char *p;
    size_t len;
    int amd = 0;
    (void)chars;
    if (!s) return;
    len = strlen(s);
    p = s;
    while ((p = stristr_(p, "VEN_1002")) != NULL) {
        memcpy(p, g_ven_a, 8);
        amd = 1;
        p += 8;
    }
    if (!amd) return;
    p = s;
    while ((p = stristr_(p, "DEV_")) != NULL) {
        if ((size_t)(p - s) + 8 <= len && is_hex_a(p[4]) && is_hex_a(p[5]) &&
            is_hex_a(p[6]) && is_hex_a(p[7])) {
            memcpy(p, g_dev_a, 8);
            p += 8;
        } else {
            p += 4;
        }
    }
}

/* ---------------- identity setup (ini) ---------------- */
static int ci_eq_n(const char *a, const char *b, size_t n) {
    size_t i;
    for (i = 0; i < n; ++i) {
        if (up_a(a[i]) != up_a(b[i])) return 0;
    }
    return 1;
}
static int ci_eq(const char *a, const char *b) {
    size_t n = strlen(b);
    return strlen(a) == n && ci_eq_n(a, b, n);
}
static unsigned parse_hex16(const char *s, int *ok) {
    char *end;
    unsigned long v;
    *ok = 0;
    if (!s || !*s) return 0;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    if (!*s) return 0;
    v = strtoul(s, &end, 16);
    while (*end == ' ' || *end == '\t') end++;
    if (*end || v > 0xFFFF) return 0;
    *ok = 1;
    return (unsigned)v;
}
static void set_gpu_name(const char *v) {
    WCHAR tmp[160];
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, v, -1, tmp, 160);
    if (n <= 0) n = MultiByteToWideChar(CP_ACP, 0, v, -1, tmp, 160);
    if (n > 0) {
        wcsncpy(g_name, tmp, 159);
        g_name[159] = 0;
    }
}
static void parse_ini_text(char *text) {
    int in_spoof = 0;
    char *p = text;
    for (;;) {
        char *line = p;
        char *nl = strchr(p, '\n');
        char *b, *e;
        if (nl) { *nl = 0; p = nl + 1; } else { p += strlen(p); }
        b = line;
        e = line + strlen(line);
        while (b < e && (*b == ' ' || *b == '\t' || *b == '\r')) b++;
        while (e > b && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r')) e--;
        *e = 0;
        if (!*b || *b == ';' || *b == '#') {
            /* comment / empty */
        } else if (*b == '[') {
            char *rb = b + 1, *re = e;
            if (re > rb && re[-1] == ']') re--;
            in_spoof = (re - rb == 8 && ci_eq_n(rb, "Spoofing", 8));
        } else if (in_spoof) {
            char *eq = strchr(b, '=');
            if (eq) {
                char *kb = b, *ke = eq, *vb = eq + 1, *ve = e;
                while (kb < ke && (*kb == ' ' || *kb == '\t')) kb++;
                while (ke > kb && (ke[-1] == ' ' || ke[-1] == '\t')) ke--;
                char *c;
                while (vb < ve && (*vb == ' ' || *vb == '\t')) vb++;
                while (ve > vb && (ve[-1] == ' ' || ve[-1] == '\t')) ve--;
                /* drop an inline " ; comment" / " # comment" after whitespace */
                for (c = vb; c < ve; ++c) {
                    if ((*c == ';' || *c == '#') && (c == vb || c[-1] == ' ' || c[-1] == '\t')) { ve = c; break; }
                }
                while (ve > vb && (ve[-1] == ' ' || ve[-1] == '\t')) ve--;
                if (ve - vb >= 2 && ((*vb == '"' && ve[-1] == '"') || (*vb == '\'' && ve[-1] == '\''))) { vb++; ve--; }
                *ve = 0;
                if (ke - kb == 15 && ci_eq_n(kb, "SpoofedVendorId", 15)) {
                    if (!ci_eq(vb, "auto")) { int ok = 0; unsigned v = parse_hex16(vb, &ok); if (ok && v) g_vendor = v; }
                } else if (ke - kb == 15 && ci_eq_n(kb, "SpoofedDeviceId", 15)) {
                    if (!ci_eq(vb, "auto")) { int ok = 0; unsigned v = parse_hex16(vb, &ok); if (ok && v) g_device = v; }
                } else if (ke - kb == 14 && ci_eq_n(kb, "SpoofedGPUName", 14)) {
                    if (!ci_eq(vb, "auto") && *vb) set_gpu_name(vb);
                }
            }
        }
        if (!*p) break;
    }
}
static void load_ini_file(const WCHAR *path) {
    static char buf[262144];
    static char conv[262144];
    FILE *f = _wfopen(path, L"rb");
    size_t n;
    unsigned char *u;
    if (!f) return;
    n = fread(buf, 1, sizeof(buf) - 2, f);
    fclose(f);
    buf[n] = 0;
    u = (unsigned char *)buf;
    if (n >= 3 && u[0] == 0xEF && u[1] == 0xBB && u[2] == 0xBF) {
        parse_ini_text(buf + 3);
    } else if (n >= 2 && u[0] == 0xFF && u[1] == 0xFE) {
        int wlen = (int)((n - 2) / 2);
        int alen = WideCharToMultiByte(CP_UTF8, 0, (WCHAR *)(buf + 2), wlen, NULL, 0, NULL, NULL);
        if (alen > 0 && alen < (int)sizeof(conv)) {
            WideCharToMultiByte(CP_UTF8, 0, (WCHAR *)(buf + 2), wlen, conv, alen, NULL, NULL);
            conv[alen] = 0;
            parse_ini_text(conv);
        }
    } else {
        parse_ini_text(buf);
    }
}
static void try_load_ini(const WCHAR *dir, const WCHAR *tail) {
    WCHAR p[MAX_PATH * 2];
    if (wcslen(dir) + wcslen(tail) + 1 >= sizeof(p) / sizeof(p[0])) return;
    wcscpy(p, dir);
    wcscat(p, tail);
    load_ini_file(p);
}
static void make_id_w(WCHAR *dst, const WCHAR *prefix, unsigned v) {
    static const WCHAR hex[] = L"0123456789ABCDEF";
    while (*prefix) *dst++ = *prefix++;
    *dst++ = hex[(v >> 12) & 0xF];
    *dst++ = hex[(v >> 8) & 0xF];
    *dst++ = hex[(v >> 4) & 0xF];
    *dst++ = hex[v & 0xF];
    *dst = 0;
}
static void make_id_a(char *dst, const char *prefix, unsigned v) {
    static const char hex[] = "0123456789ABCDEF";
    while (*prefix) *dst++ = *prefix++;
    *dst++ = hex[(v >> 12) & 0xF];
    *dst++ = hex[(v >> 8) & 0xF];
    *dst++ = hex[(v >> 4) & 0xF];
    *dst++ = hex[v & 0xF];
    *dst = 0;
}
static void init_identity(void) {
    WCHAR path[MAX_PATH], dir[MAX_PATH], cwd[MAX_PATH];
    if (GetModuleFileNameW(g_self, path, MAX_PATH)) {
        WCHAR *slash = wcsrchr(path, L'\\');
        if (slash) *slash = 0;
        wcsncpy(dir, path, MAX_PATH - 1);
        dir[MAX_PATH - 1] = 0;
        /* OptiScaler.ini: one level up if plugins/ sits under OptiScaler/, two
         * levels up in the installed layout (<game>/OptiScaler.ini beside
         * <game>/OptiScaler/plugins), then the plugin folder itself. */
        try_load_ini(dir, L"\\..\\OptiScaler.ini");
        try_load_ini(dir, L"\\..\\..\\OptiScaler.ini");
        try_load_ini(dir, L"\\OptiScaler.ini");
        if (GetCurrentDirectoryW(MAX_PATH, cwd)) try_load_ini(cwd, L"\\OptiScaler.ini");
        /* plugin-local override wins */
        try_load_ini(dir, L"\\AmdSpoofing.ini");
    }
    make_id_w(g_ven_w, L"VEN_", g_vendor & 0xFFFF);
    make_id_w(g_dev_w, L"DEV_", g_device & 0xFFFF);
    make_id_a(g_ven_a, "VEN_", g_vendor & 0xFFFF);
    make_id_a(g_dev_a, "DEV_", g_device & 0xFFFF);
    WideCharToMultiByte(CP_UTF8, 0, g_name, -1, g_name_a, sizeof(g_name_a), NULL, NULL);
    g_name_a[sizeof(g_name_a) - 1] = 0;
}
static void log_identity(void) {
    logmsg("identity: %s (VEN_%04X DEV_%04X, umd=nvwgf2umx.dll)", g_name_a, g_vendor & 0xFFFF, g_device & 0xFFFF);
}

/* ---------------- SetupAPI ---------------- */
typedef BOOL (WINAPI *PFN_SetupDiGetDeviceRegistryPropertyW)(HDEVINFO, PSP_DEVINFO_DATA, DWORD, PDWORD, PBYTE, DWORD, PDWORD);
typedef BOOL (WINAPI *PFN_SetupDiGetDeviceRegistryPropertyA)(HDEVINFO, PSP_DEVINFO_DATA, DWORD, PDWORD, PBYTE, DWORD, PDWORD);
typedef BOOL (WINAPI *PFN_SetupDiGetDevicePropertyW)(HDEVINFO, PSP_DEVINFO_DATA, const DEVPROPKEY *, DEVPROPTYPE *, PBYTE, DWORD, PDWORD, DWORD);
typedef BOOL (WINAPI *PFN_SetupDiGetDeviceInterfaceDetailW)(HDEVINFO, PSP_DEVICE_INTERFACE_DATA, PSP_DEVICE_INTERFACE_DETAIL_DATA_W, DWORD, PDWORD, PSP_DEVINFO_DATA);
typedef BOOL (WINAPI *PFN_SetupDiGetDeviceInterfaceDetailA)(HDEVINFO, PSP_DEVICE_INTERFACE_DATA, PSP_DEVICE_INTERFACE_DETAIL_DATA_A, DWORD, PDWORD, PSP_DEVINFO_DATA);
static PFN_SetupDiGetDeviceRegistryPropertyW o_regpropW;
static PFN_SetupDiGetDeviceRegistryPropertyA o_regpropA;
static PFN_SetupDiGetDevicePropertyW o_devpropW;
static PFN_SetupDiGetDeviceInterfaceDetailW o_ifdetailW;
static PFN_SetupDiGetDeviceInterfaceDetailA o_ifdetailA;

static BOOL WINAPI hk_SetupDiGetDeviceRegistryPropertyW(HDEVINFO set, PSP_DEVINFO_DATA data, DWORD prop,
                                                        PDWORD type, PBYTE buf, DWORD size, PDWORD req) {
    BOOL ok = o_regpropW(set, data, prop, type, buf, size, req);
    if (g_log_regprop < 12 && (prop == SPDRP_DEVICEDESC || prop == SPDRP_FRIENDLYNAME || prop == SPDRP_MFG || prop == SPDRP_HARDWAREID)) {
        g_log_regprop++; logmsg("regpropW prop=%lu ok=%d", (unsigned long)prop, (int)ok);
    }
    if (!ok || !buf) return ok;
    switch (prop) {
        case SPDRP_DEVICEDESC:
        case SPDRP_FRIENDLYNAME: patch_w((WCHAR *)buf, size / sizeof(WCHAR)); break;
        case SPDRP_MFG: patch_mfg_w((WCHAR *)buf, size / sizeof(WCHAR)); break;
        case SPDRP_HARDWAREID:
        case SPDRP_COMPATIBLEIDS: {
            WCHAR *p = (WCHAR *)buf;
            DWORD c = size / sizeof(WCHAR);
            while (*p && (DWORD)(p - (WCHAR *)buf) < c) {
                patch_ids_w(p, c - (DWORD)(p - (WCHAR *)buf));
                p += wcslen(p) + 1;
            }
            break;
        }
    }
    return ok;
}
static BOOL WINAPI hk_SetupDiGetDeviceRegistryPropertyA(HDEVINFO set, PSP_DEVINFO_DATA data, DWORD prop,
                                                        PDWORD type, PBYTE buf, DWORD size, PDWORD req) {
    BOOL ok = o_regpropA(set, data, prop, type, buf, size, req);
    if (!ok || !buf) return ok;
    switch (prop) {
        case SPDRP_DEVICEDESC:
        case SPDRP_FRIENDLYNAME: patch_a((char *)buf, size); break;
        case SPDRP_MFG: patch_mfg_a((char *)buf, size); break;
        case SPDRP_HARDWAREID:
        case SPDRP_COMPATIBLEIDS: {
            char *p = (char *)buf;
            DWORD c = size;
            while (*p && (DWORD)(p - (char *)buf) < c) {
                patch_ids_a(p, c - (DWORD)(p - (char *)buf));
                p += strlen(p) + 1;
            }
            break;
        }
    }
    return ok;
}
static BOOL WINAPI hk_SetupDiGetDevicePropertyW(HDEVINFO set, PSP_DEVINFO_DATA data, const DEVPROPKEY *key,
                                                DEVPROPTYPE *type, PBYTE buf, DWORD size, PDWORD req, DWORD flags) {
    BOOL ok = o_devpropW(set, data, key, type, buf, size, req, flags);
    if (g_log_devprop < 12 && key) { g_log_devprop++; logmsg("devpropW pid=%lu ok=%d", (unsigned long)key->pid, (int)ok); }
    if (!ok || !buf || !key) return ok;
    if (IsEqualGUID(&key->fmtid, &g_devprop_fmtid)) {
        switch (key->pid) {
            case PID_DEVICEDESC:
            case PID_FRIENDLYNAME:
                patch_w((WCHAR *)buf, size / sizeof(WCHAR));
                break;
            case PID_MANUFACTURER:
                patch_mfg_w((WCHAR *)buf, size / sizeof(WCHAR));
                break;
            case PID_HARDWAREIDS:
            case PID_COMPATIBLEIDS: {
                WCHAR *p = (WCHAR *)buf;
                DWORD c = size / sizeof(WCHAR);
                while (*p && (DWORD)(p - (WCHAR *)buf) < c) {
                    patch_ids_w(p, c - (DWORD)(p - (WCHAR *)buf));
                    p += wcslen(p) + 1;
                }
                break;
            }
            default: break;
        }
    } else if (IsEqualGUID(&key->fmtid, &g_devprop_bus_fmtid) && key->pid == PID_BUSREPORTEDDESC) {
        patch_w((WCHAR *)buf, size / sizeof(WCHAR));
    }
    return ok;
}
static BOOL WINAPI hk_SetupDiGetDeviceInterfaceDetailW(HDEVINFO set, PSP_DEVICE_INTERFACE_DATA iface,
                                                       PSP_DEVICE_INTERFACE_DETAIL_DATA_W detail, DWORD size,
                                                       PDWORD req, PSP_DEVINFO_DATA data) {
    BOOL ok = o_ifdetailW(set, iface, detail, size, req, data);
    if (ok && detail) {
        DWORD off = (DWORD)offsetof(SP_DEVICE_INTERFACE_DETAIL_DATA_W, DevicePath);
        if (size > off) patch_ids_w(detail->DevicePath, (size - off) / sizeof(WCHAR));
    }
    return ok;
}
static BOOL WINAPI hk_SetupDiGetDeviceInterfaceDetailA(HDEVINFO set, PSP_DEVICE_INTERFACE_DATA iface,
                                                       PSP_DEVICE_INTERFACE_DETAIL_DATA_A detail, DWORD size,
                                                       PDWORD req, PSP_DEVINFO_DATA data) {
    BOOL ok = o_ifdetailA(set, iface, detail, size, req, data);
    if (ok && detail) {
        DWORD off = (DWORD)offsetof(SP_DEVICE_INTERFACE_DETAIL_DATA_A, DevicePath);
        if (size > off) patch_ids_a(detail->DevicePath, size - off);
    }
    return ok;
}

/* ---------------- D3DKMT ---------------- */
typedef struct _QAI { UINT hAdapter; UINT Type; VOID *pPrivateDriverData; UINT PrivateDriverDataSize; } QAI;
typedef struct _UMDFILE { UINT Version; WCHAR UmdFileName[MAX_PATH]; } UMDFILE;
typedef LONG (WINAPI *PFN_D3DKMTQueryAdapterInfo)(QAI *);
static PFN_D3DKMTQueryAdapterInfo o_qai;

static LONG WINAPI hk_D3DKMTQueryAdapterInfo(QAI *info) {
    if (g_log_qai < 20 && info) { g_log_qai++; logmsg("qai type=%u size=%u", info->Type, info->PrivateDriverDataSize); }
    if (!info) return o_qai ? o_qai(info) : -1073741822L;
    if (info->Type == 1 && info->pPrivateDriverData &&
        info->PrivateDriverDataSize >= sizeof(UMDFILE)) {
        UMDFILE *name = (UMDFILE *)info->pPrivateDriverData;
        wcsncpy(name->UmdFileName, g_drv, MAX_PATH - 1);
        name->UmdFileName[MAX_PATH - 1] = 0;
        return 0;
    }
    return o_qai ? o_qai(info) : -1073741822L;
}

/* ---------------- User32 ---------------- */
typedef BOOL (WINAPI *PFN_EnumDisplayDevicesW)(LPCWSTR, DWORD, PDISPLAY_DEVICEW, DWORD);
typedef BOOL (WINAPI *PFN_EnumDisplayDevicesA)(LPCSTR, DWORD, PDISPLAY_DEVICEA, DWORD);
static PFN_EnumDisplayDevicesW o_eddW;
static PFN_EnumDisplayDevicesA o_eddA;

static BOOL WINAPI hk_EnumDisplayDevicesW(LPCWSTR dev, DWORD num, PDISPLAY_DEVICEW dd, DWORD flags) {
    BOOL ok = o_eddW(dev, num, dd, flags);
    if (g_log_edd < 12 && dd) { g_log_edd++; logmsg("EnumDisplayDevicesW num=%lu ok=%d", (unsigned long)num, (int)ok); }
    if (ok && dd) {
        patch_w(dd->DeviceString, 128);
        patch_ids_w(dd->DeviceID, 128);
    }
    return ok;
}
static BOOL WINAPI hk_EnumDisplayDevicesA(LPCSTR dev, DWORD num, PDISPLAY_DEVICEA dd, DWORD flags) {
    BOOL ok = o_eddA(dev, num, dd, flags);
    if (ok && dd) {
        patch_a(dd->DeviceString, 128);
        patch_ids_a(dd->DeviceID, 128);
    }
    return ok;
}

/* ---------------- init ---------------- */
static void install(const char *label, LPCWSTR dll, LPCSTR name, LPVOID hook, LPVOID *orig) {
    MH_STATUS st = MH_CreateHookApi(dll, name, hook, orig);
    logmsg("hook %s -> %d", label, (int)st);
}

__declspec(dllexport) void InitializeASI(void) {
    MH_STATUS st;
    init_identity();
    log_identity();
    st = MH_Initialize();
    logmsg("replacement AmdSpoofing: MH_Initialize=%d", (int)st);
    if (st != MH_OK && st != MH_ERROR_ALREADY_INITIALIZED) return;

    install("SetupDiGetDeviceRegistryPropertyW", L"setupapi.dll", "SetupDiGetDeviceRegistryPropertyW",
            hk_SetupDiGetDeviceRegistryPropertyW, (LPVOID *)&o_regpropW);
    install("SetupDiGetDeviceRegistryPropertyA", L"setupapi.dll", "SetupDiGetDeviceRegistryPropertyA",
            hk_SetupDiGetDeviceRegistryPropertyA, (LPVOID *)&o_regpropA);
    install("SetupDiGetDevicePropertyW", L"setupapi.dll", "SetupDiGetDevicePropertyW",
            hk_SetupDiGetDevicePropertyW, (LPVOID *)&o_devpropW);
    install("SetupDiGetDeviceInterfaceDetailW", L"setupapi.dll", "SetupDiGetDeviceInterfaceDetailW",
            hk_SetupDiGetDeviceInterfaceDetailW, (LPVOID *)&o_ifdetailW);
    install("SetupDiGetDeviceInterfaceDetailA", L"setupapi.dll", "SetupDiGetDeviceInterfaceDetailA",
            hk_SetupDiGetDeviceInterfaceDetailA, (LPVOID *)&o_ifdetailA);
    install("D3DKMTQueryAdapterInfo", L"gdi32.dll", "D3DKMTQueryAdapterInfo",
            hk_D3DKMTQueryAdapterInfo, (LPVOID *)&o_qai);
    install("EnumDisplayDevicesW", L"user32.dll", "EnumDisplayDevicesW",
            hk_EnumDisplayDevicesW, (LPVOID *)&o_eddW);
    install("EnumDisplayDevicesA", L"user32.dll", "EnumDisplayDevicesA",
            hk_EnumDisplayDevicesA, (LPVOID *)&o_eddA);

    st = MH_EnableHook(MH_ALL_HOOKS);
    logmsg("replacement AmdSpoofing: MH_EnableHook=%d", (int)st);
}

__declspec(dllexport) void AmdSpoofingPreservesIdentity(void) {}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = inst;
        DisableThreadLibraryCalls(inst);
        logmsg("replacement AmdSpoofing loaded");
    }
    return TRUE;
}
