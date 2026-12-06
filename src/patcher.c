
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <bcrypt.h>
#include <winver.h>
#include <tlhelp32.h>
#include <winreg.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef min
#define min(a, b) ((a) < (b) ? (a) : (b))
#endif

#ifdef _MSC_VER
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "kernel32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "wbemuuid.lib")
#endif
#include <wbemidl.h>

#define COL_BG       RGB(0x16,0x17,0x1D)
#define COL_PANEL    RGB(0x1E,0x20,0x26)
#define COL_TEXT     RGB(0xF8,0xF8,0xF8)
#define COL_MUTED    RGB(0x8F,0x96,0xA3)
#define COL_ACCENT   RGB(0x00,0x74,0xE0)
#define COL_ACCENT_H RGB(0x44,0xA4,0xFC)
#define COL_ACCENT_HV RGB(0x1F,0x8A,0xF0)
#define COL_GREEN    RGB(0x35,0xC4,0x7A)
#define COL_ORANGE   RGB(0xE8,0x94,0x3A)
#define COL_GRAY     RGB(0x5C,0x64,0x70)
#define COL_GOLD     RGB(0xFF,0xD7,0x00)
#define APP_VER  L"v1.21.0"
#define APP_AUTH L"Adavak"

#define IDC_BNET_DOT   1001
#define IDC_BNET_LBL   1002
#define IDC_START_BTN  1003
#define IDC_STATUS_DOT 1004
#define IDC_STATUS_LBL 1005
#define IDC_CHAOS      1006
#define IDC_HINT_LBL   1007
#define IDC_TOP_LBL    1008
#define IDM_CHAOS_RANDOM 2000
#define IDM_LAUNCH_BASE  2001   // + g_metaClients 下标

#define WM_TRAYICON  (WM_APP + 1)
#define WM_PATCH_DONE (WM_APP + 2)
#define WM_APP_LOG   (WM_APP + 3)

static HWND g_hwnd, g_hwndLog;
static HWND g_btnStart, g_lblStatus, g_dotStatus, g_lblBnet, g_dotBnet, g_chkChaos, g_lblHint;
static HFONT g_fontUI, g_fontTitle, g_fontSmall, g_fontMono;
static HBRUSH g_brBG, g_brPanel;
static NOTIFYICONDATAW g_nid;
static volatile BOOL g_gameRunning = FALSE;
static volatile BOOL g_retailRunning = FALSE;
static volatile BOOL g_retailAny = FALSE;   // 有正式服进程（不管 textLocale）
static volatile BOOL g_otherClient = FALSE; // 有经典系客户端在运行（是否已适配看 g_otherReady）
static volatile BOOL g_otherReady = FALSE;  // 运行中的经典系客户端已在 ini 配置偏移
static volatile int g_otherKind = 0;        // g_otherReady 对应的 ClientKind
static volatile BOOL g_localeDone = FALSE;  // 正式服载入界面的运行时表已修正
static volatile BOOL g_localeExpired = FALSE; // 已过处理窗口仍未见到运行时表
static volatile int g_lastValue = 11;
static COLORREF g_hintColor = COL_ORANGE;
static volatile BOOL g_logOpen = FALSE;
static CRITICAL_SECTION g_logCS;
static wchar_t g_logBuf[64][160];
static int g_logCount = 0;
static int g_logHead = 0;
static int g_logStart = 0;
static BOOL g_thrRunning = TRUE;
static volatile BOOL g_chaosOn = FALSE;
static volatile int g_chaosFixed = 0;       // 0 = random, 1..12 = fixed version
static CRITICAL_SECTION g_patchCS;
static CRITICAL_SECTION g_pinCS;
static struct { ULONGLONG time; int fixed; BOOL chaos; } g_history[64];
static int g_historyN = 0;

static void RecordMode(void) {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    ULONGLONG t = ((ULONGLONG)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    EnterCriticalSection(&g_patchCS);
    if (g_historyN >= 64) {
        memmove(g_history, g_history + 1, sizeof(g_history[0]) * 63);
        g_historyN = 63;
    }
    g_history[g_historyN].time = t;
    g_history[g_historyN].fixed = g_chaosFixed;
    g_history[g_historyN].chaos = g_chaosOn;
    g_historyN++;
    LeaveCriticalSection(&g_patchCS);
}

static BOOL ChaosChecked(void) {
    return g_chaosOn;
}
static int TargetForMode(void) {
    if (!ChaosChecked()) return 11;
    if (g_chaosFixed >= 1 && g_chaosFixed <= 12) return g_chaosFixed - 1;
    return rand() % 12;
}
static int TargetForProcess(ULONGLONG startTime) {
    for (int i = g_historyN - 1; i >= 0; i--) {
        if (g_history[i].time <= startTime) {
            if (!g_history[i].chaos) return 11;
            if (g_history[i].fixed >= 1 && g_history[i].fixed <= 12) return g_history[i].fixed - 1;
            return rand() % 12;
        }
    }
    return TargetForMode();
}

// 12.1.7 Locale common_data signatures.
static const unsigned char RAW_CDE[24] = {
    0x06,0,0,0, 0x06,0,0,0, 0x09,0,0,0, 0x01,0,0,0,
    0x10,0,0,0, 0x01,0,0,0
};
static const unsigned char PAIR_65[8] = { 0x06,0,0,0, 0x05,0,0,0 };
static const unsigned char PAIR_84[8] = { 0x08,0,0,0, 0x04,0,0,0 };
static const unsigned char SENTINEL[4] = { 0xFE,0xFF,0xFF,0xFF };

static int ContainsBytes(const unsigned char *hay, SIZE_T haylen, const unsigned char *needle, SIZE_T nlen) {
    if (nlen == 0 || haylen < nlen) return 0;
    for (SIZE_T i = 0; i + nlen <= haylen; i++) {
        if (memcmp(hay + i, needle, nlen) == 0) return 1;
    }
    return 0;
}

#define MAX_PROC 16
// 补丁窗口：进程启动后 2 分钟内才有意义（启动注册 + 登录重新注册 + 运行时表出现）。
// 窗口结束后完全放手，不再写、不再校验、不再扫描，只保留新进程监视。
#define PATCH_ACTIVE_MS 120000
// 启动窗口内持续压 region：注册代码按 region==5 判断，压任何非 5 都会写 0；
// 这里压 0（无效值），不压 4——4 会被游戏早期初始化缓存，随后经 Battle.net
// web credentials 上报成 TW，触发战网把客户端切成非国服构建。
static struct { DWORD pid; ULONGLONG startTime; int target; ULONGLONG lastScan; BOOL parsedDone; BOOL quiet; SIZE_T rec[48]; unsigned char recsz[48]; int nrec;
                SIZE_T wrec[48]; unsigned char wrecsz[48]; int wrecn;
                SIZE_T seen[2048]; int seenN; ULONGLONG fastAt; } g_targets[MAX_PROC];
static struct { DWORD pid; int target; ULONGLONG time; } g_pending[MAX_PROC];
static int g_pendingN = 0;
static int g_targetCount = 0;
static DWORD g_done[MAX_PROC];
static struct { DWORD pid; ULONGLONG start; ULONGLONG added; } g_pinPids[MAX_PROC];
static int g_pinN = 0;
static int g_doneN = 0;

static wchar_t g_keyBuf[16];
static int g_keyBufLen = 0;
static wchar_t g_wordBuf[32];
static int g_wordBufLen = 0;

static void LogMsg(const wchar_t *fmt, ...) {
    wchar_t line[160];
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf(line, 159, fmt, ap);
    va_end(ap);
    EnterCriticalSection(&g_logCS);
    wchar_t ts[16];
    SYSTEMTIME st; GetLocalTime(&st);
    swprintf(ts, 16, L"[%02d:%02d:%02d] ", st.wHour, st.wMinute, st.wSecond);
    swprintf(g_logBuf[g_logHead], 160, L"%ls%ls", ts, line);
    g_logHead = (g_logHead + 1) % 64;
    if (g_logCount < 64) g_logCount++;
    else g_logStart = (g_logStart + 1) % 64;
    LeaveCriticalSection(&g_logCS);
    if (g_logOpen && g_hwndLog) PostMessageW(g_hwndLog, WM_APP_LOG, 0, 0);
}

static BOOL IsWowName(const wchar_t *n) {
    return _wcsicmp(n, L"wow.exe") == 0 || _wcsicmp(n, L"wow") == 0 ||
           _wcsicmp(n, L"wowclassic.exe") == 0 || _wcsicmp(n, L"wowclassic") == 0;
}
static BOOL IsBnetName(const wchar_t *n) {
    return _wcsicmp(n, L"battle.net.exe") == 0 || _wcsicmp(n, L"battle.net") == 0 ||
           _wcsicmp(n, L"battle.net launcher.exe") == 0 || _wcsicmp(n, L"battle.net launcher") == 0;
}

// 客户端类型：按安装目录名区分。经典系（经典旧世/周年服/时光服/怀旧服）
// 的进程是 WowClassic.exe，正式服与无限服是 Wow.exe。
typedef enum { CK_RETAIL, CK_FOREVER, CK_CLASSIC_ERA, CK_ANNIVERSARY, CK_CLASSIC_TITAN, CK_CLASSIC, CK_NONE } ClientKind;
// 反和谐状态（按客户端类型）：0=未知/处理中 1=已生效 2=未配置 3=非国服 4=签名不符 5=窗口已过
static volatile LONG g_kindAnti[8];
static void AntiSetKind(ClientKind k, LONG st) { if ((int)k >= 0 && (int)k < 8) g_kindAnti[k] = st; }
// 大小写不敏感的子串查找：安装目录可能是 _Retail_、_Classic_Era_ 等
// 大小写变体（Windows 路径本身不区分大小写），不能按原样 wcsstr。
static BOOL ContainsNoCase(const wchar_t *hay, const wchar_t *needle) {
    size_t n = wcslen(needle);
    if (!n) return TRUE;
    for (const wchar_t *p = hay; *p; p++)
        if (_wcsnicmp(p, needle, n) == 0) return TRUE;
    return FALSE;
}
static ClientKind KindFromPath(const wchar_t *path) {
    if (!path || !path[0]) return CK_RETAIL;  // 拿不到路径时保持原行为（按正式服）
    if (ContainsNoCase(path, L"_forever_")) return CK_FOREVER;
    if (ContainsNoCase(path, L"_classic_era")) return CK_CLASSIC_ERA;
    if (ContainsNoCase(path, L"_anniversary_")) return CK_ANNIVERSARY;
    if (ContainsNoCase(path, L"_classic_titan_")) return CK_CLASSIC_TITAN;  // 时光服（泰坦重铸）
    if (ContainsNoCase(path, L"_classic_")) return CK_CLASSIC;              // 熊猫人等怀旧服
    if (ContainsNoCase(path, L"_retail_")) return CK_RETAIL;
    return CK_NONE;
}
typedef struct {
    ClientKind kind;
    const wchar_t *dir;      // 安装目录名
    const wchar_t *exe;      // 可执行文件名
    const wchar_t *label;    // 界面/日志名
    const wchar_t *product;  // 战网产品 ID（agent/catalog 用）
    const wchar_t *bnLaunch; // 战网 --exec="launch X" 的启动名（已实测的才填）
    BOOL always;             // 启动菜单里始终显示（已适配）
} ClientMeta;
static const ClientMeta g_metaClients[] = {
    { CK_RETAIL,        L"_retail_",        L"Wow.exe",        L"正式服",     L"wow",               L"WoW",  TRUE },
    { CK_FOREVER,       L"_forever_",       L"Wow.exe",        L"无限服",     L"wowf",              L"WoWF", TRUE },
    // 经典系共用战网启动名 WoWC，具体启动哪个经典版本由战网启动器里当前
    // 选择的版本决定；战网不可用时回退直接拉起对应 exe。
    { CK_CLASSIC_TITAN, L"_classic_titan_", L"WowClassic.exe", L"时光服",     L"wow_classic_titan", L"WoWC", FALSE },
    { CK_CLASSIC,       L"_classic_",       L"WowClassic.exe", L"熊猫人怀旧", L"wow_classic",       L"WoWC", FALSE },
    { CK_ANNIVERSARY,   L"_anniversary_",   L"WowClassic.exe", L"周年服",     L"wow_anniversary",   L"WoWC", FALSE },
    { CK_CLASSIC_ERA,   L"_classic_era_",   L"WowClassic.exe", L"经典旧世",   L"wow_classic_era",   L"WoWC", FALSE },
};
static const ClientMeta *MetaForKind(ClientKind k) {
    for (int i = 0; i < (int)(sizeof(g_metaClients) / sizeof(g_metaClients[0])); i++)
        if (g_metaClients[i].kind == k) return &g_metaClients[i];
    return NULL;
}
// 经典系（WoWC 家族）：战网 --exec 的 WoWC 只是切到经典家族，不直接启动
// 具体版本，必须由用户在战网启动器里选版本后点「进入游戏」。
static BOOL IsClassicFamily(ClientKind k) {
    return k == CK_CLASSIC_TITAN || k == CK_CLASSIC || k == CK_ANNIVERSARY || k == CK_CLASSIC_ERA;
}

// 快速进程枚举：NtQuerySystemInformation(SystemProcessInformation) 单次系统调用，
// 比 Toolhelp 快一个数量级，适合 100ms 级轮询。布局只取到 UniqueProcessId（x64）。
typedef struct { USHORT Length, MaximumLength; PWSTR Buffer; } UNI_STR;
typedef struct {
    ULONG NextEntryOffset;
    ULONG NumberOfThreads;
    LARGE_INTEGER WorkingSetPrivateSize;
    ULONG HardFaultCount;
    ULONG NumberOfThreadsHighWatermark;
    ULONGLONG CycleTime;
    LARGE_INTEGER CreateTime;
    LARGE_INTEGER UserTime;
    LARGE_INTEGER KernelTime;
    UNI_STR ImageName;
    LONG BasePriority;
    HANDLE UniqueProcessId;
} SPI_HEAD;

static int FindProcessesFast(BOOL (*match)(const wchar_t*), DWORD *pids, int max) {
#ifdef _WIN64
    typedef LONG (WINAPI *NtQSI)(ULONG, PVOID, ULONG, PULONG);
    static NtQSI qsi = NULL;
    static BOOL tried = FALSE;
    if (!tried) {
        tried = TRUE;
        qsi = (NtQSI)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation");
    }
    if (!qsi) return -1;
    ULONG size = 2 << 20;
    BYTE *buf = NULL;
    for (int tries = 0; tries < 8; tries++) {
        buf = malloc(size);
        if (!buf) return -1;
        ULONG ret = 0;
        LONG st = qsi(5, buf, size, &ret);  // SystemProcessInformation
        if (st == 0) break;
        free(buf);
        buf = NULL;
        if ((ULONG)st != 0xC0000004UL) return -1;  // STATUS_INFO_LENGTH_MISMATCH 之外不重试
        size = ret + 0x10000;
    }
    if (!buf) return -1;
    int n = 0;
    BYTE *p = buf;
    for (;;) {
        SPI_HEAD *spi = (SPI_HEAD*)p;
        if (spi->ImageName.Buffer && spi->ImageName.Length >= 2) {
            wchar_t name[64];
            int len = spi->ImageName.Length / (int)sizeof(wchar_t);
            if (len > 63) len = 63;
            memcpy(name, spi->ImageName.Buffer, len * sizeof(wchar_t));
            name[len] = 0;
            if (match(name) && n < max) pids[n++] = (DWORD)(ULONG_PTR)spi->UniqueProcessId;
        }
        if (!spi->NextEntryOffset) break;
        p += spi->NextEntryOffset;
    }
    free(buf);
    return n;
#else
    return -1;
#endif
}

static int FindProcesses(BOOL (*match)(const wchar_t*), DWORD *pids, int max) {
    int fast = FindProcessesFast(match, pids, max);
    if (fast >= 0) return fast;
    // 兜底：Toolhelp 快照
    int n = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe;
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (match(pe.szExeFile) && n < max) pids[n++] = pe.th32ProcessID;
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return n;
}

// 轻量新进程检测：EnumProcesses 只返回 pid 数组（微秒级），只对首次出现的 pid
// 查询进程名。用于 100ms 级监视 Wow 启动，开销远低于每次枚举全部进程名。
static int GetProcessPath(DWORD pid, wchar_t *buf, int cap);
static BOOL GetProcBaseName(DWORD pid, wchar_t *out, int cap) {
    wchar_t path[1024];
    if (!GetProcessPath(pid, path, 1024)) return FALSE;
    const wchar_t *base = wcsrchr(path, L'\\');
    base = base ? base + 1 : path;
    wcsncpy(out, base, cap - 1);
    out[cap - 1] = 0;
    return TRUE;
}
#define SEEN_PIDS_MAX 1024
static DWORD g_seenPids[SEEN_PIDS_MAX];
static int g_seenN = 0;
static int FindNewWowPids(DWORD *out, int max) {
    typedef BOOL (WINAPI *EnumProcFn)(DWORD*, DWORD, DWORD*);
    static EnumProcFn enumProc = NULL;
    static BOOL tried = FALSE;
    if (!tried) {
        tried = TRUE;
        enumProc = (EnumProcFn)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "K32EnumProcesses");
    }
    if (!enumProc) return -1;
    DWORD pids[SEEN_PIDS_MAX];
    DWORD needed = 0;
    if (!enumProc(pids, sizeof(pids), &needed)) return -1;
    int np = needed / sizeof(DWORD);
    if (np > SEEN_PIDS_MAX) np = SEEN_PIDS_MAX;
    DWORD cur[SEEN_PIDS_MAX];
    int nc = 0, nout = 0;
    for (int i = 0; i < np; i++) {
        BOOL known = FALSE;
        for (int j = 0; j < g_seenN; j++) if (g_seenPids[j] == pids[i]) { known = TRUE; break; }
        if (!known) {
            wchar_t name[64];
            if (GetProcBaseName(pids[i], name, 64) && IsWowName(name) && nout < max)
                out[nout++] = pids[i];
        }
        if (nc < SEEN_PIDS_MAX) cur[nc++] = pids[i];
    }
    memcpy(g_seenPids, cur, nc * sizeof(DWORD));
    g_seenN = nc;
    return nout;
}

static ULONGLONG GetProcStartTime(DWORD pid) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return 0;
    FILETIME ct, et, kt, ut;
    ULONGLONG t = 0;
    if (GetProcessTimes(h, &ct, &et, &kt, &ut))
        t = ((ULONGLONG)ct.dwHighDateTime << 32) | ct.dwLowDateTime;
    CloseHandle(h);
    return t;
}

static BOOL BattleNetRunning(void) {
    DWORD pids[16];
    return FindProcesses(IsBnetName, pids, 16) > 0;
}

static int GetProcessPath(DWORD pid, wchar_t *buf, int cap) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return 0;
    DWORD sz = cap;
    BOOL ok = QueryFullProcessImageNameW(h, 0, buf, &sz);
    CloseHandle(h);
    return ok ? (int)sz : 0;
}

static wchar_t g_wowPath[1024] = L"";
static wchar_t g_wowPathForever[1024] = L"";
static ClientKind g_launchTarget = CK_RETAIL;  // 启动菜单当前选中的客户端

static BOOL TryWowUnder(const wchar_t *dir, const wchar_t *product, const wchar_t *exe, wchar_t *out) {
    wchar_t cand[1200];
    swprintf(cand, 1200, L"%ls\\%ls\\%ls", dir, product, exe);
    if (GetFileAttributesW(cand) != INVALID_FILE_ATTRIBUTES) {
        wcscpy(out, cand);
        return TRUE;
    }
    return FALSE;
}

static BOOL ScanInstalledKeysFor(HKEY root, const wchar_t *sub, const wchar_t *product, const wchar_t *exe, wchar_t *out) {
    HKEY k;
    if (RegOpenKeyExW(root, sub, 0, KEY_READ | KEY_ENUMERATE_SUB_KEYS, &k) != ERROR_SUCCESS) return FALSE;
    wchar_t name[256];
    DWORD idx = 0;
    for (;;) {
        DWORD sz = 256;
        if (RegEnumKeyExW(k, idx++, name, &sz, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) break;
        HKEY sk;
        if (RegOpenKeyExW(k, name, 0, KEY_READ, &sk) != ERROR_SUCCESS) continue;
        wchar_t inst[1024] = L"";
        DWORD isz = sizeof(inst);
        if (RegQueryValueExW(sk, L"InstallLocation", NULL, NULL, (BYTE*)inst, &isz) == ERROR_SUCCESS && inst[0]) {
            if (TryWowUnder(inst, product, exe, out)) { RegCloseKey(sk); RegCloseKey(k); return TRUE; }
        }
        isz = sizeof(inst);
        if (RegQueryValueExW(sk, L"InstallPath", NULL, NULL, (BYTE*)inst, &isz) == ERROR_SUCCESS && inst[0]) {
            if (TryWowUnder(inst, product, exe, out)) { RegCloseKey(sk); RegCloseKey(k); return TRUE; }
        }
        RegCloseKey(sk);
    }
    RegCloseKey(k);
    return FALSE;
}

static BOOL ScanSiblingsFor(const wchar_t *knownWowPath, const wchar_t *product, const wchar_t *exe, wchar_t *out) {
    wchar_t dir[1024];
    wcscpy(dir, knownWowPath);
    wchar_t *s = wcsrchr(dir, L'\\'); if (!s) return FALSE; *s = 0;
    s = wcsrchr(dir, L'\\'); if (!s) return FALSE; *s = 0;
    s = wcsrchr(dir, L'\\'); if (!s) return FALSE; *s = 0;
    wchar_t pat[1300];
    swprintf(pat, 1300, L"%ls\\*", dir);
    WIN32_FIND_DATAW fd;
    HANDLE hf = FindFirstFileW(pat, &fd);
    if (hf == INVALID_HANDLE_VALUE) return FALSE;
    BOOL found = FALSE;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            wchar_t sub[1400];
            swprintf(sub, 1400, L"%ls\\%ls", dir, fd.cFileName);
            if (TryWowUnder(sub, product, exe, out)) { found = TRUE; break; }
        }
    } while (FindNextFileW(hf, &fd));
    FindClose(hf);
    return found;
}

static void DetectWowPath(void) {
    g_wowPath[0] = 0;
    DWORD pids[16];
    int n = FindProcesses(IsWowName, pids, 16);
    for (int i = 0; i < n; i++) {
        wchar_t buf[1024];
        if (GetProcessPath(pids[i], buf, 1024) && KindFromPath(buf) == CK_RETAIL && GetFileAttributesW(buf) != INVALID_FILE_ATTRIBUTES) {
            wcscpy(g_wowPath, buf);
            return;
        }
    }
    if (ScanInstalledKeysFor(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall", L"_retail_", L"Wow.exe", g_wowPath) ||
        ScanInstalledKeysFor(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall", L"_retail_", L"Wow.exe", g_wowPath) ||
        ScanInstalledKeysFor(HKEY_CURRENT_USER, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall", L"_retail_", L"Wow.exe", g_wowPath) ||
        ScanInstalledKeysFor(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Blizzard Entertainment", L"_retail_", L"Wow.exe", g_wowPath) ||
        ScanInstalledKeysFor(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Blizzard Entertainment", L"_retail_", L"Wow.exe", g_wowPath)) {
        return;
    }
    if (g_wowPathForever[0]) ScanSiblingsFor(g_wowPathForever, L"_retail_", L"Wow.exe", g_wowPath);
}

static void DetectWowPathForever(void) {
    g_wowPathForever[0] = 0;
    DWORD pids[16];
    int n = FindProcesses(IsWowName, pids, 16);
    for (int i = 0; i < n; i++) {
        wchar_t buf[1024];
        if (GetProcessPath(pids[i], buf, 1024) && KindFromPath(buf) == CK_FOREVER && GetFileAttributesW(buf) != INVALID_FILE_ATTRIBUTES) {
            wcscpy(g_wowPathForever, buf);
            return;
        }
    }
    if (ScanInstalledKeysFor(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall", L"_forever_", L"Wow.exe", g_wowPathForever) ||
        ScanInstalledKeysFor(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall", L"_forever_", L"Wow.exe", g_wowPathForever) ||
        ScanInstalledKeysFor(HKEY_CURRENT_USER, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall", L"_forever_", L"Wow.exe", g_wowPathForever) ||
        ScanInstalledKeysFor(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Blizzard Entertainment", L"_forever_", L"Wow.exe", g_wowPathForever) ||
        ScanInstalledKeysFor(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Blizzard Entertainment", L"_forever_", L"Wow.exe", g_wowPathForever)) {
        return;
    }
    DetectWowPath();
    if (g_wowPath[0]) ScanSiblingsFor(g_wowPath, L"_forever_", L"Wow.exe", g_wowPathForever);
}

// 通用客户端路径检测（经典旧世/周年服/时光服/怀旧服）：运行中进程 → 注册表 → 同级安装目录
static BOOL DetectClientPath(ClientKind kind, wchar_t *out, int cap) {
    const ClientMeta *cm = MetaForKind(kind);
    out[0] = 0;
    if (!cm) return FALSE;
    DWORD pids[16];
    int n = FindProcesses(IsWowName, pids, 16);
    for (int i = 0; i < n; i++) {
        wchar_t buf[1024];
        if (GetProcessPath(pids[i], buf, 1024) && KindFromPath(buf) == kind && GetFileAttributesW(buf) != INVALID_FILE_ATTRIBUTES) {
            wcsncpy(out, buf, cap - 1); out[cap - 1] = 0;
            return TRUE;
        }
    }
    if (ScanInstalledKeysFor(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall", cm->dir, cm->exe, out) ||
        ScanInstalledKeysFor(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall", cm->dir, cm->exe, out) ||
        ScanInstalledKeysFor(HKEY_CURRENT_USER, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall", cm->dir, cm->exe, out) ||
        ScanInstalledKeysFor(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Blizzard Entertainment", cm->dir, cm->exe, out) ||
        ScanInstalledKeysFor(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Blizzard Entertainment", cm->dir, cm->exe, out)) {
        return TRUE;
    }
    wchar_t base[1024] = L"";
    DetectWowPath();
    if (g_wowPath[0]) wcscpy(base, g_wowPath);
    if (!base[0]) {
        DetectWowPathForever();
        if (g_wowPathForever[0]) wcscpy(base, g_wowPathForever);
    }
    return base[0] && ScanSiblingsFor(base, cm->dir, cm->exe, out);
}

static void PinLog(const char *fmt, ...);
static void RecAddr(SIZE_T *rec, unsigned char *recsz, int *nrec, int cap, SIZE_T addr, unsigned char sz) {
    for (int k = 0; k < *nrec; k++) if (rec[k] == addr) return;
    if (*nrec < cap) { rec[*nrec] = addr; recsz[*nrec] = sz; (*nrec)++; }
}
static int ScanRegion(HANDLE h, unsigned char *buf, SIZE_T size, SIZE_T baseAddr, int target, SIZE_T limit,
                      SIZE_T *rec, unsigned char *recsz, int *nrec, int reccap,
                      int *rawSeen, int *parsedSeen, int *parsedWritten) {
    int patched = 0;
    SIZE_T end = (limit < size) ? limit : size;
    // 用 memchr 预筛首字节再逐个核对，避免逐字节多分支比较：整内存扫描快一个
    // 数量级，运行时解析表出现后几百毫秒内就能改到（载入界面的关键时序）。
    // 只认 12.1.7 的 t2/t3 严格签名；旧的 5 字节记录匹配太宽松，在 12.1.7
    // 的堆上会误中随机数据写坏内存（实测导致 ACCESS_VIOLATION），已废弃。
    for (SIZE_T i = 0; i < end; ) {
        unsigned char *p = memchr(buf + i, 0x06, end - i);
        if (!p) break;
        SIZE_T j = (SIZE_T)(p - buf);
        if (j + 24 <= size && buf[j+1] == 0 && buf[j+2] == 0 && buf[j+3] == 0) {
            // 12.1.7+: the zhCN Locale row is 8 bytes = 4-byte Name_lang + packed
            // ID | WowLocale<<6 | FontFileDataID<<10. ClientDisplayExpansion moved
            // out of the row into the DB2 common_data map (ID 6 -> 6, Legion).
            // Patch the raw common_data copy first (harmless; the client may keep
            // several copies), then the parsed runtime map.
            if (memcmp(buf + j + 8, RAW_CDE + 8, 16) == 0) {
                if (rawSeen) (*rawSeen)++;
                unsigned int want = (unsigned int)target;
                unsigned int cur = 0;
                memcpy(&cur, buf + j + 4, 4);
                if (cur != want) {
                    SIZE_T written = 0;
                    if (WriteProcessMemory(h, (BYTE*)(baseAddr + j + 4), &want, 4, &written) && written == 4) {
                        patched++;
                        RecAddr(rec, recsz, nrec, reccap, baseAddr + j + 4, 4);
                        MEMORY_BASIC_INFORMATION vm;
                        unsigned long long rb = 0, rs = 0;
                        if (VirtualQueryEx(h, (BYTE*)(baseAddr + j + 4), &vm, sizeof(vm))) {
                            rb = (unsigned long long)(SIZE_T)vm.BaseAddress;
                            rs = (unsigned long long)vm.RegionSize;
                        }
                        PinLog("loc write t2 addr=%llx old=%u new=%u rbase=%llx rsize=%llx", (unsigned long long)(baseAddr + j + 4), cur, want, rb, rs);
                    }
                }
            }
            // Parsed common_data map entry for record 6: key (6, any) followed by
            // the 0xFFFFFFFE sentinel; the Locale Cfg pairs (6,5) and (8,4) are
            // nearby. The value can be any expansion (chaos mode), so match the key
            // only. Patch the value, leaving the row ID and WowLocale untouched.
            if (j + 12 <= size && memcmp(buf + j + 8, SENTINEL, 4) == 0) {
                SIZE_T lo = j > 0x100 ? j - 0x100 : 0;
                SIZE_T hi = j + 0x100; if (hi > size) hi = size;
                if (ContainsBytes(buf + lo, hi - lo, PAIR_65, 8) &&
                    ContainsBytes(buf + lo, hi - lo, PAIR_84, 8)) {
                    if (parsedSeen) (*parsedSeen)++;
                    unsigned int want = (unsigned int)target;
                    unsigned int cur = 0;
                    memcpy(&cur, buf + j + 4, 4);
                    if (cur != want) {
                        SIZE_T written = 0;
                        if (WriteProcessMemory(h, (BYTE*)(baseAddr + j + 4), &want, 4, &written) && written == 4) {
                            patched++;
                            if (parsedWritten) (*parsedWritten)++;
                            RecAddr(rec, recsz, nrec, reccap, baseAddr + j + 4, 4);
                            MEMORY_BASIC_INFORMATION vm;
                            unsigned long long rb = 0, rs = 0;
                            if (VirtualQueryEx(h, (BYTE*)(baseAddr + j + 4), &vm, sizeof(vm))) {
                                rb = (unsigned long long)(SIZE_T)vm.BaseAddress;
                                rs = (unsigned long long)vm.RegionSize;
                            }
                            PinLog("loc write t3 addr=%llx old=%u new=%u rbase=%llx rsize=%llx", (unsigned long long)(baseAddr + j + 4), cur, want, rb, rs);
                        }
                    }
                }
            }
        }
        i = j + 1;
    }
    return patched;
}

typedef struct { HANDLE h; unsigned char *base; SIZE_T size; int target; int result; SIZE_T rec[48]; unsigned char recsz[48]; int nrec; int rawSeen, parsedSeen, parsedWritten; } ScanJob;
static DWORD WINAPI ScanWorker(LPVOID p) {
    ScanJob *job = (ScanJob*)p;
    job->result = 0;
    job->nrec = 0;
    job->rawSeen = 0;
    job->parsedSeen = 0;
    job->parsedWritten = 0;
    SIZE_T maxChunk = min(4*1024*1024 + 0x220, job->size);
    unsigned char *buf = malloc(maxChunk);
    if (!buf) return 0;
    for (SIZE_T off = 0; off < job->size; off += 4*1024*1024) {
        SIZE_T chunk = min(4*1024*1024, job->size - off);
        SIZE_T want = min(chunk + 0x220, job->size - off);
        SIZE_T read = 0;
        if (ReadProcessMemory(job->h, job->base + off, buf, want, &read) && read > 0)
            job->result += ScanRegion(job->h, buf, read, (SIZE_T)(job->base + off), job->target, chunk, job->rec, job->recsz, &job->nrec, 48, &job->rawSeen, &job->parsedSeen, &job->parsedWritten);
    }
    free(buf);
    return 0;
}
static int PatchPid(DWORD pid, int target, SIZE_T *outRec, unsigned char *outRecsz, int *outN, int *outRawSeen, int *outParsedSeen, int *outParsedWritten) {
    *outN = 0;
    *outRawSeen = 0;
    *outParsedSeen = 0;
    *outParsedWritten = 0;
    HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION, FALSE, pid);
    if (!h) return 0;
    int cap = 256;
    ScanJob *jobs = malloc(sizeof(ScanJob) * cap);
    if (!jobs) { CloseHandle(h); return 0; }
    int nj = 0;
    unsigned char *addr = NULL;
    MEMORY_BASIC_INFORMATION mbi;
    while (VirtualQueryEx(h, addr, &mbi, sizeof(mbi))) {
        SIZE_T base = (SIZE_T)mbi.BaseAddress;
        SIZE_T size = mbi.RegionSize;
        addr = (unsigned char*)(base + size);
        if (mbi.State != MEM_COMMIT) continue;
        // 私有可写页 + 映射文件的可写时复制页（DB2 源数据可能在这里；写 COW
        // 页只会产生进程内副本，不会改磁盘文件）。其余类型一律跳过。
        if (mbi.Type == MEM_PRIVATE) {
            if (!(mbi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE | PAGE_WRITECOPY))) continue;
        } else if (mbi.Type == MEM_MAPPED) {
            if (!(mbi.Protect & (PAGE_WRITECOPY | PAGE_EXECUTE_WRITECOPY))) continue;
        } else {
            continue;
        }
        if (nj == cap) {
            cap *= 2;
            ScanJob *njobs = realloc(jobs, sizeof(ScanJob) * cap);
            if (!njobs) break;
            jobs = njobs;
        }
        jobs[nj].h = h;
        jobs[nj].base = (unsigned char*)base;
        jobs[nj].size = size;
        jobs[nj].target = target;
        jobs[nj].result = 0;
        nj++;
    }
    int total = 0;
    const int NT = 8;
    for (int i = 0; i < nj; i += NT) {
        HANDLE th[NT];
        int nt = 0;
        for (int t = 0; t < NT && i + t < nj; t++)
            th[nt++] = CreateThread(NULL, 0, ScanWorker, &jobs[i + t], 0, NULL);
        WaitForMultipleObjects(nt, th, TRUE, INFINITE);
        for (int t = 0; t < nt; t++) { CloseHandle(th[t]); total += jobs[i + t].result; }
    }
    for (int j = 0; j < nj; j++) {
        *outRawSeen += jobs[j].rawSeen;
        *outParsedSeen += jobs[j].parsedSeen;
        *outParsedWritten += jobs[j].parsedWritten;
        for (int k = 0; k < jobs[j].nrec; k++)
            RecAddr(outRec, outRecsz, outN, 48, jobs[j].rec[k], jobs[j].recsz[k]);
    }
    free(jobs);
    CloseHandle(h);
    return total;
}

// 全量扫描实测可达 25 秒（跨进程读内存受换页限制），放在后台线程跑，避免
// 堵住 100ms 的新区域快扫。同一时间只允许一个全量扫描。
typedef struct { DWORD pid; int target; } FullScanJob;
static volatile LONG g_fullScanBusy = 0;
static DWORD WINAPI FullScanThread(LPVOID p) {
    FullScanJob *j = (FullScanJob*)p;
    SIZE_T rec[48]; unsigned char recsz[48];
    int nrec = 0, rawSeen = 0, parsedSeen = 0, parsedWritten = 0;
    ULONGLONG t0 = GetTickCount64();
    int c = PatchPid(j->pid, j->target, rec, recsz, &nrec, &rawSeen, &parsedSeen, &parsedWritten);
    ULONGLONG dur = GetTickCount64() - t0;
    if (dur >= 500)
        PinLog("scan slow pid=%lu ms=%llu", (unsigned long)j->pid, (unsigned long long)dur);
    EnterCriticalSection(&g_patchCS);
    for (int i = 0; i < g_targetCount; i++) {
        if (g_targets[i].pid == j->pid && g_targets[i].target == j->target) {
            for (int k = 0; k < nrec; k++)
                RecAddr(g_targets[i].wrec, g_targets[i].wrecsz, &g_targets[i].wrecn, 48, rec[k], recsz[k]);
            if (parsedWritten > 0) g_targets[i].parsedDone = TRUE;
            if (c > 0) {
                LogMsg(L"pid %lu: 已修改 %d 处 → 值 %d", (unsigned long)j->pid, c, j->target);
                PinLog("locale patch pid=%lu count=%d target=%d", (unsigned long)j->pid, c, j->target);
            }
            break;
        }
    }
    LeaveCriticalSection(&g_patchCS);
    InterlockedExchange(&g_fullScanBusy, 0);
    free(j);
    return 0;
}

// 只扫自上次枚举以来新提交的私有可写区域。多开时客户端解析 DB2 会新分配
// 内存，解析表出现后毫秒级就能改到；全量扫描（背景线程）只作兜底。
// ti 是 g_targets 下标；返回本次写入次数。
static int ScanNewRegions(int ti) {
    DWORD pid = g_targets[ti].pid;
    int target = g_targets[ti].target;
    HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION, FALSE, pid);
    if (!h) return 0;
    BYTE *buf = malloc(4 * 1024 * 1024 + 0x220);
    if (!buf) { CloseHandle(h); return 0; }
    int patched = 0, rawSeen = 0, parsedSeen = 0, parsedWritten = 0;
    SIZE_T rec[48]; unsigned char recsz[48];
    MEMORY_BASIC_INFORMATION mbi;
    unsigned char *addr = NULL;
    while (VirtualQueryEx(h, addr, &mbi, sizeof(mbi))) {
        SIZE_T base = (SIZE_T)mbi.BaseAddress;
        SIZE_T size = mbi.RegionSize;
        addr = (unsigned char*)(base + size);
        if (mbi.State != MEM_COMMIT) continue;
        if (mbi.Type == MEM_PRIVATE) {
            if (!(mbi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE | PAGE_WRITECOPY))) continue;
        } else if (mbi.Type == MEM_MAPPED) {
            if (!(mbi.Protect & (PAGE_WRITECOPY | PAGE_EXECUTE_WRITECOPY))) continue;
        } else {
            continue;
        }
        BOOL known = FALSE;
        for (int k = 0; k < g_targets[ti].seenN; k++)
            if (g_targets[ti].seen[k] == base) { known = TRUE; break; }
        if (known) continue;
        if (g_targets[ti].seenN < 2048) g_targets[ti].seen[g_targets[ti].seenN++] = base;
        for (SIZE_T off = 0; off < size; off += 4 * 1024 * 1024) {
            SIZE_T chunk = min(4 * 1024 * 1024, size - off);
            SIZE_T want = min(chunk + 0x220, size - off);
            SIZE_T read = 0;
            if (ReadProcessMemory(h, (BYTE*)(base + off), buf, want, &read) && read > 0) {
                int nrec = 0;
                patched += ScanRegion(h, buf, read, base + off, target, chunk, rec, recsz, &nrec, 48,
                                      &rawSeen, &parsedSeen, &parsedWritten);
                for (int k = 0; k < nrec; k++)
                    RecAddr(g_targets[ti].wrec, g_targets[ti].wrecsz, &g_targets[ti].wrecn, 48, rec[k], recsz[k]);
            }
        }
    }
    free(buf);
    CloseHandle(h);
    if (parsedWritten > 0) g_targets[ti].parsedDone = TRUE;
    if (patched > 0) {
        LogMsg(L"pid %lu: 已修改 %d 处 → 值 %d", (unsigned long)pid, patched, target);
        PinLog("locale fast patch pid=%lu count=%d target=%d", (unsigned long)pid, patched, target);
    }
    return patched;
}

// ---- 反和谐: overrideArchive 默认值锁定 ----
// 12.1.7 的注册代码在启动 ~759ms 时按 region==5 把 CVar 默认值写成 1，
// StartupService 初始化立即读走并存入服务对象，之后再改 CVar 无效。
// 代码段受 Warden 保护不可写，只能在该窗口内盲写 .data 里的默认值字节。
// 版本相关偏移。默认值对应当前适配的客户端；exe 同目录的
// "CN-WoW Patcher.ini" 可以覆盖，客户端更新后只改 ini 即可，不必重新编译。
// 偏移全部留空，第一次运行时从正在运行的客户端里自动扫描并写入 ini。
typedef struct { DWORD uncensor_rva, svc_rva, region_rva, sig_rva, svc_value_off; } ClientOffsets;
static ClientOffsets g_offRetail  = { 0, 0, 0, 0, 0 };
static ClientOffsets g_offForever = { 0, 0, 0, 0, 0 };
// 其他国服客户端同样是空配置，扫描后写入 ini；全 0 表示未适配（跳过）
static ClientOffsets g_offClassicEra   = { 0, 0, 0, 0, 0 };  // _classic_era_  永久 60
static ClientOffsets g_offAnniversary  = { 0, 0, 0, 0, 0 };  // _anniversary_  周年服（TBC）
static ClientOffsets g_offClassicTitan = { 0, 0, 0, 0, 0 };  // _classic_titan_ 时光服
static ClientOffsets g_offClassic      = { 0, 0, 0, 0, 0 };  // _classic_      熊猫人怀旧
static BOOL OffReady(const ClientOffsets *o) {
    return o && o->uncensor_rva && o->svc_rva && o->region_rva && o->sig_rva && o->svc_value_off;
}
static const ClientOffsets *OffForKind(ClientKind k) {
    switch (k) {
    case CK_RETAIL: return &g_offRetail;
    case CK_FOREVER: return &g_offForever;
    case CK_CLASSIC_ERA: return &g_offClassicEra;
    case CK_ANNIVERSARY: return &g_offAnniversary;
    case CK_CLASSIC_TITAN: return &g_offClassicTitan;
    case CK_CLASSIC: return &g_offClassic;
    default: return NULL;
    }
}
#define UNCENSOR_WRITE_MS 30000

static BYTE *FindWowModuleBaseFast(DWORD pid) {
    // 快路径：PEB->ImageBaseAddress，直接读主模块基址。
    // Toolhelp 快照会等目标进程的加载器锁，客户端启动时可能阻塞几百毫秒，
    // 导致 pin 线程晚于 StartupService 读取（启动竞速输掉）。
    typedef struct { PVOID Reserved1; PVOID PebBaseAddress; PVOID Reserved2[2]; ULONG_PTR UniqueProcessId; PVOID Reserved3; } PBI;
    typedef LONG (WINAPI *NtQIP)(HANDLE, ULONG, PVOID, ULONG, PULONG);
    static NtQIP fn = NULL;
    if (!fn) fn = (NtQIP)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess");
    if (!fn) return NULL;
    HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid);
    if (!h) return NULL;
    PBI pbi;
    ULONG len = 0;
    BYTE *base = NULL;
    if (fn(h, 0, &pbi, sizeof(pbi), &len) >= 0 && pbi.PebBaseAddress)
        ReadProcessMemory(h, (BYTE*)pbi.PebBaseAddress + 0x10, &base, 8, NULL);
    CloseHandle(h);
    return base;
}

static BYTE *FindWowModuleBase(DWORD pid) {
    BYTE *base = FindWowModuleBaseFast(pid);
    if (base) return base;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snap == INVALID_HANDLE_VALUE) return NULL;
    MODULEENTRY32W me;
    me.dwSize = sizeof(me);
    base = NULL;
    if (Module32FirstW(snap, &me)) {
        do {
            if (_wcsicmp(me.szModule, L"Wow.exe") == 0) { base = me.modBaseAddr; break; }
        } while (Module32NextW(snap, &me));
    }
    CloseHandle(snap);
    return base;
}

static FILE *g_pinLog = NULL;
static void PinLog(const char *fmt, ...) {
    if (!g_pinLog) {
        wchar_t wpath[MAX_PATH]; DWORD n = GetTempPathW(MAX_PATH, wpath);
        wcscat(wpath, L"cnwow_pin.log");
        char path[MAX_PATH * 4];
        WideCharToMultiByte(CP_ACP, 0, wpath, -1, path, sizeof(path), NULL, NULL);
        g_pinLog = fopen(path, "a");
        if (!g_pinLog) return;
    }
    SYSTEMTIME st; GetLocalTime(&st);
    fprintf(g_pinLog, "%02d:%02d:%02d.%03d ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    va_list ap; va_start(ap, fmt); vfprintf(g_pinLog, fmt, ap); va_end(ap);
    char nl = (char)10;
    fputc(nl, g_pinLog); fflush(g_pinLog);
}

// ---- 偏移配置（exe 同目录 CN-WoW Patcher.ini） ----
// 客户端更新后只需改 ini 里的 RVA，不用重新编译。缺失/非法值保留内置默认。
static DWORD IniRva(const wchar_t *ini, const wchar_t *section, const wchar_t *key, DWORD def) {
    wchar_t buf[64] = L"";
    GetPrivateProfileStringW(section, key, L"", buf, 64, ini);
    if (!buf[0]) return def;
    wchar_t *end = NULL;
    unsigned long v = wcstoul(buf, &end, 0);
    while (end && (*end == L' ' || *end == L'\t' || *end == L'\r' || *end == L'\n')) end++;
    // 0 = 明确未配置（placeholder）；1..0xFFFF 视为写错，回退默认
    if (!end || *end || (v != 0 && v < 0x10000UL) || v >= 0x80000000UL) {
        PinLog("ini ignore %ls/%ls=%ls", section, key, buf);
        return def;
    }
    return (DWORD)v;
}

// svc_value_off 是对象内相对偏移，可以很小（如 0x120），不能套用 RVA 的最小值检查。
static DWORD IniU32(const wchar_t *ini, const wchar_t *section, const wchar_t *key, DWORD def) {
    wchar_t buf[64] = L"";
    GetPrivateProfileStringW(section, key, L"", buf, 64, ini);
    if (!buf[0]) return def;
    wchar_t *end = NULL;
    unsigned long v = wcstoul(buf, &end, 0);
    while (end && (*end == L' ' || *end == L'\t' || *end == L'\r' || *end == L'\n')) end++;
    if (!end || *end || v >= 0x80000000UL) {
        PinLog("ini ignore %ls/%ls=%ls", section, key, buf);
        return def;
    }
    return (DWORD)v;
}

static void LoadOffsets(void) {
    wchar_t path[1200];
    DWORD n = GetModuleFileNameW(NULL, path, 1200);
    if (!n || n >= 1200) return;
    wchar_t *slash = wcsrchr(path, L'\\');
    if (!slash) return;
    wcscpy(slash + 1, L"CN-WoW Patcher.ini");
    if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) return;
    g_offRetail.uncensor_rva  = IniRva(path, L"retail",  L"uncensor_rva", 0);
    g_offRetail.svc_rva       = IniRva(path, L"retail",  L"svc_rva",      0);
    g_offRetail.region_rva    = IniRva(path, L"retail",  L"region_rva",   0);
    g_offRetail.sig_rva       = IniRva(path, L"retail",  L"sig_rva",      0);
    g_offRetail.svc_value_off = IniU32(path, L"retail",  L"svc_value_off", 0);
    g_offForever.uncensor_rva  = IniRva(path, L"forever", L"uncensor_rva", 0);
    g_offForever.svc_rva       = IniRva(path, L"forever", L"svc_rva",      0);
    g_offForever.region_rva    = IniRva(path, L"forever", L"region_rva",   0);
    g_offForever.sig_rva       = IniRva(path, L"forever", L"sig_rva",      0);
    g_offForever.svc_value_off = IniU32(path, L"forever", L"svc_value_off", 0);
    g_offClassicEra.uncensor_rva   = IniRva(path, L"classic_era",   L"uncensor_rva", 0);
    g_offClassicEra.svc_rva        = IniRva(path, L"classic_era",   L"svc_rva",      0);
    g_offClassicEra.region_rva     = IniRva(path, L"classic_era",   L"region_rva",   0);
    g_offClassicEra.sig_rva        = IniRva(path, L"classic_era",   L"sig_rva",      0);
    g_offClassicEra.svc_value_off  = IniU32(path, L"classic_era",   L"svc_value_off", 0);
    g_offAnniversary.uncensor_rva  = IniRva(path, L"anniversary",   L"uncensor_rva", 0);
    g_offAnniversary.svc_rva       = IniRva(path, L"anniversary",   L"svc_rva",      0);
    g_offAnniversary.region_rva    = IniRva(path, L"anniversary",   L"region_rva",   0);
    g_offAnniversary.sig_rva       = IniRva(path, L"anniversary",   L"sig_rva",      0);
    g_offAnniversary.svc_value_off = IniU32(path, L"anniversary",   L"svc_value_off", 0);
    g_offClassicTitan.uncensor_rva  = IniRva(path, L"classic_titan", L"uncensor_rva", 0);
    g_offClassicTitan.svc_rva       = IniRva(path, L"classic_titan", L"svc_rva",      0);
    g_offClassicTitan.region_rva    = IniRva(path, L"classic_titan", L"region_rva",   0);
    g_offClassicTitan.sig_rva       = IniRva(path, L"classic_titan", L"sig_rva",      0);
    g_offClassicTitan.svc_value_off = IniU32(path, L"classic_titan", L"svc_value_off", 0);
    g_offClassic.uncensor_rva  = IniRva(path, L"classic", L"uncensor_rva", 0);
    g_offClassic.svc_rva       = IniRva(path, L"classic", L"svc_rva",      0);
    g_offClassic.region_rva    = IniRva(path, L"classic", L"region_rva",   0);
    g_offClassic.sig_rva       = IniRva(path, L"classic", L"sig_rva",      0);
    g_offClassic.svc_value_off = IniU32(path, L"classic", L"svc_value_off", 0);
    PinLog("ini loaded retail(u=0x%lX svc=0x%lX region=0x%lX sig=0x%lX) forever(u=0x%lX svc=0x%lX region=0x%lX sig=0x%lX)",
           (unsigned long)g_offRetail.uncensor_rva, (unsigned long)g_offRetail.svc_rva,
           (unsigned long)g_offRetail.region_rva, (unsigned long)g_offRetail.sig_rva,
           (unsigned long)g_offForever.uncensor_rva, (unsigned long)g_offForever.svc_rva,
           (unsigned long)g_offForever.region_rva, (unsigned long)g_offForever.sig_rva);
    PinLog("ini clients classic_era=%d anniversary=%d classic_titan=%d classic=%d (1=已配置)",
           OffReady(&g_offClassicEra), OffReady(&g_offAnniversary),
           OffReady(&g_offClassicTitan), OffReady(&g_offClassic));
}

// ---- 首次运行自动扫描偏移 ----
// 从正在运行（登录界面 .text 已解密）的客户端里抓 RVA，写回 ini。
// 检测模式与 tools/scan_offsets.py 一致：
//   overrideArchive 字符串 -> LEA ref -> sete bl + store bl
//   region：返回 5 的小 getter（mov eax,[rip]; ret）+ 直接 caller
//   svc_value_off：svc 指针对象里的 overrideArchive 名 + 后面的 1.0/1/1 值字段
typedef struct { DWORD va, size; } PeSection;

static BOOL GetPeSection(HANDLE h, BYTE *base, const char *want, PeSection *out) {
    IMAGE_DOS_HEADER dos;
    if (!ReadProcessMemory(h, base, &dos, sizeof(dos), NULL)) return FALSE;
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew <= 0 || dos.e_lfanew > 0x1000) return FALSE;
    BYTE hdr[4 + 20];
    if (!ReadProcessMemory(h, base + dos.e_lfanew, hdr, sizeof(hdr), NULL)) return FALSE;
    if (*(DWORD*)hdr != IMAGE_NT_SIGNATURE) return FALSE;
    WORD num = *(WORD*)(hdr + 4 + 2);
    WORD opt = *(WORD*)(hdr + 4 + 16);
    if (!num || num > 64) return FALSE;
    BYTE secs[64 * 40];
    if (!ReadProcessMemory(h, base + dos.e_lfanew + 4 + 20 + opt, secs, num * 40, NULL)) return FALSE;
    for (WORD i = 0; i < num; i++) {
        IMAGE_SECTION_HEADER *s = (IMAGE_SECTION_HEADER*)(secs + i * 40);
        char name[9];
        memcpy(name, s->Name, 8);
        name[8] = 0;
        if (_stricmp(name, want) == 0) {
            out->va = s->VirtualAddress;
            out->size = s->Misc.VirtualSize;
            return out->size != 0;
        }
    }
    return FALSE;
}

static BYTE *ReadSection(HANDLE h, BYTE *base, const PeSection *s) {
    if (!s->size || s->size > 0x10000000) return NULL;
    BYTE *buf = (BYTE*)malloc(s->size);
    if (!buf) return NULL;
    SIZE_T got = 0;
    if (!ReadProcessMemory(h, base + s->va, buf, s->size, &got) || got != s->size) {
        free(buf);
        return NULL;
    }
    return buf;
}

static BOOL MemFind(const BYTE *buf, DWORD size, const char *needle, DWORD *pos) {
    DWORD n = 0;
    while (needle[n]) n++;
    if (!n || size < n) return FALSE;
    for (DWORD i = 0; i <= size - n; i++) {
        if (buf[i] == (BYTE)needle[0] && memcmp(buf + i, needle, n) == 0) {
            *pos = i;
            return TRUE;
        }
    }
    return FALSE;
}

#define CT_CAP (1u << 22)
static BOOL ScanWowOffsets(HANDLE h, BYTE *base, ClientOffsets *out) {
    memset(out, 0, sizeof(*out));
    PeSection text, rdata, data, rodata;
    if (!GetPeSection(h, base, ".text", &text) || !GetPeSection(h, base, ".rdata", &rdata)) return FALSE;
    BOOL hasData = GetPeSection(h, base, ".data", &data);
    BOOL hasRodata = GetPeSection(h, base, ".rodata", &rodata);

    DWORD strRva = 0;
    BYTE *rb = ReadSection(h, base, &rdata);
    if (rb) {
        DWORD p = 0;
        if (MemFind(rb, rdata.size, "overrideArchive", &p)) strRva = rdata.va + p;
        free(rb);
    }
    if (!strRva && hasData) {
        BYTE *db = ReadSection(h, base, &data);
        if (db) {
            DWORD p = 0;
            if (MemFind(db, data.size, "overrideArchive", &p)) strRva = data.va + p;
            free(db);
        }
    }
    if (!strRva && hasRodata) {
        BYTE *ob = ReadSection(h, base, &rodata);
        if (ob) {
            DWORD p = 0;
            if (MemFind(ob, rodata.size, "overrideArchive", &p)) strRva = rodata.va + p;
            free(ob);
        }
    }
    if (!strRva) {
        PinLog("scan: overrideArchive string not found");
        return FALSE;
    }

    BYTE *tx = ReadSection(h, base, &text);
    if (!tx) {
        PinLog("scan: .text read failed");
        return FALSE;
    }
    DWORD sigRva = 0, uncRva = 0;
    for (DWORD i = 0; i + 7 < text.size; i++) {
        if ((tx[i] & 0xF8) != 0x48 || tx[i + 1] != 0x8D || (tx[i + 2] & 0xC7) != 0x05) continue;
        int disp = *(int*)(tx + i + 3);
        if (text.va + i + 7 + disp != strRva) continue;
        DWORD win = (text.size - i > 0x400) ? 0x400 : (text.size - i);
        for (DWORD j = 0; j + 3 < win; j++) {
            if (tx[i + j] != 0x0F || tx[i + j + 1] != 0x94 || tx[i + j + 2] != 0xC3) continue;
            DWORD after = i + j + 0x200;
            if (after > text.size) after = text.size;
            for (DWORD k = i + j + 3; k + 6 <= after; k++) {
                if (tx[k] != 0x88 || tx[k + 1] != 0x1D) continue;
                int d2 = *(int*)(tx + k + 2);
                sigRva = text.va + i + j;
                uncRva = (text.va + k) + 6 + d2;
                break;
            }
            if (sigRva) break;
        }
        if (sigRva) break;
    }
    if (!sigRva || !uncRva) {
        PinLog("scan: registration signature not found");
        free(tx);
        return FALSE;
    }

    DWORD *ctKeys = (DWORD*)calloc(CT_CAP, 4);
    DWORD *ctVals = (DWORD*)calloc(CT_CAP, 4);
    DWORD regionRva = 0;
    if (ctKeys && ctVals) {
        for (DWORD i = 0; i + 5 < text.size; i++) {
            if (tx[i] != 0xE8) continue;
            int rel = *(int*)(tx + i + 1);
            DWORD t = text.va + i + 5 + rel;
            if (t < text.va || t >= text.va + text.size) continue;
            DWORD hsh = (t * 2654435761u) & (CT_CAP - 1);
            for (DWORD p = 0; p < CT_CAP; p++) {
                DWORD idx = (hsh + p) & (CT_CAP - 1);
                if (!ctKeys[idx]) { ctKeys[idx] = t; ctVals[idx] = 1; break; }
                if (ctKeys[idx] == t) { ctVals[idx]++; break; }
            }
        }
        DWORD bestCallers = 0;
        for (DWORD i = 0; i + 10 < text.size; i++) {
            if (tx[i] != 0x8B || tx[i + 1] != 0x05) continue;
            BOOL hasRet = FALSE;
            for (DWORD k = 6; k < 12; k++) if (tx[i + k] == 0xC3) { hasRet = TRUE; break; }
            if (!hasRet) continue;
            int disp = *(int*)(tx + i + 2);
            DWORD target = text.va + i + 6 + disp;
            DWORD val = 0;
            if (!ReadProcessMemory(h, base + target, &val, 4, NULL) || val != 5) continue;
            DWORD getter = text.va + i;
            DWORD callers = 0;
            DWORD hsh = (getter * 2654435761u) & (CT_CAP - 1);
            for (DWORD p = 0; p < 64; p++) {
                DWORD idx = (hsh + p) & (CT_CAP - 1);
                if (!ctKeys[idx]) break;
                if (ctKeys[idx] == getter) { callers = ctVals[idx]; break; }
            }
            if (callers > bestCallers) {
                bestCallers = callers;
                regionRva = target;
            }
        }
    }
    free(ctKeys);
    free(ctVals);
    free(tx);

    DWORD svcValueOff = 0;
    ULONGLONG svcPtr = 0;
    if (ReadProcessMemory(h, base + (uncRva - 0xB8), &svcPtr, 8, NULL) && svcPtr) {
        BYTE obj[0x400];
        SIZE_T got = 0;
        if (ReadProcessMemory(h, (BYTE*)(ULONG_PTR)svcPtr, obj, sizeof(obj), &got)) {
            DWORD namePos = 0;
            if (MemFind(obj, (DWORD)got, "overrideArchive", &namePos)) {
                for (DWORD k = namePos; k + 12 <= got; k++) {
                    if (*(DWORD*)(obj + k) == 0x3F800000 &&
                        *(DWORD*)(obj + k + 4) == 1 &&
                        *(DWORD*)(obj + k + 8) == 1) {
                        svcValueOff = k;
                        break;
                    }
                }
            }
        }
    }

    out->uncensor_rva = uncRva;
    out->svc_rva = uncRva - 0xB8;
    out->sig_rva = sigRva;
    out->region_rva = regionRva;
    out->svc_value_off = svcValueOff;
    PinLog("scan: u=0x%lX svc=0x%lX region=0x%lX sig=0x%lX voff=0x%lX",
           (unsigned long)out->uncensor_rva, (unsigned long)out->svc_rva,
           (unsigned long)out->region_rva, (unsigned long)out->sig_rva,
           (unsigned long)out->svc_value_off);
    return out->uncensor_rva && out->region_rva && out->sig_rva && out->svc_value_off;
}

static void GetIniPath(wchar_t *path, DWORD cap) {
    DWORD n = GetModuleFileNameW(NULL, path, cap);
    if (!n || n >= cap) { path[0] = 0; return; }
    wchar_t *slash = wcsrchr(path, L'\\');
    if (!slash) { path[0] = 0; return; }
    wcscpy(slash + 1, L"CN-WoW Patcher.ini");
}

static const wchar_t *SectionForKind(ClientKind k) {
    switch (k) {
    case CK_RETAIL: return L"retail";
    case CK_FOREVER: return L"forever";
    case CK_CLASSIC_ERA: return L"classic_era";
    case CK_ANNIVERSARY: return L"anniversary";
    case CK_CLASSIC_TITAN: return L"classic_titan";
    case CK_CLASSIC: return L"classic";
    default: return NULL;
    }
}

static void GetExeVersion(const wchar_t *path, wchar_t *out, DWORD cap) {
    out[0] = 0;
    // 优先读安装根的 .build.info：Version!STRING:0 字段就是 12.1.7.71319
    {
        wchar_t root[1200];
        wcsncpy(root, path, 1199);
        root[1199] = 0;
        wchar_t *p = wcsrchr(root, L'\\');
        if (p) *p = 0;  // 去掉 Wow.exe
        p = wcsrchr(root, L'\\');
        if (p) {
            *p = 0;
            wcscat(root, L"\\.build.info");
            FILE *bf = _wfopen(root, L"rb");
            if (bf) {
                char head[4096] = "", line[4096] = "";
                if (fgets(head, sizeof(head), bf) && fgets(line, sizeof(line), bf)) {
                    int idx = -1, i = 0;
                    for (char *tok = strtok(head, "|\r\n"); tok; tok = strtok(NULL, "|\r\n"), i++)
                        if (strncmp(tok, "Version", 7) == 0) { idx = i; break; }
                    if (idx >= 0) {
                        i = 0;
                        for (char *tok = strtok(line, "|\r\n"); tok; tok = strtok(NULL, "|\r\n"), i++)
                            if (i == idx) {
                                MultiByteToWideChar(CP_UTF8, 0, tok, -1, out, cap);
                                break;
                            }
                    }
                }
                fclose(bf);
            }
        }
    }
    if (out[0]) return;
    DWORD dummy = 0;
    DWORD sz = GetFileVersionInfoSizeW(path, &dummy);
    if (!sz) return;
    BYTE *buf = (BYTE*)malloc(sz);
    if (!buf) return;
    if (GetFileVersionInfoW(path, 0, sz, buf)) {
        struct { WORD lang, cp; } *tr = NULL;
        UINT len = 0;
        if (VerQueryValueW(buf, L"\\VarFileInfo\\Translation", (LPVOID*)&tr, &len) && tr && len >= 4) {
            wchar_t sub[64];
            swprintf(sub, 64, L"\\StringFileInfo\\%04x%04x\\FileVersion", tr[0].lang, tr[0].cp);
            wchar_t *val = NULL;
            UINT vlen = 0;
            if (VerQueryValueW(buf, sub, (LPVOID*)&val, &vlen) && val && vlen) {
                wcsncpy(out, val, cap - 1);
                out[cap - 1] = 0;
            }
        }
        if (!out[0]) {
            VS_FIXEDFILEINFO *fi = NULL;
            if (VerQueryValueW(buf, L"\\", (LPVOID*)&fi, &len) && fi) {
                swprintf(out, cap, L"%u.%u.%u.%u",
                         (unsigned)HIWORD(fi->dwFileVersionMS), (unsigned)LOWORD(fi->dwFileVersionMS),
                         (unsigned)HIWORD(fi->dwFileVersionLS), (unsigned)LOWORD(fi->dwFileVersionLS));
            }
        }
    }
    free(buf);
}

static void GetExeSha256(const wchar_t *path, wchar_t *out, DWORD cap) {
    out[0] = 0;
    BCRYPT_ALG_HANDLE alg = NULL;
    BCRYPT_HASH_HANDLE hh = NULL;
    PUCHAR obj = NULL, hash = NULL;
    FILE *f = _wfopen(path, L"rb");
    DWORD objLen = 0, hashLen = 0, cb = 0;
    if (!f) return;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, NULL, 0) != 0) goto done;
    BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH, (PUCHAR)&objLen, 4, &cb, 0);
    BCryptGetProperty(alg, BCRYPT_HASH_LENGTH, (PUCHAR)&hashLen, 4, &cb, 0);
    if (!objLen || !hashLen) goto done;
    obj = (PUCHAR)malloc(objLen);
    hash = (PUCHAR)malloc(hashLen);
    if (!obj || !hash) goto done;
    if (BCryptCreateHash(alg, &hh, obj, objLen, NULL, 0, 0) != 0) goto done;
    {
        BYTE *buf = (BYTE*)malloc(1 << 20);
        if (buf) {
            size_t n;
            while ((n = fread(buf, 1, 1 << 20, f)) > 0)
                BCryptHashData(hh, buf, (ULONG)n, 0);
            free(buf);
        }
    }
    if (BCryptFinishHash(hh, hash, hashLen, 0) != 0) goto done;
    for (DWORD i = 0; i < hashLen && i * 2 + 1 < cap; i++)
        swprintf(out + i * 2, cap - i * 2, L"%02X", hash[i]);
done:
    if (hh) BCryptDestroyHash(hh);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    free(obj);
    free(hash);
    fclose(f);
}

static void SaveOffsets(ClientKind k, const ClientOffsets *o, const wchar_t *exePath) {
    const wchar_t *sec = SectionForKind(k);
    const ClientMeta *meta = MetaForKind(k);
    if (!sec || !meta) return;
    wchar_t ini[1200];
    GetIniPath(ini, 1200);
    if (!ini[0]) return;

    wchar_t ver[64] = L"?";
    wchar_t sha[80] = L"?";
    if (exePath && exePath[0]) {
        GetExeVersion(exePath, ver, 64);
        GetExeSha256(exePath, sha, 80);
    }

    wchar_t blockW[2048];
    _snwprintf(blockW, 2048,
        L"[%ls]\n; %ls %ls (%ls)\n; version = %ls\n; sha256  = %ls\n"
        L"uncensor_rva = 0x%lX\nsvc_rva      = 0x%lX\nregion_rva   = 0x%lX\nsig_rva      = 0x%lX\nsvc_value_off = 0x%lX\n\n",
        sec, meta->label, meta->dir, meta->product, ver, sha,
        (unsigned long)o->uncensor_rva, (unsigned long)o->svc_rva,
        (unsigned long)o->region_rva, (unsigned long)o->sig_rva,
        (unsigned long)o->svc_value_off);
    char block[4096];
    int bl = WideCharToMultiByte(CP_UTF8, 0, blockW, -1, block, sizeof(block), NULL, NULL);
    if (bl <= 1) return;
    bl--;  // drop NUL

    char header[64];
    _snprintf(header, sizeof(header), "[%ls]", sec);
    size_t hl = strlen(header);

    char *data = NULL;
    size_t len = 0;
    FILE *f = _wfopen(ini, L"rb");
    if (f) {
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (sz > 0) {
            data = (char*)malloc((size_t)sz + 1);
            if (data) { len = fread(data, 1, (size_t)sz, f); data[len] = 0; }
        }
        fclose(f);
    }

    size_t found = (size_t)-1;
    for (size_t i = 0; i + hl <= len; i++) {
        if ((i == 0 || data[i - 1] == '\n') && memcmp(data + i, header, hl) == 0 &&
            (i + hl == len || data[i + hl] == '\r' || data[i + hl] == '\n')) {
            found = i;
            break;
        }
    }
    size_t blockEnd = len;
    if (found != (size_t)-1) {
        blockEnd = found + hl;
        while (blockEnd < len && data[blockEnd] != '\n') blockEnd++;
        if (blockEnd < len) blockEnd++;
        for (size_t i = blockEnd; i < len; i++) {
            if ((i == 0 || data[i - 1] == '\n') && data[i] == '[') {
                blockEnd = i;
                break;
            }
            blockEnd = i + 1;
        }
    }

    FILE *w = _wfopen(ini, L"wb");
    if (!w) { free(data); return; }
    if (found != (size_t)-1) {
        fwrite(data, 1, found, w);
        fwrite(block, 1, (size_t)bl, w);
        fwrite(data + blockEnd, 1, len - blockEnd, w);
    } else {
        if (data && len) {
            fwrite(data, 1, len, w);
            if (data[len - 1] != '\n') fputc('\n', w);
            fputc('\n', w);
        }
        fwrite(block, 1, (size_t)bl, w);
    }
    fclose(w);
    free(data);
}

// 正式服只做默认值字节锁定（v1.11 行为）：注册代码在 +759ms 把默认值写成 1，
// StartupService 随即读走。反汇编证实存 1（0x3138C9）与读走（0x312F2C）之间
// 只隔几条调用，且服务对象出生后客户端很快就把材质状态烘焙进去（事后改值
// 来不及，实测会缺件）。观察式策略：微秒级轮询默认值字节，发现游戏写入 1
// 的瞬间立刻压回 0 并保持 3ms，平时只读不写——CPU 和跨进程写入量都很低，
// 多开不拖慢客户端。不压 region（用户明确要求）。
#define PIN_WRITERS 2

// 直写 ntdll：WriteProcessMemory 的 kernel32 包装带参数检查，热路径上省一点
typedef LONG (NTAPI *NtWvmFn)(HANDLE, PVOID, PVOID, SIZE_T, PSIZE_T);
static BOOL WriteFast(HANDLE h, PVOID addr, const void *buf, SIZE_T size) {
    static NtWvmFn fn = NULL;
    static BOOL tried = FALSE;
    if (!tried) {
        tried = TRUE;
        fn = (NtWvmFn)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtWriteVirtualMemory");
    }
    SIZE_T wr = 0;
    if (fn) return fn(h, addr, (PVOID)buf, size, &wr) >= 0 && wr == size;
    return WriteProcessMemory(h, addr, buf, size, &wr);
}

typedef struct { DWORD pid; DWORD rva; BYTE *base; DWORD svcRva; DWORD svcValueOff; ULONGLONG zeroStr; } PinArg;

// 从客户端自己的 WTF/Config.wtf 里读指定 SET 项的值；找到返回 TRUE
static BOOL ReadWtfValue(const wchar_t *exePath, const char *key, wchar_t *out, int cap) {
    wchar_t path[1200];
    wcsncpy(path, exePath, 1199); path[1199] = 0;
    wchar_t *slash = wcsrchr(path, (wchar_t)92);
    if (!slash) return FALSE;
    *slash = 0;
    wcscat(path, L"/WTF/Config.wtf");
    FILE *f = _wfopen(path, L"rb");
    if (!f) return FALSE;
    char buf[65536];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = 0;
    for (size_t i = 0; i + strlen(key) < n; i++) {
        if (_strnicmp(buf + i, key, strlen(key)) != 0) continue;
        const char *q = strchr(buf + i, '"');
        if (!q) continue;
        const char *e = strchr(q + 1, '"');
        if (!e || e - q - 1 >= cap) continue;
        int k = 0;
        for (const char *c = q + 1; c < e && k < cap - 1; c++) out[k++] = (wchar_t)*c;
        out[k] = 0;
        return TRUE;
    }
    return FALSE;
}
static BOOL ReadWtfPortal(const wchar_t *exePath, wchar_t *out, int cap) {
    return ReadWtfValue(exePath, "SET portal", out, cap);
}

// 在 "1" 字面量附近找共享的 "0" 字面量（同一字符串池内，实测相距 0x88）。
// 找不到返回 0，由调用方改用进程内自定义分配。
static ULONGLONG FindZeroLiteral(HANDLE h, ULONGLONG onePtr) {
    if (!onePtr) return 0;
    ULONGLONG start = (onePtr > 0x2000) ? onePtr - 0x2000 : 0x10000;
    BYTE win[0x4000];
    SIZE_T got = 0;
    if (!ReadProcessMemory(h, (BYTE*)(ULONG_PTR)start, win, sizeof(win), &got) || got < 16) return 0;
    ULONGLONG best = 0, bestDist = ~0ULL;
    for (SIZE_T i = 0; i + 16 <= got; i++) {
        if (win[i] != '0') continue;
        BOOL ok = TRUE;
        for (int k = 1; k < 16; k++) { if (win[i + k]) { ok = FALSE; break; } }
        if (!ok) continue;
        if (i > 0 && win[i - 1] != 0) continue;  // 必须是字面量起点
        ULONGLONG addr = start + i;
        ULONGLONG dist = (addr < onePtr) ? onePtr - addr : addr - onePtr;
        if (dist < bestDist) { bestDist = dist; best = addr; }
    }
    return best;
}

// 把 svc 对象的值表示整体归零，保持字符串/浮点/整数三套视图一致：
//   字符串槽（+0x08/+0x50/+0x118/+0x160，实测都指向共享 "1" 字面量）改指 "0"；
//   +0x10 浮点、+0x14/+0x18 整数、+voff 起默认值三处写 0。
// 只改服务对象里的指针，绝不改共享字面量内容（会连累其他 CVar）。
// 先用 +0x88 处的 "overrideArchive" 名称确认是真服务对象，避免启动早期的
// 短暂非零指针指向别的对象。
// 读服务对象指针，并用 +0x88 处的名称确认是真对象（启动早期可能短暂非零）。
static ULONGLONG RealSvcPtr(HANDLE h, BYTE *base, DWORD svcRva) {
    ULONGLONG svc = 0;
    char name[0x10] = {0};
    if (!svcRva) return 0;
    if (!ReadProcessMemory(h, base + svcRva, &svc, 8, NULL) || !svc) return 0;
    if (!ReadProcessMemory(h, (BYTE*)(ULONG_PTR)svc + 0x88, name, 0x10, NULL)) return 0;
    if (memcmp(name, "overrideArchive", 15) != 0) return 0;
    return svc;
}

static void SvcNormalize(HANDLE h, BYTE *base, DWORD svcRva, DWORD voff, ULONGLONG *zeroStr) {
    ULONGLONG svcObj = RealSvcPtr(h, base, svcRva);
    SIZE_T written = 0;
    if (!svcObj) return;
    ULONGLONG zero4 = 0;
    if (!*zeroStr) {
        ULONGLONG one = 0;
        const DWORD slots[4] = { 0x08, 0x50, 0x118, 0x160 };
        for (int i = 0; i < 4 && !one; i++) {
            ULONGLONG q = 0;
            if (ReadProcessMemory(h, (BYTE*)(ULONG_PTR)svcObj + slots[i], &q, 8, NULL) && q) {
                BYTE sb = 0;
                if (ReadProcessMemory(h, (BYTE*)(ULONG_PTR)q, &sb, 1, NULL) && sb == '1') one = q;
            }
        }
        *zeroStr = FindZeroLiteral(h, one);
        if (!*zeroStr && one) {
            BYTE *p = (BYTE*)VirtualAllocEx(h, NULL, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
            const char z[2] = { '0', 0 };
            if (p && WriteProcessMemory(h, p, z, 2, &written)) *zeroStr = (ULONGLONG)(ULONG_PTR)p;
        }
    }
    if (*zeroStr) {
        const DWORD slots[4] = { 0x08, 0x50, 0x118, 0x160 };
        for (int i = 0; i < 4; i++)
            WriteProcessMemory(h, (BYTE*)(ULONG_PTR)svcObj + slots[i], zeroStr, 8, &written);
    }
    WriteProcessMemory(h, (BYTE*)(ULONG_PTR)svcObj + 0x10, &zero4, 4, &written);
    WriteProcessMemory(h, (BYTE*)(ULONG_PTR)svcObj + 0x14, &zero4, 4, &written);
    WriteProcessMemory(h, (BYTE*)(ULONG_PTR)svcObj + 0x18, &zero4, 4, &written);
    if (!voff) voff = 0x120;
    WriteProcessMemory(h, (BYTE*)(ULONG_PTR)svcObj + voff, &zero4, 4, &written);
    WriteProcessMemory(h, (BYTE*)(ULONG_PTR)svcObj + voff + 4, &zero4, 4, &written);
    WriteProcessMemory(h, (BYTE*)(ULONG_PTR)svcObj + voff + 8, &zero4, 4, &written);
}

// 辅助线程：低频归一化服务对象（10ms 一次），兜登录时的重新注册。
// 不参与字节竞速（盲写由主线程单线程负责），普通优先级，不抢游戏 CPU。
static DWORD WINAPI UncensorWriter(LPVOID param) {
    PinArg *a = (PinArg*)param;
    HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION, FALSE, a->pid);
    if (h) {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
        ULONGLONG end = GetTickCount64() + PATCH_ACTIVE_MS;
        while (g_thrRunning && GetTickCount64() < end) {
            SvcNormalize(h, a->base, a->svcRva, a->svcValueOff, &a->zeroStr);
            if (WaitForSingleObject(h, 0) == WAIT_OBJECT_0) break;
            Sleep(10);
        }
        CloseHandle(h);
    }
    free(a);
    return 0;
}

static DWORD WINAPI UncensorPinThread(LPVOID param) {
    DWORD pid = (DWORD)(ULONG_PTR)param;
    BYTE *base = NULL;
    ULONGLONG waitUntil = GetTickCount64() + 5000;
    while (!base && GetTickCount64() < waitUntil) {
        base = FindWowModuleBase(pid);
        if (!base) Sleep(5);
    }
    if (!base) return 0;
    HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION, FALSE, pid);
    if (!h) return 0;
    wchar_t path[1024] = L"";
    DWORD psz = 1024;
    BOOL havePath = QueryFullProcessImageNameW(h, 0, path, &psz);
    ClientKind kind = havePath ? KindFromPath(path) : CK_RETAIL;
    const ClientOffsets *off = OffForKind(kind);
    if (!off) {
        // 无法识别的安装目录（不在已知客户端列表里）：不处理，避免后续空指针。
        PinLog("skip unknown client pid=%lu", (unsigned long)pid);
        CloseHandle(h);
        return 0;
    }
    // 偏移为空：第一次运行，从正在运行的客户端里自动扫描，写入 ini。
    if (!OffReady(off)) {
        ClientOffsets sc;
        BOOL scanOk = FALSE;
        ULONGLONG scanEnd = GetTickCount64() + 5000;
        PinLog("scan begin kind=%d pid=%lu", (int)kind, (unsigned long)pid);
        // .text 启动早期是加密的（约 190ms 才解密），刚 pin 上时扫描会失败；
        // 5 秒内重试，直到 .text 解密、注册代码和 svc 对象就绪。
        while (!scanOk && GetTickCount64() < scanEnd) {
            scanOk = ScanWowOffsets(h, base, &sc);
            if (!scanOk) {
                if (WaitForSingleObject(h, 0) == WAIT_OBJECT_0) break;
                Sleep(100);
            }
        }
        if (scanOk) {
            SaveOffsets(kind, &sc, havePath ? path : NULL);
            *((ClientOffsets*)off) = sc;
            AntiSetKind(kind, 2);
            PinLog("scan saved kind=%d", (int)kind);
            LogMsg(L"已抓取客户端偏移，请正常退出游戏，再次进入即可生效");
            MessageBoxW(NULL, L"已抓取客户端偏移。\n\n请正常退出游戏，再次进入即可生效。", L"CN-WoW Patcher", MB_OK | MB_ICONINFORMATION);
        } else {
            PinLog("scan failed kind=%d pid=%lu", (int)kind, (unsigned long)pid);
            LogMsg(L"偏移扫描失败，请确认游戏已到登录界面后重试");
        }
        CloseHandle(h);
        return 0;
    }
    DWORD rva = off->uncensor_rva;
    // 区域判断：读客户端 WTF 的 portal，非 CN 区域（美服等）天然不和谐，直接跳过
    {
        wchar_t portal[32] = L"";
        if (havePath && ReadWtfPortal(path, portal, 32) && _wcsicmp(portal, L"CN") != 0) {
            AntiSetKind(kind, 3);
            PinLog("skip portal=%ls pid=%lu", portal, (unsigned long)pid);
            LogMsg(L"pid %lu: 客户端区域为 %ls（非国服），反和谐无需处理", (unsigned long)pid, portal);
            CloseHandle(h);
            return 0;
        }
    }
    // 版本保护：注册代码处应为 sete bl (0F 94 C3)。.text 在启动早期是加密的
    // （实测约 190ms 才解密，期间还会短暂不可读），不能只查一瞬间：
    // 轮询到解密后再校验，超时仍不符才按未适配跳过。
    {
        DWORD sigRva = off->sig_rva;
        BOOL ok = FALSE;
        ULONGLONG sigEnd = GetTickCount64() + 2500;
        while (GetTickCount64() < sigEnd) {
            unsigned char sig[3] = { 0 };
            SIZE_T got = 0;
            if (ReadProcessMemory(h, base + sigRva, sig, 3, &got) && got == 3 &&
                sig[0] == 0x0F && sig[1] == 0x94 && sig[2] == 0xC3) {
                ok = TRUE;
                break;
            }
            if (WaitForSingleObject(h, 10) == WAIT_OBJECT_0) break;
        }
        if (!ok) {
            // 客户端更新后偏移失效：自动重扫新版本并写回 ini（自更新开着时会走到）。
            ClientOffsets sc;
            BOOL scanOk = FALSE;
            ULONGLONG scanEnd = GetTickCount64() + 5000;
            while (!scanOk && GetTickCount64() < scanEnd) {
                scanOk = ScanWowOffsets(h, base, &sc);
                if (!scanOk) {
                    if (WaitForSingleObject(h, 0) == WAIT_OBJECT_0) break;
                    Sleep(100);
                }
            }
            if (scanOk) {
                SaveOffsets(kind, &sc, havePath ? path : NULL);
                *((ClientOffsets*)off) = sc;
                PinLog("rescan saved kind=%d (build changed)", (int)kind);
                LogMsg(L"客户端版本已更新，已重新抓取偏移：请正常退出游戏，再次进入即可生效");
                MessageBoxW(NULL, L"客户端版本已更新，已重新抓取偏移。\n\n请正常退出游戏，再次进入即可生效。", L"CN-WoW Patcher", MB_OK | MB_ICONINFORMATION);
                CloseHandle(h);
                return 0;
            }
            AntiSetKind(kind, 4);
            PinLog("skip unsupported build pid=%lu", (unsigned long)pid);
            LogMsg(L"pid %lu: 未适配的客户端版本，已跳过反和谐", (unsigned long)pid);
            CloseHandle(h);
            return 0;
        }
    }
    // 运行时区域参考：该全局在 .data 的 BSS 段，启动早期可能是临时默认值
    // （实测 forever CN 构建在 ~800ms 读到 1，之后才由启动器 portal 改成 5），
    // 不能据此判定非国服；只记录，门控仍以 WTF 的 portal 为准。
    {
        DWORD rv = 0;
        if (ReadProcessMemory(h, base + off->region_rva, &rv, 4, NULL))
            PinLog("region probe=%lu pid=%lu", (unsigned long)rv, (unsigned long)pid);
    }
    ULONGLONG pinEnd;
    {
        ULONGLONG ct = GetProcStartTime(pid);
        FILETIME nowft; GetSystemTimeAsFileTime(&nowft);
        ULONGLONG now = ((ULONGLONG)nowft.dwHighDateTime << 32) | nowft.dwLowDateTime;
        ULONGLONG ageMs = ct ? (now - ct) / 10000 : 0;
        PinLog("pin start pid=%lu rva=0x%lX delta=%lldms", (unsigned long)pid, (unsigned long)rva, ct ? (long long)ageMs : -1LL);
        // 启动 2 分钟后注册/登录窗口早已结束，后续写入没有任何意义，直接放手
        if (ct && ageMs >= PATCH_ACTIVE_MS) {
            AntiSetKind(kind, 5);
            PinLog("pin skip age=%lldms pid=%lu", (long long)ageMs, (unsigned long)pid);
            CloseHandle(h);
            return 0;
        }
        pinEnd = GetTickCount64() + (ct ? (PATCH_ACTIVE_MS - ageMs) : PATCH_ACTIVE_MS);
    }
    AntiSetKind(kind, 1);
    for (int i = 1; i < PIN_WRITERS; i++) {
        PinArg *a = (PinArg*)malloc(sizeof(PinArg));
        if (!a) break;
        a->pid = pid; a->rva = rva; a->base = base;
        a->svcRva = off->svc_rva;
        a->svcValueOff = off->svc_value_off;
        a->zeroStr = 0;
        HANDLE t = CreateThread(NULL, 0, UncensorWriter, a, 0, NULL);
        if (t) CloseHandle(t); else free(a);
    }
    // 保持 HIGHEST：TIME_CRITICAL（优先级 15）会饿死系统服务线程（12-13），
    // 多开时整机假死；HIGHEST（10）已经高于游戏线程的普通优先级，足够抢到时间片。
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    unsigned char zero = 0;
    LONG writes = 0;
    LONG fails = 0;
    ULONGLONG start = GetTickCount64();
    ULONGLONG burstEnd = start + UNCENSOR_WRITE_MS;
    if (burstEnd > pinEnd) burstEnd = pinEnd;
    BOOL burstLogged = FALSE;
    ULONGLONG zeroStr = 0;
    // 主线程：单线程微秒级盲写默认值字节（ntdll 直写），一直写到 2 分钟窗口
    // 结束。不压 region，游戏正常上报 CN，Agent 产品 region 保持 cn。
    // 观察式实测抢不进 1~2µs 的存-读窗口，只能持续盲写覆盖。
    while (g_thrRunning && GetTickCount64() < pinEnd) {
        if (WriteFast(h, base + rva, &zero, 1)) {
            fails = 0;
            writes++;
            if ((writes & 0xFF) == 0)
                SvcNormalize(h, base, off->svc_rva, off->svc_value_off, &zeroStr);
            if ((writes & 0xFFF) == 0 && WaitForSingleObject(h, 0) == WAIT_OBJECT_0) break;
        } else if (++fails > 64) {
            break;  // 目标已退出或不可访问，线程不再空转
        }
        if (!burstLogged && GetTickCount64() >= burstEnd) {
            burstLogged = TRUE;
            LogMsg(L"反和谐: overrideArchive 默认值已锁定 (pid %lu, %ld 次, rva 0x%lX)", (unsigned long)pid, writes, (unsigned long)rva);
        }
    }
    CloseHandle(h);
    return 0;
}

// 只保留仍在运行（且 pid 未被复用）的 Wow 进程去重记录。v1.15.0 之前
// 每轮按存活 pid 清理；改成按"最早加入"驱逐后，表满时会把仍在运行的客户端
// 挤掉，看门狗随后重新 PinOnce，重复叠加出多条永不退出的写线程。
// 注意不能用进程名快照判断存活：快照偶发失败会被误判成全部退出。
static void PrunePinPids(void) {
    EnterCriticalSection(&g_pinCS);
    int w = 0;
    for (int i = 0; i < g_pinN; i++) {
        BOOL keep = TRUE;
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, g_pinPids[i].pid);
        if (!h) {
            // ERROR_INVALID_PARAMETER = pid 已不存在；其他失败（权限/瞬态）保守保留
            if (GetLastError() == ERROR_INVALID_PARAMETER) keep = FALSE;
        } else {
            FILETIME ct, et, kt, ut;
            if (GetProcessTimes(h, &ct, &et, &kt, &ut)) {
                ULONGLONG st = ((ULONGLONG)ct.dwHighDateTime << 32) | ct.dwLowDateTime;
                if (st != g_pinPids[i].start) keep = FALSE;  // pid 已被新进程复用
            }
            CloseHandle(h);
        }
        if (keep) g_pinPids[w++] = g_pinPids[i];
    }
    g_pinN = w;
    LeaveCriticalSection(&g_pinCS);
}

static BOOL PinOnce(DWORD pid) {
    // 按 pid + 进程启动时间去重：pid 复用时新进程仍会被重新锁定
    ULONGLONG st = GetProcStartTime(pid);
    if (!st) return FALSE;  // 拿不到启动时间（刚退出/权限不足）：下一轮再看，避免 0 与有效值不匹配导致重复 pin
    ULONGLONG now = GetTickCount64();
    EnterCriticalSection(&g_pinCS);
    for (int i = 0; i < g_pinN; i++) {
        if (g_pinPids[i].pid == pid && g_pinPids[i].start == st) { LeaveCriticalSection(&g_pinCS); return FALSE; }
    }
    if (g_pinN >= MAX_PROC) {
        // 表满说明同时运行的客户端已达到跟踪上限；不能挤掉活进程的记录，
        // 否则被挤掉的进程会被看门狗重复 pin，线程无限叠加。
        LeaveCriticalSection(&g_pinCS);
        return FALSE;
    }
    g_pinPids[g_pinN].pid = pid; g_pinPids[g_pinN].start = st; g_pinPids[g_pinN].added = now; g_pinN++;
    LeaveCriticalSection(&g_pinCS);
    HANDLE t = CreateThread(NULL, 0, UncensorPinThread, (LPVOID)(ULONG_PTR)pid, 0, NULL);
    if (t) CloseHandle(t);
    return TRUE;
}

static DWORD WINAPI UncensorWatchThread(LPVOID) {
    // HIGHEST 足够；监视线程不能和写线程一起用 TIME_CRITICAL，否则系统线程被饿死
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    while (g_thrRunning) {
        PrunePinPids();
        DWORD pids[16];
        int n = FindNewWowPids(pids, 16);
        if (n < 0)
            n = FindProcesses(IsWowName, pids, 16);  // 轻量 API 不可用时退回全量
        for (int i = 0; i < n; i++) {
            PinOnce(pids[i]);  // 内部按 pid+启动时间去重
        }
        Sleep(100);  // 100ms 轮询：Wow 启动 ~759ms 就要注册默认值，需要尽快 pin
    }
    return 0;
}

static int TakePendingTarget(DWORD pid, int *target) {
    for (int i = 0; i < g_pendingN; i++) {
        if (g_pending[i].pid == pid) {
            *target = g_pending[i].target;
            g_pending[i] = g_pending[--g_pendingN];
            return 1;
        }
    }
    return 0;
}
static void ExpirePending(void) {
    ULONGLONG now = GetTickCount64();
    int w = 0;
    for (int i = 0; i < g_pendingN; i++) {
        if (now - g_pending[i].time < 60000) g_pending[w++] = g_pending[i];
    }
    g_pendingN = w;
}
static void PatchAll(void) {
    EnterCriticalSection(&g_patchCS);
    DWORD all[16];
    int na = FindProcesses(IsWowName, all, 16);
    DWORD pids[16];
    int n = 0;
    BOOL anyRetail = FALSE;
    BOOL anyOther = FALSE;
    BOOL anyOtherReady = FALSE;
    ClientKind otherKind = CK_RETAIL;
    // 界面修复只针对正式服（_retail_），且载入界面跟着语言走：textLocale=zhCN 才修。
    // 美服简体客户端同样是 7.0 载入图，也需要修复；非 zhCN 正式服只做反和谐。
    for (int i = 0; i < na; i++) {
        // 已处理过的进程不再读路径/WTF：只监视有没有新的客户端启动。
        BOOL known = FALSE;
        for (int j = 0; j < g_targetCount; j++) if (g_targets[j].pid == all[i]) { known = TRUE; break; }
        if (!known)
            for (int j = 0; j < g_doneN; j++) if (g_done[j] == all[i]) { known = TRUE; break; }
        if (known) {
            anyRetail = TRUE;
            pids[n++] = all[i];
            continue;
        }
        wchar_t path[1024];
        BOOL have = GetProcessPath(all[i], path, 1024);
        ClientKind kind = have ? KindFromPath(path) : CK_RETAIL;
        if (kind == CK_RETAIL) {
            anyRetail = TRUE;
        } else if (kind != CK_FOREVER) {
            anyOther = TRUE;  // 经典系：界面修复只做正式服
            if (OffReady(OffForKind(kind))) { anyOtherReady = TRUE; otherKind = kind; }
            continue;
        }
        if (kind != CK_RETAIL) continue;
        if (have) {
            wchar_t tl[32] = L"";
            if (!ReadWtfValue(path, "SET textLocale", tl, 32) || _wcsicmp(tl, L"zhCN") != 0) {
                static ULONGLONG lastSkipLog = 0;
                ULONGLONG nowt = GetTickCount64();
                if (nowt - lastSkipLog > 10000) {
                    lastSkipLog = nowt;
                    PinLog("locale skip textLocale=%ls pid=%lu", tl, (unsigned long)all[i]);
                }
                continue;
            }
        }
        pids[n++] = all[i];
    }
    g_retailAny = anyRetail;
    g_otherClient = anyOther;
    g_otherReady = anyOtherReady;
    g_otherKind = (int)otherKind;
    if (n == 0) { g_gameRunning = (na > 0); g_retailRunning = FALSE; g_targetCount = 0; g_doneN = 0; LeaveCriticalSection(&g_patchCS); return; }
    g_gameRunning = TRUE;
    g_retailRunning = TRUE;
    ExpirePending();
    int w = 0;
    for (int i = 0; i < g_targetCount; i++) {
        BOOL alive = FALSE;
        for (int j = 0; j < n; j++) if (g_targets[i].pid == pids[j]) { alive = TRUE; break; }
        if (alive) g_targets[w++] = g_targets[i];
    }
    g_targetCount = w;
    w = 0;
    for (int i = 0; i < g_doneN; i++) {
        BOOL alive = FALSE;
        for (int j = 0; j < n; j++) if (g_done[i] == pids[j]) { alive = TRUE; break; }
        if (alive) g_done[w++] = g_done[i];
    }
    g_doneN = w;
    for (int i = 0; i < n; i++) {
        ULONGLONG st = GetProcStartTime(pids[i]);
        // 启动已超过 2 分钟窗口的客户端：不再扫描、不再写，直接放手。
        // （重启 patcher 时已在游戏中的进程就属于这一类。）
        if (st) {
            FILETIME nft; GetSystemTimeAsFileTime(&nft);
            ULONGLONG nnow = ((ULONGLONG)nft.dwHighDateTime << 32) | nft.dwLowDateTime;
            if ((nnow - st) / 10000 >= PATCH_ACTIVE_MS) {
                BOOL doneAlready = FALSE;
                for (int d = 0; d < g_doneN; d++) if (g_done[d] == pids[i]) { doneAlready = TRUE; break; }
                if (!doneAlready && g_doneN < MAX_PROC) {
                    g_done[g_doneN++] = pids[i];
                    PinLog("skip old process pid=%lu", (unsigned long)pids[i]);
                }
                continue;
            }
        }
        int j;
        for (j = 0; j < g_targetCount; j++) if (g_targets[j].pid == pids[i]) break;
        if (j == g_targetCount) {
            if (g_targetCount < MAX_PROC) {
                // pid 被新进程复用时清掉旧的 done 记录，否则新进程会被误跳过
                for (int d = 0; d < g_doneN; d++) if (g_done[d] == pids[i]) { g_done[d] = g_done[--g_doneN]; break; }
                LogMsg(L"检测到游戏进程 (pid %lu)", (unsigned long)pids[i]);
                g_targets[g_targetCount].pid = pids[i];
                g_targets[g_targetCount].startTime = st;
                int pendingTarget;
                g_targets[g_targetCount].target = TakePendingTarget(pids[i], &pendingTarget) ? pendingTarget : TargetForProcess(st);
                g_targets[g_targetCount].lastScan = 0;
                g_targets[g_targetCount].parsedDone = FALSE;
                g_targets[g_targetCount].nrec = 0;
                g_targets[g_targetCount].wrecn = 0;
                g_targets[g_targetCount].seenN = 0;
                g_targets[g_targetCount].fastAt = 0;
                {
                    wchar_t pp[1024], po[32] = L"";
                    g_targets[g_targetCount].quiet = GetProcessPath(pids[i], pp, 1024) &&
                        ReadWtfPortal(pp, po, 32) && _wcsicmp(po, L"CN") != 0;
                    if (g_targets[g_targetCount].quiet) PinLog("locale quiet portal=%ls pid=%lu", po, (unsigned long)pids[i]);
                }
                g_targetCount++;
                PinOnce(pids[i]);
            }
        } else if (g_targets[j].startTime != st) {
            g_targets[j].startTime = st;
            int pendingTarget;
            g_targets[j].target = TakePendingTarget(pids[i], &pendingTarget) ? pendingTarget : TargetForProcess(st);
            g_targets[j].lastScan = 0;
            g_targets[j].parsedDone = FALSE;
            g_targets[j].nrec = 0;
            g_targets[j].wrecn = 0;
            g_targets[j].seenN = 0;
            g_targets[j].fastAt = 0;
            {
                wchar_t pp[1024], po[32] = L"";
                g_targets[j].quiet = GetProcessPath(pids[i], pp, 1024) &&
                    ReadWtfPortal(pp, po, 32) && _wcsicmp(po, L"CN") != 0;
            }
            PinOnce(pids[i]);
            for (int d = 0; d < g_doneN; d++) if (g_done[d] == pids[i]) { g_done[d] = g_done[--g_doneN]; break; }
        }
    }
    int lastVal = 11, jackpot = 0;
    BOOL localeDone = FALSE, localeExpired = FALSE;
    FILETIME nowft; GetSystemTimeAsFileTime(&nowft);
    ULONGLONG nowFile = ((ULONGLONG)nowft.dwHighDateTime << 32) | nowft.dwLowDateTime;
    for (int i = 0; i < g_targetCount; i++) {
        BOOL done = FALSE;
        for (int d = 0; d < g_doneN; d++) if (g_done[d] == g_targets[i].pid) { done = TRUE; break; }
        ULONGLONG now = GetTickCount64();
        if (!done) {
            // 快路径：每 100ms 枚举一次区域，只扫新提交的内存（毫秒级）。
            if (now - g_targets[i].fastAt >= 100) {
                g_targets[i].fastAt = now;
                ScanNewRegions(i);
            }
            ULONGLONG ageMs = g_targets[i].startTime ? (nowFile - g_targets[i].startTime) / 10000 : 0;
            ULONGLONG since = now - g_targets[i].lastScan;
            // 全量扫描慢（实测可达 25 秒），放后台线程，不能堵 100ms 的新区域
            // 快扫。前 15 秒 1 秒一次，之后 15 秒一次；同一时间只跑一个。
            BOOL scanNow = (g_targets[i].lastScan == 0) || (ageMs < 15000) || (since >= 15000);
            if (scanNow) {
                g_targets[i].lastScan = now;
                if (!g_fullScanBusy) {
                    FullScanJob *job = (FullScanJob*)malloc(sizeof(FullScanJob));
                    if (job) {
                        job->pid = g_targets[i].pid;
                        job->target = g_targets[i].target;
                        if (InterlockedExchange(&g_fullScanBusy, 1) == 0) {
                            HANDLE t = CreateThread(NULL, 0, FullScanThread, job, 0, NULL);
                            if (t) CloseHandle(t);
                            else { InterlockedExchange(&g_fullScanBusy, 0); free(job); }
                        } else {
                            free(job);
                        }
                    }
                }
            } else if (g_targets[i].wrecn > 0) {
                // 两次全扫之间：只复查已知写过的地址，防止客户端在登录时把值改回去
                HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION, FALSE, g_targets[i].pid);
                if (h) {
                    int fixed = 0;
                    for (int r = 0; r < g_targets[i].wrecn; r++) {
                        DWORD cur = 0;
                        SIZE_T writ = 0;
                        if (!ReadProcessMemory(h, (BYTE*)g_targets[i].wrec[r], &cur, 4, NULL)) continue;
                        if (cur != (DWORD)g_targets[i].target) {
                            if (WriteProcessMemory(h, (BYTE*)g_targets[i].wrec[r], &g_targets[i].target, 4, &writ) && writ == 4)
                                fixed++;
                        }
                    }
                    CloseHandle(h);
                    if (fixed > 0)
                        PinLog("locale recheck pid=%lu fixed=%d", (unsigned long)g_targets[i].pid, fixed);
                }
            }
            // 只有真正写进运行时解析表（t3）才算生效：parsedDone 由快扫/后台
            // 全扫在写入成功后设置。
            // 扫描持续到 2 分钟窗口结束，不再因"改过一次"提前放手：
            // 客户端登录/进世界时可能重建解析表，需要继续兜着。
            // 非国服：改过一次后最多再扫到 25 秒就完全停手（不长期持有句柄/扫描）
            BOOL quietDone = g_targets[i].quiet &&
                (g_targets[i].wrecn > 0 || g_targets[i].parsedDone) && ageMs > 25000;
            if (ageMs > PATCH_ACTIVE_MS || quietDone) {
                if (g_doneN < MAX_PROC) g_done[g_doneN++] = g_targets[i].pid;
            }
        }
        // 已处理完的进程完全放手：不校验、不重扫、不长期持有句柄
        if (g_targets[i].parsedDone) localeDone = TRUE;
        else if (done && g_targets[i].startTime) {
            ULONGLONG ageMs = (nowFile - g_targets[i].startTime) / 10000;
            if (ageMs > PATCH_ACTIVE_MS) localeExpired = TRUE;
        }
        if (g_targets[i].target == 6) jackpot = 1;
        else if (g_targets[i].target == 2) jackpot = 2;
        else if (g_targets[i].target == 1) jackpot = 3;
        lastVal = g_targets[i].target;
    }
    g_lastValue = lastVal;
    g_localeDone = localeDone;
    g_localeExpired = localeExpired;
    if (jackpot == 1) LogMsg(L"你中奖了！扎昆守护着你！");
    if (jackpot == 2) LogMsg(L"龙飞走了，堡垒化了…");
    if (jackpot == 3) LogMsg(L"光源远征了…");
    LeaveCriticalSection(&g_patchCS);
}
static void TrayShow(void) { Shell_NotifyIconW(NIM_ADD, &g_nid); }
static void TrayHide(void) { Shell_NotifyIconW(NIM_DELETE, &g_nid); }

static LRESULT WINAPI OnCtlColor(HWND hwnd, HDC hdc, HWND child, int) {
    int id = GetDlgCtrlID(child);
    SetBkMode(hdc, TRANSPARENT);
    if (id == IDC_STATUS_LBL || id == IDC_BNET_LBL || id == IDC_HINT_LBL || id == IDC_TOP_LBL) {
        if (id == IDC_HINT_LBL) SetTextColor(hdc, g_hintColor);
        else if (id == IDC_TOP_LBL) SetTextColor(hdc, COL_MUTED);
        else SetTextColor(hdc, COL_TEXT);
        return (LRESULT)g_brBG;
    }
    if (id == IDC_CHAOS) {
        SetTextColor(hdc, COL_TEXT);
        return (LRESULT)g_brBG;
    }
    return DefWindowProcW(hwnd, WM_CTLCOLORBTN, (WPARAM)hdc, (LPARAM)child);
}
static COLORREF g_bnetColor = COL_GRAY, g_statusColor = COL_GRAY;
static BOOL g_btnHover = FALSE;
static void SetDot(HWND dot, COLORREF *store, COLORREF c) {
    if (*store == c) return;
    *store = c;
    InvalidateRect(dot, NULL, TRUE);
}
static void SetTextIfChanged(HWND h, const wchar_t *s) {
    wchar_t cur[256];
    GetWindowTextW(h, cur, 256);
    if (wcscmp(cur, s) != 0) SetWindowTextW(h, s);
}
// 不做运行期校验：补丁只在进程启动后的 2 分钟窗口内有效，
// 窗口外的进程完全放手，只保留新进程监视。
static DWORD WINAPI PollThread(LPVOID) {
    while (g_thrRunning) {
        PatchAll();
        Sleep(500);
    }
    return 0;
}
// 取运行中 Wow 的区域（portal）：返回 TRUE 表示需要反和谐（portal=CN 或读取失败），
// 非 CN 时把 portal 名写入 out（状态栏显示“US 服无需反和谐”这类文案）。
static BOOL GetRunningPortal(wchar_t *out, size_t cap) {
    out[0] = 0;
    DWORD pids[16];
    int n = FindProcesses(IsWowName, pids, 16);
    for (int i = 0; i < n; i++) {
        wchar_t path[1024], portal[32] = L"";
        if (!GetProcessPath(pids[i], path, 1024)) continue;
        ClientKind kind = KindFromPath(path);
        if (!OffReady(OffForKind(kind))) continue;  // 未配置偏移的客户端不参与状态判断
        if (!ReadWtfPortal(path, portal, 32)) return TRUE;
        if (!out[0]) { wcsncpy(out, portal, cap - 1); out[cap - 1] = 0; }
        if (_wcsicmp(portal, L"CN") == 0) return TRUE;
    }
    return FALSE;
}
static const wchar_t *AntiStateText(LONG st) {
    if (st == 3) return L"非国服无需反和谐";
    if (st == 4) return L"反和谐未适配";
    if (st == 5) return L"反和谐已过窗口";
    return L"反和谐";
}
static void UpdateUI(void) {
    if (!g_hwnd) return;
    // 进程快照 + WTF 读取每 5 秒一次即可，窗口刷新由 1 秒 timer 驱动
    static ULONGLONG lastProbe = 0;
    static BOOL bnetCached = FALSE, antiCached = TRUE;
    static wchar_t portalCached[32] = L"";
    ULONGLONG probeNow = GetTickCount64();
    if (probeNow - lastProbe >= 5000) {
        lastProbe = probeNow;
        bnetCached = BattleNetRunning();
        portalCached[0] = 0;
        antiCached = GetRunningPortal(portalCached, 32);
    }
    BOOL bnet = bnetCached;
    SetTextIfChanged(g_lblBnet, bnet ? L"战网：运行中" : L"战网：未运行");
    SetDot(g_dotBnet, &g_bnetColor, bnet ? COL_GREEN : COL_GRAY);
    // 经典系必须从战网启动：按钮画成禁用样式（左键点会弹提示），但保持窗口
    // 启用——真禁用会让右键切换客户端的菜单也收不到鼠标消息，直接锁死。
    BOOL classicTarget = IsClassicFamily(g_launchTarget);
    if (classicTarget) {
        SetTextIfChanged(g_lblHint, L"请从战网启动（版本在战网启动器里选择）");
        g_hintColor = COL_GOLD;
    } else if (bnet) {
        SetTextIfChanged(g_lblHint, L"多开/重开后若未生效，请反馈");
        g_hintColor = COL_GOLD;
    } else {
        SetTextIfChanged(g_lblHint, L"⚠ 战网未运行，仅可查看登录界面");
        g_hintColor = COL_ORANGE;
    }
    if (g_gameRunning) {
        BOOL anti = antiCached;
        wchar_t *portal = portalCached;
        wchar_t noAnti[48] = L"非国服无需反和谐";
        if (!anti && portal[0])
            swprintf(noAnti, 48, L"%ls 服无需反和谐", portal);
        BOOL did = FALSE;
        wchar_t buf[128];
        if (g_retailRunning) {
            LONG st = g_kindAnti[CK_RETAIL];
            BOOL antiBad = anti && (st == 3 || st == 4 || st == 5);
            BOOL locale = g_localeDone;
            const wchar_t *antiText = anti ? (antiBad ? AntiStateText(st) : L"反和谐") : noAnti;
            const wchar_t *head = locale ? L"已生效"
                                 : (g_localeExpired ? L"已过处理窗口" : L"处理中");
            swprintf(buf, 128, L"%ls · %ls → %d.0 · %ls", head,
                     ChaosChecked() ? L"混乱模式" : L"载入界面版本",
                     g_lastValue + 1, antiText);
            SetTextIfChanged(g_lblStatus, buf);
            did = locale && (anti ? !antiBad : TRUE);
        } else if (g_retailAny) {
            // 正式服但 textLocale 不是 zhCN：只做反和谐，载入界面跟着语言走不用管
            LONG st = g_kindAnti[CK_RETAIL];
            if (!anti) {
                swprintf(buf, 128, L"游戏运行中 · %ls", noAnti);
                SetTextIfChanged(g_lblStatus, buf);
            } else if (st == 3 || st == 4 || st == 5) {
                swprintf(buf, 128, L"游戏运行中 · %ls（正式服）", AntiStateText(st));
                SetTextIfChanged(g_lblStatus, buf);
            } else {
                SetTextIfChanged(g_lblStatus, L"已生效 · 反和谐（正式服）");
                did = TRUE;
            }
        } else if (g_otherClient) {
            LONG st = (LONG)g_kindAnti[g_otherKind];
            if (!g_otherReady) {
                SetTextIfChanged(g_lblStatus, L"游戏运行中 · 该客户端尚未适配");
            } else {
                const ClientMeta *cm = MetaForKind((ClientKind)g_otherKind);
                const wchar_t *label = cm ? cm->label : L"客户端";
                if (!anti) {
                    swprintf(buf, 128, L"游戏运行中 · %ls · %ls", label, noAnti);
                    SetTextIfChanged(g_lblStatus, buf);
                } else if (st == 3 || st == 4 || st == 5) {
                    swprintf(buf, 128, L"游戏运行中 · %ls · %ls", label, AntiStateText(st));
                    SetTextIfChanged(g_lblStatus, buf);
                } else {
                    swprintf(buf, 128, L"已生效 · 反和谐（%ls）", label);
                    SetTextIfChanged(g_lblStatus, buf);
                    did = TRUE;
                }
            }
        } else {
            LONG st = g_kindAnti[CK_FOREVER];
            if (!anti) {
                swprintf(buf, 128, L"游戏运行中 · %ls（无限服）", noAnti);
                SetTextIfChanged(g_lblStatus, buf);
            } else if (st == 3 || st == 4 || st == 5) {
                swprintf(buf, 128, L"游戏运行中 · %ls（无限服）", AntiStateText(st));
                SetTextIfChanged(g_lblStatus, buf);
            } else {
                SetTextIfChanged(g_lblStatus, L"已生效 · 反和谐（无限服）");
                did = TRUE;
            }
        }
        SetDot(g_dotStatus, &g_statusColor, did ? COL_GREEN : COL_GRAY);
    } else {
        SetTextIfChanged(g_lblStatus, L"等待游戏启动…");
        SetDot(g_dotStatus, &g_statusColor, COL_GRAY);
    }
}

static void OpenLogWindow(void);
static void HandleKey(const wchar_t *k) {
    if (g_logOpen) return;
    static const wchar_t *KEY_WANT = L"uuddlrlrba";
    static const wchar_t *WORD_WANT = L"whosyourdaddy";
    BOOL isDir = (_wcsicmp(k, L"up") == 0 || _wcsicmp(k, L"down") == 0 ||
                  _wcsicmp(k, L"left") == 0 || _wcsicmp(k, L"right") == 0);
    if (isDir) {
        g_keyBuf[g_keyBufLen++] = k[0];
        if (g_keyBufLen > 10) { memmove(g_keyBuf, g_keyBuf + 1, 10 * sizeof(wchar_t)); g_keyBufLen = 10; }

        if (wcsncmp(g_keyBuf, KEY_WANT, g_keyBufLen) != 0) g_keyBufLen = 0;
        if (g_keyBufLen == 10 && wcsncmp(g_keyBuf, KEY_WANT, 10) == 0) {
            g_keyBufLen = 0; g_wordBufLen = 0;
            OpenLogWindow();
        }
        g_wordBufLen = 0;
    } else {
        if (k[0] == L'b' || k[0] == L'a') {
            g_keyBuf[g_keyBufLen++] = k[0];
            if (g_keyBufLen > 10) { memmove(g_keyBuf, g_keyBuf + 1, 10 * sizeof(wchar_t)); g_keyBufLen = 10; }
            if (wcsncmp(g_keyBuf, KEY_WANT, g_keyBufLen) != 0) g_keyBufLen = 0;
            if (g_keyBufLen == 10 && wcsncmp(g_keyBuf, KEY_WANT, 10) == 0) {
                g_keyBufLen = 0; g_wordBufLen = 0;
                OpenLogWindow();
                return;
            }
        } else {
            g_keyBufLen = 0;
        }
        g_wordBuf[g_wordBufLen++] = k[0];
        if (g_wordBufLen > 13) { memmove(g_wordBuf, g_wordBuf + 1, 13 * sizeof(wchar_t)); g_wordBufLen = 13; }

        if (_wcsnicmp(g_wordBuf, WORD_WANT, g_wordBufLen) != 0) g_wordBufLen = 0;
        if (g_wordBufLen == 13 && _wcsicmp(g_wordBuf, WORD_WANT) == 0) {
            g_keyBufLen = 0; g_wordBufLen = 0;
            OpenLogWindow();
        }
    }
}

static HWND g_logEdit;
static wchar_t *BuildLogText(void) {
    EnterCriticalSection(&g_logCS);
    wchar_t *all = malloc(((size_t)g_logCount * 170 + 8) * sizeof(wchar_t));
    if (all) {
        all[0] = 0;
        for (int i = 0; i < g_logCount; i++) {
            wcscat(all, g_logBuf[(g_logStart + i) % 64]);
            wcscat(all, L"\r\n");
        }
    }
    LeaveCriticalSection(&g_logCS);
    return all;
}
static void OpenLogWindow(void) {
    if (g_logOpen) return;
    g_logOpen = TRUE;
    g_hwndLog = CreateWindowExW(0, L"CNWoWPatcherLog", L"CN-WoW Patcher · Log",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MAXIMIZEBOX | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, 675, 525, NULL, NULL, GetModuleHandleW(NULL), NULL);
    {
        HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
        if (dwm) {
            HRESULT (WINAPI *dwa)(HWND, DWORD, const void*, DWORD) =
                (HRESULT(WINAPI*)(HWND,DWORD,const void*,DWORD))(void*)GetProcAddress(dwm, "DwmSetWindowAttribute");
            if (dwa) {
                int pref = 2;
                dwa(g_hwndLog, 33, &pref, sizeof(pref));
            }
            FreeLibrary(dwm);
        }
    }
    RECT cr; GetClientRect(g_hwndLog, &cr);
    g_logEdit = CreateWindowExW(0, L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_READONLY | WS_VSCROLL,
        0, 0, cr.right, cr.bottom, g_hwndLog, NULL, GetModuleHandleW(NULL), NULL);
    SendMessageW(g_logEdit, WM_SETFONT, (WPARAM)g_fontMono, TRUE);

    RECT r; GetWindowRect(g_hwnd, &r);
    SetWindowPos(g_hwndLog, NULL, r.right + 8, r.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    ShowWindow(g_hwndLog, SW_SHOW);

    wchar_t *all = BuildLogText();
    if (all) { SetWindowTextW(g_logEdit, all); free(all); }
    LogMsg(L"秘籍生效！Log 模式开启");
}

static void RefreshLog(void) {
    wchar_t *all = BuildLogText();
    if (all) { SetWindowTextW(g_logEdit, all); free(all); }
    SendMessageW(g_logEdit, EM_SETSEL, -1, -1);
}

static void ShowChaosMenu(HWND h);
static void ShowLaunchMenu(HWND h);

static LRESULT CALLBACK FwdProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    WNDPROC old = (WNDPROC)GetPropW(h, L"OLDPROC");
    if (h == g_chkChaos && (m == WM_RBUTTONUP || m == WM_CONTEXTMENU)) {
        ShowChaosMenu(h);
        return 0;
    }
    if (h == g_btnStart) {
        if (m == WM_RBUTTONUP || m == WM_CONTEXTMENU) {
            ShowLaunchMenu(h);
            return 0;
        }
        if (m == WM_MOUSEMOVE) {
            if (!g_btnHover) {
                g_btnHover = TRUE;
                TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, h, 0 };
                TrackMouseEvent(&tme);
                InvalidateRect(h, NULL, TRUE);
            }
        } else if (m == WM_MOUSELEAVE) {
            if (g_btnHover) {
                g_btnHover = FALSE;
                InvalidateRect(h, NULL, TRUE);
            }
        }
    }
    if ((m == WM_CHAR || m == WM_KEYDOWN) && g_hwnd && !g_logOpen)
        SendMessageW(g_hwnd, m, w, l);
    return CallWindowProcW(old, h, m, w, l);
}
static void Subclass(HWND ctl) {
    WNDPROC old = (WNDPROC)SetWindowLongPtrW(ctl, GWLP_WNDPROC, (LONG_PTR)FwdProc);
    SetPropW(ctl, L"OLDPROC", (HANDLE)old);
}

static void UpdateChaosLabel(void) {
    if (!ChaosChecked() || g_chaosFixed < 1 || g_chaosFixed > 12) {
        SetWindowTextW(g_chkChaos, L"混乱模式");
    } else {
        wchar_t label[16];
        swprintf(label, 16, L"%d.0", g_chaosFixed);
        SetWindowTextW(g_chkChaos, label);
    }
}
static void ApplyChaosSelection(int id) {
    if (id == IDM_CHAOS_RANDOM) {
        g_chaosFixed = 0;
    } else if (id > IDM_CHAOS_RANDOM && id <= IDM_CHAOS_RANDOM + 12) {
        g_chaosFixed = id - IDM_CHAOS_RANDOM;
    } else {
        return;
    }
    SendMessageW(g_chkChaos, BM_SETCHECK, BST_CHECKED, 0);
    g_chaosOn = TRUE;
    UpdateChaosLabel();
    RecordMode();
}
static void ShowChaosMenu(HWND h) {
    (void)h;
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    UINT flags = MF_STRING | (g_chaosFixed == 0 ? MF_CHECKED : 0);
    AppendMenuW(menu, flags, IDM_CHAOS_RANDOM, L"混乱模式");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    for (int n = 1; n <= 12; n++) {
        wchar_t label[16];
        swprintf(label, 16, L"%d.0", n);
        UINT f = MF_STRING | (g_chaosFixed == n ? MF_CHECKED : 0);
        AppendMenuW(menu, f, IDM_CHAOS_RANDOM + n, label);
    }
    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(g_hwnd);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hwnd, NULL);
    DestroyMenu(menu);
}

static BOOL FindBattleNetPath(wchar_t *out, int cap) {
    DWORD pids[16];
    int n = FindProcesses(IsBnetName, pids, 16);
    for (int i = 0; i < n; i++) {
        if (GetProcessPath(pids[i], out, cap) && GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES) return TRUE;
    }
    const wchar_t *cand[] = {
        L"C:\\Program Files (x86)\\Battle.net\\Battle.net.exe",
        L"C:\\Program Files\\Battle.net\\Battle.net.exe",
    };
    for (int i = 0; i < 2; i++) {
        if (GetFileAttributesW(cand[i]) != INVALID_FILE_ATTRIBUTES) { wcsncpy(out, cand[i], cap - 1); out[cap - 1] = 0; return TRUE; }
    }
    return FALSE;
}
// 走战网的命令行启动（--exec="launch <product>"，带登录会话）。
// 成功返回 TRUE；战网不存在或启动失败返回 FALSE，由调用方回退直接启动。
static BOOL LaunchViaBattleNet(const wchar_t *product, const wchar_t *label) {
    wchar_t bn[1024];
    if (!FindBattleNetPath(bn, 1024)) return FALSE;
    wchar_t cmd[1200];
    swprintf(cmd, 1200, L"\"%ls\" --exec=\"launch %ls\"", bn, product);
    STARTUPINFOW si;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi;
    if (CreateProcessW(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
        LogMsg(L"已通过战网启动%ls", label);
        return TRUE;
    }
    LogMsg(L"战网启动失败，回退直接启动");
    return FALSE;
}
static void LaunchGameEx(const wchar_t *path, const wchar_t *label) {
    if (path[0] == 0) {
        MessageBoxW(g_hwnd, L"找不到游戏，请先启动一次游戏。\n（未检测到运行中的 Wow.exe，注册表也无安装记录）", L"错误", MB_ICONWARNING);
        return;
    }
    int launchTarget = TargetForMode();
    wchar_t cmd[1100];
    swprintf(cmd, 1100, L"\"%ls\"", path);
    wchar_t dir[1024]; wcscpy(dir, path);
    wchar_t *slash = wcsrchr(dir, L'\\'); if (slash) *slash = 0;
    STARTUPINFOW si;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi;
    if (CreateProcessW(NULL, cmd, NULL, NULL, FALSE, 0, NULL, dir, &si, &pi)) {
        EnterCriticalSection(&g_patchCS);
        if (g_pendingN < MAX_PROC) {
            g_pending[g_pendingN].pid = pi.dwProcessId;
            g_pending[g_pendingN].target = launchTarget;
            g_pending[g_pendingN].time = GetTickCount64();
            g_pendingN++;
        }
        LeaveCriticalSection(&g_patchCS);
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
        LogMsg(L"启动%ls: %ls", label, path);
    } else {
        MessageBoxW(g_hwnd, L"启动失败", L"错误", MB_ICONERROR);
    }
}
static void LaunchGame(void) {
    DetectWowPath();
    // 正式服优先走战网 --exec（带登录会话）；注意产品名是首字母大写的 WoW，
    // 小写 wow 不会被战网识别（实测只会打开战网、不拉游戏）。
    if (LaunchViaBattleNet(L"WoW", L"正式服")) return;
    LaunchGameEx(g_wowPath, L"正式服");
}
static void LaunchClient(ClientKind kind) {
    const ClientMeta *cm = MetaForKind(kind);
    if (!cm) return;
    if (kind == CK_RETAIL) { LaunchGame(); return; }
    if (IsClassicFamily(kind)) {
        // 经典系共用 WoWC 启动名，它只切家族不启动具体版本，必须走战网界面
        MessageBoxW(g_hwnd, L"请从战网启动。\n\n具体版本在战网启动器里选择后，点「进入游戏」。", L"CN-WoW Patcher", MB_OK | MB_ICONINFORMATION);
        return;
    }
    wchar_t path[1024] = L"";
    if (kind == CK_FOREVER) {
        DetectWowPathForever();
        wcscpy(path, g_wowPathForever);
    } else {
        DetectClientPath(kind, path, 1024);
    }
    // 已实测过战网启动名的客户端（无限服 WoWF）走 --exec，带登录会话；
    // 其余产品名未验证，写错会静默失败，直接拉起 exe 更可靠。
    if (cm->bnLaunch && LaunchViaBattleNet(cm->bnLaunch, cm->label)) return;
    if (!path[0]) {
        wchar_t msg[256];
        swprintf(msg, 256, L"找不到%ls，请先启动一次游戏。", cm->label);
        MessageBoxW(g_hwnd, msg, L"错误", MB_ICONWARNING);
        return;
    }
    LaunchGameEx(path, cm->label);
}
static void ShowLaunchMenu(HWND h) {
    POINT pt;
    GetCursorPos(&pt);
    HMENU m = CreatePopupMenu();
    int count = (int)(sizeof(g_metaClients) / sizeof(g_metaClients[0]));
    for (int i = 0; i < count; i++) {
        const ClientMeta *cm = &g_metaClients[i];
        // 已适配的始终显示；其余只在 ini 里填好 4 个 RVA 后出现
        if (!cm->always && !OffReady(OffForKind(cm->kind))) continue;
        UINT f = MF_STRING;
        if ((ClientKind)g_launchTarget == cm->kind) f |= MF_CHECKED;
        AppendMenuW(m, f, IDM_LAUNCH_BASE + i, cm->label);
    }
    SetForegroundWindow(g_hwnd);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hwnd, NULL);
    DestroyMenu(m);
    if (cmd >= IDM_LAUNCH_BASE && cmd < IDM_LAUNCH_BASE + count) {
        ClientKind k = g_metaClients[cmd - IDM_LAUNCH_BASE].kind;
        g_launchTarget = k;
        ShowWindow(g_chkChaos, k == CK_RETAIL ? SW_SHOW : SW_HIDE);
        InvalidateRect(g_btnStart, NULL, TRUE);
    }
}

static LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        g_hwnd = hwnd;
        g_brBG = CreateSolidBrush(COL_BG);
        g_brPanel = CreateSolidBrush(COL_PANEL);
        g_fontUI = CreateFontW(-21, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_fontTitle = CreateFontW(-24, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_fontSmall = CreateFontW(-18, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_fontMono = CreateFontW(-20, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");

        RECT cr;
        GetClientRect(hwnd, &cr);
        int W = cr.right;


        CreateWindowExW(0, L"STATIC", L"通过战网或点击下面按钮启动游戏",
            WS_CHILD | WS_VISIBLE | SS_CENTER, 0, 21, W, 30, hwnd, (HMENU)IDC_TOP_LBL, NULL, NULL);
        HWND topLbl = GetDlgItem(hwnd, IDC_TOP_LBL);
        SendMessageW(topLbl, WM_SETFONT, (WPARAM)g_fontSmall, TRUE);


        g_dotBnet = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_OWNERDRAW,
            30, 75, 18, 18, hwnd, (HMENU)IDC_BNET_DOT, NULL, NULL);
        g_lblBnet = CreateWindowExW(0, L"STATIC", L"战网：检测中…", WS_CHILD | WS_VISIBLE,
            60, 69, 300, 30, hwnd, (HMENU)IDC_BNET_LBL, NULL, NULL);
        SendMessageW(g_lblBnet, WM_SETFONT, (WPARAM)g_fontUI, TRUE);


        int bx = (W - 600) / 2;
        if (bx < 10) bx = 10;
        g_btnStart = CreateWindowExW(0, L"BUTTON", L"▶  进入游戏",
            WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, bx, 114, 600, 69, hwnd, (HMENU)IDC_START_BTN, NULL, NULL);
        SendMessageW(g_btnStart, WM_SETFONT, (WPARAM)g_fontTitle, TRUE);
        SetClassLongPtrW(g_btnStart, GCLP_HCURSOR, (LONG_PTR)LoadCursorW(NULL, IDC_HAND));


        g_dotStatus = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_OWNERDRAW,
            30, 207, 18, 18, hwnd, (HMENU)IDC_STATUS_DOT, NULL, NULL);
        g_lblStatus = CreateWindowExW(0, L"STATIC", L"等待游戏启动…", WS_CHILD | WS_VISIBLE,
            60, 201, 600, 30, hwnd, (HMENU)IDC_STATUS_LBL, NULL, NULL);
        SendMessageW(g_lblStatus, WM_SETFONT, (WPARAM)g_fontUI, TRUE);


        {
            HDC hdc = GetDC(g_btnStart);
            HFONT old = (HFONT)SelectObject(hdc, g_fontUI);
            SIZE sz;
            wchar_t chkText[] = L"混乱模式";
            GetTextExtentPoint32W(hdc, chkText, 4, &sz);
            SelectObject(hdc, old);
            ReleaseDC(g_btnStart, hdc);
            int cw = sz.cx + 30;
            g_chkChaos = CreateWindowExW(0, L"BUTTON", L"混乱模式",
                WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, bx + 600 - cw, 292, cw, 33, hwnd, (HMENU)IDC_CHAOS, NULL, NULL);
        }

        SendMessageW(g_chkChaos, WM_SETFONT, (WPARAM)g_fontUI, TRUE);
        Subclass(g_chkChaos);
        Subclass(g_btnStart);


        g_lblHint = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE,
            30, 296, W - 184 - 40, 26, hwnd, (HMENU)IDC_HINT_LBL, NULL, NULL);
        SendMessageW(g_lblHint, WM_SETFONT, (WPARAM)g_fontUI, TRUE);


        memset(&g_nid, 0, sizeof(g_nid));
        g_nid.cbSize = sizeof(g_nid);
        g_nid.hWnd = hwnd;
        g_nid.uID = 1;
        g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
        g_nid.uCallbackMessage = WM_TRAYICON;
        g_nid.hIcon = LoadIconW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(1));
        wcscpy(g_nid.szTip, L"CN-WoW Patcher   " APP_VER L"   Author: " APP_AUTH);

        {
            HICON hIcon = LoadIconW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(1));
            SendMessageW(hwnd, WM_SETICON, ICON_BIG, (LPARAM)hIcon);
            SendMessageW(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)hIcon);
        }
        InitializeCriticalSection(&g_logCS);
        InitializeCriticalSection(&g_patchCS);
        InitializeCriticalSection(&g_pinCS);
        RecordMode();
        CreateThread(NULL, 0, PollThread, NULL, 0, NULL);
        CreateThread(NULL, 0, UncensorWatchThread, NULL, 0, NULL);
        SetTimer(hwnd, 1, 1000, NULL);
        return 0;
    }
    case WM_ERASEBKGND:
        if (g_brBG) {
            RECT r; GetClientRect(hwnd, &r);
            FillRect((HDC)wp, &r, g_brBG);
            return 1;
        }
        break;
    case WM_DRAWITEM: {
        DRAWITEMSTRUCT *di = (DRAWITEMSTRUCT*)lp;
        if (di->CtlType == ODT_BUTTON && di->CtlID == IDC_START_BTN) {
            HDC hdc = di->hDC;
            RECT r = di->rcItem;
            // 经典系：按钮画成禁用样式（Windows 层面仍启用，右键菜单才能用）
            BOOL disabled = IsClassicFamily(g_launchTarget) || (di->itemState & ODS_DISABLED) != 0;
            BOOL down = !disabled && (di->itemState & ODS_SELECTED) != 0;
            HBRUSH br = CreateSolidBrush(disabled ? COL_PANEL : (down ? COL_ACCENT_H : (g_btnHover ? COL_ACCENT_HV : COL_ACCENT)));
            FillRect(hdc, &r, br);
            DeleteObject(br);
            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, disabled ? COL_MUTED : RGB(255,255,255));
            const ClientMeta *lcm = MetaForKind(g_launchTarget);
            wchar_t btnText[96];
            swprintf(btnText, 96, L"▶  进入游戏（%ls）", lcm ? lcm->label : L"正式服");
            DrawTextW(hdc, btnText, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            return TRUE;
        }
        if (di->CtlType == ODT_STATIC && (di->CtlID == IDC_BNET_DOT || di->CtlID == IDC_STATUS_DOT)) {
            HDC hdc = di->hDC;
            RECT r = di->rcItem;
            COLORREF c = (di->CtlID == IDC_BNET_DOT) ? g_bnetColor : g_statusColor;
            HBRUSH bg = CreateSolidBrush(COL_BG);
            FillRect(hdc, &r, bg);
            DeleteObject(bg);
            HBRUSH br = CreateSolidBrush(c);
            HPEN pen = CreatePen(PS_NULL, 0, 0);
            HGDIOBJ ob = SelectObject(hdc, br);
            HGDIOBJ op = SelectObject(hdc, pen);
            Ellipse(hdc, r.left, r.top, r.right, r.bottom);
            SelectObject(hdc, ob);
            SelectObject(hdc, op);
            DeleteObject(br);
            DeleteObject(pen);
            return TRUE;
        }
        break;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
        return (LRESULT)OnCtlColor(hwnd, (HDC)wp, (HWND)lp, msg);
    case WM_TIMER:
        UpdateUI();
        return 0;
    case WM_PATCH_DONE:
        UpdateUI();
        return 0;
    case WM_COMMAND:
        if (LOWORD(wp) == IDC_START_BTN) {
            LaunchClient(g_launchTarget);
            return 0;
        }
        if (LOWORD(wp) == IDC_CHAOS) {
            g_chaosOn = (SendMessageW(g_chkChaos, BM_GETCHECK, 0, 0) == BST_CHECKED);
            UpdateChaosLabel();
            RecordMode();
            return 0;
        }
        if (LOWORD(wp) >= IDM_CHAOS_RANDOM && LOWORD(wp) <= IDM_CHAOS_RANDOM + 12) {
            ApplyChaosSelection(LOWORD(wp));
            return 0;
        }
        return 0;
    case WM_KEYDOWN: {

        const wchar_t *k = NULL;
        switch (wp) {
            case VK_UP: k = L"up"; break;
            case VK_DOWN: k = L"down"; break;
            case VK_LEFT: k = L"left"; break;
            case VK_RIGHT: k = L"right"; break;
        }
        if (k) HandleKey(k);
        return 0;
    }
    case WM_CHAR: {
        wchar_t c = (wchar_t)wp;
        if ((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z')) {
            wchar_t buf[2] = { towlower(c), 0 };
            HandleKey(buf);
        }
        return 0;
    }
    case WM_ACTIVATE:

        if (LOWORD(wp) != WA_INACTIVE) SetFocus(hwnd);
        return 0;
    case WM_LBUTTONDOWN:

        SetFocus(hwnd);
        break;
    case WM_GETMINMAXINFO: {
        MINMAXINFO *mmi = (MINMAXINFO*)lp;
        mmi->ptMinTrackSize.x = 700; mmi->ptMinTrackSize.y = 380;
        return 0;
    }
    case WM_TRAYICON:
        if (LOWORD(lp) == WM_RBUTTONUP) {
            HMENU menu = CreatePopupMenu();
            AppendMenuW(menu, MF_STRING, 1, L"显示窗口");
            AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
            AppendMenuW(menu, MF_STRING, 2, L"彻底退出");
            POINT pt; GetCursorPos(&pt);
            SetForegroundWindow(hwnd);
            int r = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, NULL);
            DestroyMenu(menu);
            if (r == 1) { ShowWindow(hwnd, SW_SHOW); SetForegroundWindow(hwnd); TrayHide(); }
            else if (r == 2) { DestroyWindow(hwnd); }
        } else if (LOWORD(lp) == WM_LBUTTONDBLCLK) {
            ShowWindow(hwnd, SW_SHOW); SetForegroundWindow(hwnd); TrayHide();
        }
        return 0;
    case WM_CLOSE:

        ShowWindow(hwnd, SW_HIDE);
        TrayShow();
        return 0;
    case WM_DESTROY:
        g_thrRunning = FALSE;
        TrayHide();
        DeleteCriticalSection(&g_logCS);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK LogWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_ERASEBKGND:
        if (g_brPanel) {
            RECT r; GetClientRect(hwnd, &r);
            FillRect((HDC)wp, &r, g_brPanel);
            return 1;
        }
        break;
    case WM_CTLCOLOREDIT: {
        HDC hdc = (HDC)wp;
        SetBkColor(hdc, COL_PANEL);
        SetTextColor(hdc, COL_TEXT);
        return (LRESULT)g_brPanel;
    }
    case WM_APP_LOG:
        RefreshLog();
        return 0;
    case WM_SIZE:
        if (g_logEdit) {
            RECT cr; GetClientRect(hwnd, &cr);
            MoveWindow(g_logEdit, 0, 0, cr.right, cr.bottom, TRUE);
        }
        return 0;
    case WM_CLOSE:
        g_logOpen = FALSE;
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        g_hwndLog = NULL;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int) {

    HMODULE u32 = GetModuleHandleW(L"user32.dll");
    if (u32) {
        BOOL (WINAPI *sda)(void*) = (BOOL(WINAPI*)(void*))(void*)GetProcAddress(u32, "SetProcessDpiAwarenessContext");
        if (sda) sda((void*)-4);
    }
    srand((unsigned)time(NULL) ^ GetCurrentProcessId());
    LoadOffsets();

    WNDCLASSW wc = {0};
    wc.lpfnWndProc = MainWndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = L"CNWoWPatcherMain";
    RegisterClassW(&wc);

    WNDCLASSW wc2 = {0};
    wc2.lpfnWndProc = LogWndProc;
    wc2.hInstance = hInst;
    wc2.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc2.lpszClassName = L"CNWoWPatcherLog";
    RegisterClassW(&wc2);

    HWND hwnd = CreateWindowExW(0, L"CNWoWPatcherMain", L"CN-WoW Patcher   " APP_VER L"   Author: " APP_AUTH,
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, 720, 400, NULL, NULL, hInst, NULL);
    if (!hwnd) return 0;
    {
        HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
        if (dwm) {
            HRESULT (WINAPI *dwa)(HWND, DWORD, const void*, DWORD) =
                (HRESULT(WINAPI*)(HWND,DWORD,const void*,DWORD))(void*)GetProcAddress(dwm, "DwmSetWindowAttribute");
            if (dwa) {
                int pref = 2;
                dwa(hwnd, 33, &pref, sizeof(pref));
            }
            FreeLibrary(dwm);
        }
    }
    ShowWindow(hwnd, SW_SHOW);

    {
        int sw = GetSystemMetrics(SM_CXSCREEN);
        int sh = GetSystemMetrics(SM_CYSCREEN);
        RECT wr;
        GetWindowRect(hwnd, &wr);
        int w = wr.right - wr.left, h = wr.bottom - wr.top;
        SetWindowPos(hwnd, NULL, (sw - w) / 2, (sh - h) / 2, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    }

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return (int)msg.wParam;
}
