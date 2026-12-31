/*
 * CN-WoW Patcher - 单文件 Win32 客户端内存补丁
 *
 * 代码分区（按文件中的出现顺序）：
 *   [01] 构建配置、常量与全局状态
 *   [02] 基础工具
 *   [03] 进程识别、状态与日志
 *   [04] 载入界面扫描（DB2 Locale）
 *   [05] 客户端偏移表与运行日志
 *   [06] INI 配置与持久化
 *   [07] 首次运行时扫描偏移
 *   [08] 载入界面 DB2Storage 锚点
 *   [09] 反和谐运行时基础：写入、服务对象归一化与探测
 *   [10] 进程内注入
 *   [11] 主流程：PIN、写线程与进程监视（核心）
 *   [12] 托盘、状态显示与窗口（GUI）
 *   [13] 程序入口
 *
 * 说明：本文件保持单文件构建；tests/selftest.c 直接 include 本文件。
 */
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
#include <shlobj.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <math.h>
#include <time.h>
#if defined(_M_X64) || defined(__x86_64__)
#include <emmintrin.h>
#if defined(_MSC_VER)
#include <intrin.h>
#endif
#define CNWOW_SSE2 1
#endif

#ifndef min
#define min(a, b) ((a) < (b) ? (a) : (b))
#endif

#ifdef _MSC_VER
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "kernel32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "shell32.lib")
#endif

// ============================================================================
// [01] 构建配置、常量与全局状态
// ============================================================================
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
#define APP_VER  L"v1.48.0"

#define IDC_START_BTN  1003
#define IDC_STATUS_DOT 1004
#define IDC_STATUS_LBL 1005
#define IDC_CHAOS      1006
#define IDC_HINT_LBL   1007
#define IDC_TOP_LBL    1008
#define IDC_LOG_COPY   1009
#define IDM_CHAOS_RANDOM 2000
#define IDM_FEEDBACK_GITHUB 2100
#define IDM_FEEDBACK_QQ     2101
#define IDM_FEEDBACK_LOG    2102
#define IDM_INJECT_TOGGLE   2103
#define IDM_EXIT_AFTER_GAME 2104
#define EXIT_AFTER_GAME_SECS 120

#define WM_TRAYICON  (WM_APP + 1)
#define WM_APP_LOG   (WM_APP + 3)
#define WM_SHOW_EXISTING (WM_APP + 4)
#define WM_SHOW_TOAST (WM_APP + 5)
#define TIMER_TOAST_SLIDE 1
#define TIMER_TOAST_HIDE  2
#define TOAST_W 580
#define TOAST_H 104
enum { TOAST_INI_WARN, TOAST_OFFSETS_CAPTURED, TOAST_CLIENT_UPDATED,
       TOAST_QQ_COPIED, TOAST_QQ_FAILED, TOAST_ADMIN_REQUIRED, TOAST_INJECT_HINT,
       TOAST_INJECT_ON, TOAST_INJECT_OFF, TOAST_EXIT_ON, TOAST_EXIT_OFF, TOAST_SETTINGS_WARN,
       TOAST_INI_UNWRITABLE, TOAST_INI_UNREADABLE };
#define TIMER_SLIDE  2
#define TIMER_CLOSE  3
#define TIMER_BREATH 4
#define TIMER_EXIT   5
#define SLIDE_MAX    1000
#define SLIDE_EXIT   960
#define SLIDE_FADE   200
#define SLIDE_DRIFT  56
#define SLIDE_MARGIN 8
#define SLIDE_HANDLE_W 12
#define SLIDE_HANDLE_H 30
#define CLOSE_SECONDS 20
#define BREATH_CYCLE_MS 10000
#define BREATH_LIT_MS 8000

static HWND g_hwnd, g_hwndLog;
static HWND g_btnStart, g_lblStatus, g_dotStatus, g_chkChaos, g_lblHint, g_tipChaos, g_tipHint;
static HFONT g_fontUI, g_fontTitle, g_fontSmall, g_fontMono;
static HBRUSH g_brBG, g_brPanel;
static int g_dpi = 96;
static NOTIFYICONDATAW g_nid;
static volatile BOOL g_gameRunning = FALSE;
static BOOL g_logOpen = FALSE;
static BOOL g_logPending = FALSE; // Protected by g_logCS along with g_logOpen.
static CRITICAL_SECTION g_logCS;
static wchar_t g_logBuf[64][160];
static int g_logCount = 0;
static int g_logHead = 0;
static int g_logStart = 0;
static volatile BOOL g_thrRunning = TRUE;
static volatile BOOL g_chaosOn = FALSE;
static const wchar_t *kExpansionNames[] = {
    L"经典旧世", L"燃烧的远征", L"巫妖王之怒", L"大地的裂变",
    L"熊猫人之谜", L"德拉诺之王", L"军团再临", L"争霸艾泽拉斯",
    L"暗影国度", L"巨龙时代", L"地心之战", L"至暗之夜"
};
#define EXPANSION_COUNT ((int)(sizeof(kExpansionNames) / sizeof(kExpansionNames[0])))
#define CURRENT_EXPANSION (EXPANSION_COUNT - 1)
static volatile int g_chaosFixed = 0;       // 0 = 随机，1..EXPANSION_COUNT = 固定版本
static CRITICAL_SECTION g_patchCS;
static CRITICAL_SECTION g_pinCS;
static struct { ULONGLONG time; int fixed; BOOL chaos; } g_history[64];
static int g_historyN = 0;
static volatile LONG g_expansionRng = 0;

static int Dpi(int v) { return MulDiv(v, g_dpi, 96); }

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
static int RandomExpansion(void) {
    // InterlockedIncrement 让并发的多开线程也拿到不同序列；xorshift 做分散。
    unsigned int x = (unsigned int)InterlockedIncrement((volatile LONG*)&g_expansionRng);
    x ^= (unsigned int)(GetTickCount64() >> 7);
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return (int)(x % (unsigned int)EXPANSION_COUNT);
}
static int TargetFromMode(BOOL chaos, int fixed) {
    if (!chaos) return CURRENT_EXPANSION;
    if (fixed >= 1 && fixed <= EXPANSION_COUNT) return fixed - 1;
    return RandomExpansion();
}
static int TargetForProcess(ULONGLONG startTime) {
    // g_history/模式字段可能被 UI 线程写；在 patch 锁内快照，释放锁后再选值。
    BOOL chaos = FALSE, found = FALSE;
    int fixed = 0;
    EnterCriticalSection(&g_patchCS);
    for (int i = g_historyN - 1; i >= 0; i--) {
        if (g_history[i].time <= startTime) {
            chaos = g_history[i].chaos;
            fixed = g_history[i].fixed;
            found = TRUE;
            break;
        }
    }
    if (!found) {
        chaos = ChaosChecked();
        fixed = g_chaosFixed;
    }
    LeaveCriticalSection(&g_patchCS);
    return TargetFromMode(chaos, fixed);
}

// ============================================================================
// [02] 基础工具
// ============================================================================
// 12.1.7 Locale common_data 签名。
static const unsigned char RAW_CDE[24] = {
    0x06,0,0,0, 0x06,0,0,0, 0x09,0,0,0, 0x01,0,0,0,
    0x10,0,0,0, 0x01,0,0,0
};
static const unsigned char PAIR_65[8] = { 0x06,0,0,0, 0x05,0,0,0 };
static const unsigned char PAIR_84[8] = { 0x08,0,0,0, 0x04,0,0,0 };
static const unsigned char PAIR_91[8] = { 0x09,0,0,0, 0x01,0,0,0 };
static const unsigned char PAIR_161[8] = { 0x10,0,0,0, 0x01,0,0,0 };
static const unsigned char EMPTY8[8] = { 0xFE,0xFF,0xFF,0xFF, 0x00,0x00,0x00,0x00 };
#define RETAIL_WIDE_RADIUS 0x4000u
static const unsigned char SENTINEL[4] = { 0xFE,0xFF,0xFF,0xFF };

static int ContainsBytes(const unsigned char *hay, SIZE_T haylen, const unsigned char *needle, SIZE_T nlen) {
    if (nlen == 0 || haylen < nlen) return 0;
    for (SIZE_T i = 0; i + nlen <= haylen; i++) {
        if (memcmp(hay + i, needle, nlen) == 0) return 1;
    }
    return 0;
}

static int IsEmpty8(const unsigned char *p) {
    return memcmp(p, EMPTY8, 8) == 0;
}
// 64 字节 8 槽开放寻址表里只有 (6, 0..11) 一个有效项，其余 7 槽为空。
static int ExactB1TableAt(const unsigned char *buf, SIZE_T size, SIZE_T i) {
    int nextEmpty = (i + 16 <= size && IsEmpty8(buf + i + 8));
    int prevEmpty = (i >= 8 && IsEmpty8(buf + i - 8));
    if (!nextEmpty && !prevEmpty) return 0;
    for (int slot = 0; slot < 8; slot++) {
        SIZE_T lead = (SIZE_T)slot * 8;
        if (i < lead) continue;
        SIZE_T base = i - lead;
        if (base + 64 > size) continue;
        int ok = 1;
        for (int s = 0; s < 8; s++) {
            if (s == slot) continue;
            if (!IsEmpty8(buf + base + (SIZE_T)s * 8)) { ok = 0; break; }
        }
        if (ok) return 1;
    }
    return 0;
}
// 在 64 字节窗口里找 pair_a，附近再找 pair_b 和空槽。
static int HasHashPairCluster(const unsigned char *buf, SIZE_T lo, SIZE_T hi,
                              const unsigned char *pairA, const unsigned char *pairB) {
    if (hi < lo + 8) return 0;
    for (SIZE_T p = lo; p + 8 <= hi; p++) {
        if (buf[p] != pairA[0] || memcmp(buf + p, pairA, 8) != 0) continue;
        SIZE_T wlo = (p > lo + 56) ? p - 56 : lo;
        SIZE_T whi = (p + 64 < hi) ? p + 64 : hi;
        if (ContainsBytes(buf + wlo, whi - wlo, pairB, 8) &&
            ContainsBytes(buf + wlo, whi - wlo, EMPTY8, 8)) return 1;
    }
    return 0;
}

#define MAX_PROC 16
// 补丁窗口：进程启动后的前 10 秒满速盲写抢注册（注册在 ~759 ms，载入界面的
// 运行时表也在启动早期建立）；后 10 秒 50ms 低频补写。窗口结束后完全放手，
// 只保留新进程监视。若 SvcProbeThread 在窗口中回读确认 default 字节和
// CVar 服务三元组都已归零，会置 antiSettled：主/辅写线程提前退出。该提前
// 停止依赖“settled 后不会再回写”的实测假设，窗口剩余部分不再兜底。
#define PATCH_ACTIVE_MS 20000
#define PATCH_FULL_MS   10000
#define PIN_RETRY_MS    1000  // pin 线程失败退出后的重试间隔
// 单个客户端进程的硬上限：启动 2 分钟后不再读写它的内存（暴力/审查持续监视除外）。
// 唯一例外：patcher 启动时已在运行的进程，允许做一次只读状态重探测。
#define PROC_MAX_MS 120000
// ============================================================================
// [03] 进程识别、状态与日志
// ============================================================================
static FILETIME g_appStartFt;
static BOOL ProcExistedBeforeApp(ULONGLONG procStartFt) {
    ULONGLONG app = ((ULONGLONG)g_appStartFt.dwHighDateTime << 32) | g_appStartFt.dwLowDateTime;
    return procStartFt && app && procStartFt < app;
}
// 服务对象里 overrideArchive 数值三元组的默认偏移（12.x 布局）。
#define DEFAULT_SVC_VALUE_OFF 0x120
// 12.x 服务对象布局：名称 overrideArchive 从 +0x88 起，默认值三元组只能落在名称
// 之后、字符串槽 0x160 之前的 4 字节对齐位置，且前一槽（voff-8）是指向共享
// "1"/"0" 字面量的字符串视图。邻堆里同形的 (1.0f,1,1) 数据不算（曾把版本字符串
// 附近的假三元组扫成 voff=0x230 写进 ini）。
#define SVC_VOFF_MIN 0x98
#define SVC_VOFF_MAX 0x154
static ULONGLONG LocaleScanWindowMs(void);
static ULONGLONG ProcAgeMsFromFt(ULONGLONG startFt);
static struct {
    DWORD pid;
    ULONGLONG startTime;
    int target;
    BOOL parsedDone;
    BOOL t2Scan;
    BOOL anchorRun;
    volatile LONG cancel;
} g_targets[MAX_PROC];
static int g_targetCount = 0;
static DWORD g_done[MAX_PROC];
typedef struct {
    DWORD pid;
    ULONGLONG start;
    BOOL active;          // pin 线程正在运行（防止重试叠加出多条写线程）
    ULONGLONG lastTry;    // 上次起线程的 tick，失败退出后按 PIN_RETRY_MS 节流重试
    int kind;       // ClientKind，-1 未知
    int vLocale;    // 0 处理中，1 通过，2 值不对，3 未读回，4 不适用，5 写入失败
    int vDefault;   // 同上
    int vCvar;      // 同上
    int vViolence;     // 0 处理中，1 通过，2 值不对，3 未读回，4 不适用
    int antiState;  // 0 处理中，1 适用，2 非国服，3 跳过/失败
    int antiCode;   // 2已抓取 3非国服 4未适配 5窗口已过 6抓取失败 7无法访问 8区域未知；
                    // antiState=1 失败时：9对象未出现 10名字不符 11bool对不符 12三元组不符 13读取失败 14默认字节未归零 15CVar值未归零
    BOOL probeDone; // 窗口外的只读状态探测已执行（避免每秒重复起线程）
    BOOL svcBirthBad; // 该进程的 StartupService 对象第一次可读时已非 0（没抢到出生窗口）
    BOOL antiSettled; // 反和谐已回读确认成功；主/辅写线程可提前退出
    BOOL needRestart; // 已抓取偏移/客户端更新，提示重启游戏：看门狗不再重试本进程
} PinRec;
static PinRec g_pinPids[MAX_PROC];
static int g_pinN = 0;
static int g_doneN = 0;

static wchar_t g_keyBuf[16];
static int g_keyBufLen = 0;
static wchar_t g_wordBuf[32];
static int g_wordBufLen = 0;

static void LogMsg(const wchar_t *fmt, ...) {
    wchar_t line[ARRAYSIZE(g_logBuf[0])] = {0};
    SYSTEMTIME st;
    GetLocalTime(&st);
    int prefix = swprintf(line, ARRAYSIZE(line), L"[%02d:%02d:%02d] ", st.wHour, st.wMinute, st.wSecond);
    if (prefix < 0 || (size_t)prefix >= ARRAYSIZE(line)) return;
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf(line + prefix, ARRAYSIZE(line) - prefix - 1, fmt, ap);
    va_end(ap);
    EnterCriticalSection(&g_logCS);
    memcpy(g_logBuf[g_logHead], line, sizeof(line));
    g_logHead = (g_logHead + 1) % 64;
    if (g_logCount < 64) g_logCount++;
    else g_logStart = (g_logStart + 1) % 64;
    if (g_logOpen && !g_logPending)
        g_logPending = PostMessageW(g_hwndLog, WM_APP_LOG, 0, 0);
    LeaveCriticalSection(&g_logCS);
}

// 进程名比较热路径（看门狗每轮遍历全部进程）：ASCII 忽略大小写手写比较，
// 避免每轮几千次 _wcsicmp 的 locale 开销。
static BOOL AsciiEqI(const wchar_t *a, const wchar_t *b) {
    for (;; a++, b++) {
        wchar_t ca = *a, cb = *b;
        if (ca >= L'A' && ca <= L'Z') ca += 32;
        if (cb >= L'A' && cb <= L'Z') cb += 32;
        if (ca != cb) return FALSE;
        if (!ca) return TRUE;
    }
}
static BOOL IsWowName(const wchar_t *n) {
    return AsciiEqI(n, L"wow.exe") || AsciiEqI(n, L"wow") ||
           AsciiEqI(n, L"wowclassic.exe") || AsciiEqI(n, L"wowclassic");
}
static BOOL IsBnetName(const wchar_t *n) {
    return AsciiEqI(n, L"battle.net.exe") || AsciiEqI(n, L"battle.net") ||
           AsciiEqI(n, L"battle.net launcher.exe") || AsciiEqI(n, L"battle.net launcher");
}

// 客户端类型：按安装目录名区分。经典系（经典旧世/周年服/时光服/怀旧服）
// 的进程是 WowClassic.exe，正式服与无限服是 Wow.exe。
typedef enum { CK_RETAIL, CK_FOREVER, CK_CLASSIC_ERA, CK_ANNIVERSARY, CK_CLASSIC_TITAN, CK_CLASSIC, CK_NONE } ClientKind;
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
    const wchar_t *label;    // 界面/日志名
    const wchar_t *product;  // 战网产品 ID（agent/catalog 用）
} ClientMeta;
// 顺序与 ClientKind 枚举一致，直接按枚举值取对应项。
static const ClientMeta g_metaClients[] = {
    { CK_RETAIL,        L"_retail_",        L"正式服",     L"wow" },
    { CK_FOREVER,       L"_forever_",       L"无限服",     L"wowf" },
    { CK_CLASSIC_ERA,   L"_classic_era_",   L"经典旧世",   L"wow_classic_era" },
    { CK_ANNIVERSARY,   L"_anniversary_",   L"周年服",     L"wow_anniversary" },
    { CK_CLASSIC_TITAN, L"_classic_titan_", L"时光服",     L"wow_classic_titan" },
    { CK_CLASSIC,       L"_classic_",       L"熊猫人怀旧", L"wow_classic" },
};
#define META_CLIENT_COUNT ((int)(sizeof(g_metaClients) / sizeof(g_metaClients[0])))
static const ClientMeta *MetaForKind(ClientKind k) {
    if ((unsigned)k >= (unsigned)META_CLIENT_COUNT) return NULL;
    return &g_metaClients[k];
}

// 快速进程枚举：K32EnumProcesses 只取 PID 列表（单次系统调用约 20µs），
// 而 NtQuerySystemInformation(SystemProcessInformation) 会为每个进程附带
// 全部线程信息（本机 300+ 进程 / 7000+ 线程时单次约 5ms）。看门狗 25ms 一轮，
// 空转就占掉约 0.2 个核（20 核机器上任务管理器显示 1%）。这里按 PID 快照
// 维护「PID -> 映像名」缓存：每轮只比对新出现的 PID，只对新 PID 查一次
// 映像名，空闲时几乎不消耗 CPU；稳态下与新进程的检测延迟不变（仍是本轮可见）。
typedef struct {
    DWORD pid;
    wchar_t name[64];
} ProcCacheEntry;
#define PROC_CACHE_MAX 1024
#define PROC_SNAP_MAX  4096
static ProcCacheEntry g_procCache[PROC_CACHE_MAX];
static ProcCacheEntry g_procCacheTmp[PROC_CACHE_MAX];
static int g_procCacheN = 0;
static CRITICAL_SECTION g_procCacheCS;
static INIT_ONCE g_procCacheOnce = INIT_ONCE_STATIC_INIT;
static BOOL CALLBACK ProcCacheCsInit(PINIT_ONCE once, PVOID param, PVOID *ctx) {
    (void)once; (void)param; (void)ctx;
    InitializeCriticalSection(&g_procCacheCS);
    return TRUE;
}
static int CmpDword(const void *a, const void *b) {
    DWORD x = *(const DWORD*)a, y = *(const DWORD*)b;
    return x < y ? -1 : (x > y ? 1 : 0);
}
// 1 = 取到映像名；0 = 瞬态失败（刚退出/未就绪，不缓存，下一轮重查）；
// -1 = 打不开（无权限等，缓存空名占位，避免每轮重复 OpenProcess）。
static int QueryProcBaseName(DWORD pid, wchar_t *out, int cap) {
    out[0] = 0;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return GetLastError() == ERROR_ACCESS_DENIED ? -1 : 0;
    wchar_t path[1024];
    DWORD sz = 1024;
    BOOL ok = QueryFullProcessImageNameW(h, 0, path, &sz);
    DWORD err = ok ? 0 : GetLastError();
    CloseHandle(h);
    if (!ok) return err == ERROR_ACCESS_DENIED ? -1 : 0;
    const wchar_t *base = path;
    for (const wchar_t *p = path; *p; p++)
        if (*p == L'\\' || *p == L'/') base = p + 1;
    wcsncpy(out, base, (size_t)cap - 1);
    out[cap - 1] = 0;
    return 1;
}

static int FindProcessesFast(BOOL (*match)(const wchar_t*), DWORD *pids, int max) {
    typedef BOOL (WINAPI *EnumProcFn)(DWORD*, DWORD, LPDWORD);
    static EnumProcFn enumProc = NULL;
    static BOOL tried = FALSE;
    if (!tried) {
        tried = TRUE;
        enumProc = (EnumProcFn)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "K32EnumProcesses");
    }
    if (!enumProc) return -1;  // 解析失败：交给 Toolhelp 兜底
    InitOnceExecuteOnce(&g_procCacheOnce, ProcCacheCsInit, NULL, NULL);
    DWORD snap[PROC_SNAP_MAX];
    DWORD need = 0;
    if (!enumProc(snap, sizeof(snap), &need) || need == 0 || need > sizeof(snap)) return -1;
    int cnt = (int)(need / sizeof(DWORD));
    qsort(snap, (size_t)cnt, sizeof(DWORD), CmpDword);

    EnterCriticalSection(&g_procCacheCS);
    int n = 0;
    int nout = 0;
    int i = 0;
    for (int j = 0; j < cnt; j++) {
        DWORD pid = snap[j];
        if (j + 1 < cnt && snap[j + 1] == pid) continue;  // 排序后相邻去重
        while (i < g_procCacheN && g_procCache[i].pid < pid) i++;  // 已退出的缓存项丢弃
        if (i < g_procCacheN && g_procCache[i].pid == pid) {
            if (g_procCache[i].name[0] && match(g_procCache[i].name) && n < max) pids[n++] = pid;
            if (nout < PROC_CACHE_MAX) g_procCacheTmp[nout++] = g_procCache[i];
            i++;
            continue;
        }
        // 新 PID：查一次映像名。pid 0/4 是空闲/System 伪进程，没有映像名。
        ProcCacheEntry e;
        e.pid = pid;
        e.name[0] = 0;
        int r = (pid == 0 || pid == 4) ? -1 : QueryProcBaseName(pid, e.name, 64);
        if (r == 0) continue;  // 瞬态失败：不缓存，下一轮重查，避免漏掉刚启动的客户端
        if (e.name[0] && match(e.name) && n < max) pids[n++] = pid;
        if (nout < PROC_CACHE_MAX) g_procCacheTmp[nout++] = e;
    }
    memcpy(g_procCache, g_procCacheTmp, (size_t)nout * sizeof(g_procCacheTmp[0]));
    g_procCacheN = nout;
    LeaveCriticalSection(&g_procCacheCS);
    return n;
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

#if defined(__GNUC__)
__attribute__((format(printf, 1, 2)))
#endif
static void PinLog(const char *fmt, ...);

// ---- 增量进程监视（NtGetNextProcess） ----
// K32EnumProcesses 每次调用都要内核复制全系统进程/线程快照（本机实测 1~2ms），
// 25ms 看门狗空闲时也要占掉约 5% 单核。NtGetNextProcess 可从上次返回的进程
// 句柄继续往后枚举，而新进程总是追加在列表尾部：空闲时每轮只确认"到末尾"。
// 请求 PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE；系统/保护进程会被跳过，
// 跨权限的同用户进程仍能枚举（与旧枚举看到的客户端一致）。导出不存在或连续
// 枚举异常时永久回退 FindProcesses 全量轮询。
#define PROC_INC_MAX    32
#define PROC_INC_BUDGET 2048
#define PROC_INC_RETRY  64
#define NT_NO_MORE_ENTRIES 0x8000001AL
typedef LONG (NTAPI *NtGetNextProcFn)(HANDLE, ACCESS_MASK, ULONG, ULONG, PHANDLE);
typedef struct { DWORD pid; ULONGLONG start; HANDLE h; } IncProc;

static NtGetNextProcFn g_incNext = NULL;
static BOOL g_incResolved = FALSE;
static volatile BOOL g_incDisabled = FALSE;
static volatile BOOL g_incPrimed = FALSE;
static int g_incErrors = 0;
static HANDLE g_incCursor = NULL;
static IncProc g_incList[PROC_INC_MAX];
static int g_incCount = 0;
static HANDLE g_incRetry[PROC_INC_RETRY];
static int g_incRetryN = 0;
static BOOL (*g_incMatch)(const wchar_t*) = NULL;
static CRITICAL_SECTION g_incCS;
static INIT_ONCE g_incOnce = INIT_ONCE_STATIC_INIT;
static BOOL CALLBACK IncCsInit(PINIT_ONCE o, PVOID p, PVOID *c) {
    (void)o; (void)p; (void)c;
    InitializeCriticalSection(&g_incCS);
    return TRUE;
}
static void IncResolve(void) {
    if (g_incResolved) return;
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    if (nt) g_incNext = (NtGetNextProcFn)(void*)GetProcAddress(nt, "NtGetNextProcess");
    g_incResolved = TRUE;
    if (!g_incNext) g_incDisabled = TRUE;
}
static BOOL ProcIncrementalReady(void) {
    IncResolve();
    return !g_incDisabled && g_incNext != NULL;
}
static BOOL IncImageName(HANDLE h, wchar_t *out, int cap) {
    wchar_t path[1024];
    DWORD sz = ARRAYSIZE(path);
    if (!QueryFullProcessImageNameW(h, 0, path, &sz)) return FALSE;
    const wchar_t *base = path;
    for (const wchar_t *q = path; *q; q++)
        if (*q == L'\\' || *q == L'/') base = q + 1;
    wcsncpy(out, base, (size_t)cap - 1);
    out[cap - 1] = 0;
    return TRUE;
}
static ULONGLONG IncStartTime(HANDLE h) {
    FILETIME ct, et, kt, ut;
    if (!GetProcessTimes(h, &ct, &et, &kt, &ut)) return 0;
    return ((ULONGLONG)ct.dwHighDateTime << 32) | ct.dwLowDateTime;
}
static void IncTrackLocked(HANDLE h, DWORD pid, ULONGLONG start) {
    for (int i = 0; i < g_incCount; i++)
        if (g_incList[i].pid == pid && g_incList[i].start == start) return;
    HANDLE dup = NULL;
    if (!DuplicateHandle(GetCurrentProcess(), h, GetCurrentProcess(), &dup, 0, FALSE, DUPLICATE_SAME_ACCESS))
        return;
    // pid 被新进程复用：去掉旧记录（旧进程句柄随之关闭）。
    for (int i = 0; i < g_incCount; ) {
        if (g_incList[i].pid == pid) { CloseHandle(g_incList[i].h); g_incList[i] = g_incList[--g_incCount]; }
        else i++;
    }
    if (g_incCount < PROC_INC_MAX) {
        g_incList[g_incCount].pid = pid;
        g_incList[g_incCount].start = start;
        g_incList[g_incCount].h = dup;
        g_incCount++;
    } else {
        CloseHandle(dup);
    }
}
static void IncPruneLocked(void) {
    for (int i = 0; i < g_incCount; ) {
        if (WaitForSingleObject(g_incList[i].h, 0) == WAIT_OBJECT_0) {
            CloseHandle(g_incList[i].h);
            g_incList[i] = g_incList[--g_incCount];
        } else i++;
    }
}
static void IncDropLocked(HANDLE *slot) {
    if (*slot) { CloseHandle(*slot); *slot = NULL; }
}
static void IncClearLocked(void) {
    for (int i = 0; i < g_incCount; i++) CloseHandle(g_incList[i].h);
    g_incCount = 0;
    for (int i = 0; i < g_incRetryN; i++) CloseHandle(g_incRetry[i]);
    g_incRetryN = 0;
}
static void IncDisableIncremental(void) {
    g_incDisabled = TRUE;
    EnterCriticalSection(&g_incCS);
    IncClearLocked();
    LeaveCriticalSection(&g_incCS);
    IncDropLocked(&g_incCursor);
}
// 看门狗线程每 25ms 调一次：从游标往后把新出现的进程过一遍，并清理已退出项。
static void ProcIncrementalPoll(BOOL (*match)(const wchar_t*)) {
    if (!ProcIncrementalReady()) return;
    InitOnceExecuteOnce(&g_incOnce, IncCsInit, NULL, NULL);
    EnterCriticalSection(&g_incCS);
    if (match != g_incMatch) {
        IncClearLocked();
        g_incMatch = match;
    }
    IncPruneLocked();
    // 上轮没取到映像名的句柄重试几轮（刚创建或正在退出），避免把新游戏进程跨过去。
    for (int i = 0; i < g_incRetryN; ) {
        wchar_t name[64];
        HANDLE h = g_incRetry[i];
        if (WaitForSingleObject(h, 0) == WAIT_OBJECT_0) {
            CloseHandle(h); g_incRetry[i] = g_incRetry[--g_incRetryN];
        } else if (IncImageName(h, name, ARRAYSIZE(name))) {
            if (match && match(name)) {
                DWORD pid = GetProcessId(h);
                ULONGLONG st = IncStartTime(h);
                if (pid && st) IncTrackLocked(h, pid, st);
            }
            CloseHandle(h); g_incRetry[i] = g_incRetry[--g_incRetryN];
        } else {
            i++;
        }
    }
    LeaveCriticalSection(&g_incCS);

    int budget = PROC_INC_BUDGET;
    while (budget-- > 0) {
        HANDLE next = NULL;
        LONG st = g_incNext(g_incCursor, PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, 0, 0, &next);
        if (st != 0) {
            if (st != (LONG)NT_NO_MORE_ENTRIES) {
                // 游标/枚举异常：丢弃游标，下轮从头重建；连续异常则停用增量模式。
                IncDropLocked(&g_incCursor);
                if (++g_incErrors >= 3) {
                    PinLog("proc watch: NtGetNextProcess status=0x%lX, fallback to full scan",
                           (unsigned long)st);
                    IncDisableIncremental();
                }
            } else {
                g_incErrors = 0;
            }
            break;
        }
        IncDropLocked(&g_incCursor);
        g_incCursor = next;
        if (WaitForSingleObject(next, 0) == WAIT_OBJECT_0) continue;  // 已退出的僵尸对象
        wchar_t name[64];
        if (!IncImageName(next, name, ARRAYSIZE(name))) {
            HANDLE dup = NULL;
            if (DuplicateHandle(GetCurrentProcess(), next, GetCurrentProcess(), &dup, 0, FALSE,
                                DUPLICATE_SAME_ACCESS)) {
                EnterCriticalSection(&g_incCS);
                if (g_incRetryN < PROC_INC_RETRY) g_incRetry[g_incRetryN++] = dup;
                else CloseHandle(dup);
                LeaveCriticalSection(&g_incCS);
            }
            continue;
        }
        if (match && match(name)) {
            DWORD pid = GetProcessId(next);
            ULONGLONG start = IncStartTime(next);
            if (pid && start) {
                EnterCriticalSection(&g_incCS);
                IncTrackLocked(next, pid, start);
                LeaveCriticalSection(&g_incCS);
            }
        }
    }
    g_incPrimed = TRUE;
}
static int ProcIncrementalList(DWORD *pids, int max) {
    if (!ProcIncrementalReady()) return 0;
    InitOnceExecuteOnce(&g_incOnce, IncCsInit, NULL, NULL);
    EnterCriticalSection(&g_incCS);
    IncPruneLocked();
    int n = g_incCount < max ? g_incCount : max;
    for (int i = 0; i < n; i++) pids[i] = g_incList[i].pid;
    LeaveCriticalSection(&g_incCS);
    return n;
}
// 当前匹配的客户端 PID 快照：优先走增量监视的缓存，旧系统回退全量枚举。
static int WowProcs(DWORD *pids, int max) {
    if (ProcIncrementalReady() && g_incPrimed) return ProcIncrementalList(pids, max);
    return FindProcesses(IsWowName, pids, max);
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

static int GetProcessPath(DWORD pid, wchar_t *buf, int cap) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return 0;
    DWORD sz = cap;
    BOOL ok = QueryFullProcessImageNameW(h, 0, buf, &sz);
    CloseHandle(h);
    return ok ? (int)sz : 0;
}

static void RecAddr(SIZE_T *rec, int *nrec, int cap, SIZE_T addr) {
    for (int k = 0; k < *nrec; k++) if (rec[k] == addr) return;
    if (*nrec < cap) rec[(*nrec)++] = addr;
}
// 验证状态：0=处理中，1=通过，2=值不对，3=未读回，4=不适用。
static void VerifyUpdate(DWORD pid, int kind, int antiState, int antiCode, int vDefault, int vCvar) {
    EnterCriticalSection(&g_pinCS);
    for (int i = 0; i < g_pinN; i++) {
        if (g_pinPids[i].pid != pid) continue;
        if (kind >= 0) g_pinPids[i].kind = kind;
        if (antiState >= 0) g_pinPids[i].antiState = antiState;
        if (antiCode >= 0) g_pinPids[i].antiCode = antiCode;
        if (vDefault >= 0) g_pinPids[i].vDefault = vDefault;
        if (vCvar >= 0) g_pinPids[i].vCvar = vCvar;
        break;
    }
    LeaveCriticalSection(&g_pinCS);
}
static void VerifySetLocale(DWORD pid, int state) {
    EnterCriticalSection(&g_pinCS);
    for (int i = 0; i < g_pinN; i++) {
        if (g_pinPids[i].pid != pid) continue;
        int old = g_pinPids[i].vLocale;
        if (state == 4) {
            if (old == 0) g_pinPids[i].vLocale = 4;
        } else if (state == 1 || old == 0) {
            g_pinPids[i].vLocale = state;
        }
        if (g_pinPids[i].vLocale != old)
            PinLog("verify locale pid=%lu state=%d", (unsigned long)pid, g_pinPids[i].vLocale);
        break;
    }
    LeaveCriticalSection(&g_pinCS);
}
static void VerifySetViolence(DWORD pid, int state) {
    EnterCriticalSection(&g_pinCS);
    for (int i = 0; i < g_pinN; i++) {
        if (g_pinPids[i].pid != pid) continue;
        int old = g_pinPids[i].vViolence;
        if (state == 4) {
            if (old == 0) g_pinPids[i].vViolence = 4;
        } else {
            g_pinPids[i].vViolence = state;  // 守卫复检可能把 1 改成 2/3
        }
        if (g_pinPids[i].vViolence != old)
            PinLog("verify violence pid=%lu state=%d", (unsigned long)pid, g_pinPids[i].vViolence);
        break;
    }
    LeaveCriticalSection(&g_pinCS);
}
// 按进程记录“StartupService 对象出生时已非 0”，避免一个进程的晚读误伤其它进程。
static void PinSetSvcBirthBad(DWORD pid) {
    EnterCriticalSection(&g_pinCS);
    for (int i = 0; i < g_pinN; i++) {
        if (g_pinPids[i].pid == pid) { g_pinPids[i].svcBirthBad = TRUE; break; }
    }
    LeaveCriticalSection(&g_pinCS);
}
static BOOL PinGetSvcBirthBad(DWORD pid) {
    BOOL bad = FALSE;
    EnterCriticalSection(&g_pinCS);
    for (int i = 0; i < g_pinN; i++) {
        if (g_pinPids[i].pid == pid) { bad = g_pinPids[i].svcBirthBad; break; }
    }
    LeaveCriticalSection(&g_pinCS);
    return bad;
}
// SvcProbeThread 在对象出生并稳定 500ms 后回读确认 default/cvar 均已归零，
// 之后才置位。写入线程只把这个标志当作“可以停”的依据，不能由写入成功直接置位。
static BOOL PinGetAntiSettled(DWORD pid) {
    BOOL settled = FALSE;
    EnterCriticalSection(&g_pinCS);
    for (int i = 0; i < g_pinN; i++) {
        if (g_pinPids[i].pid == pid) { settled = g_pinPids[i].antiSettled; break; }
    }
    LeaveCriticalSection(&g_pinCS);
    return settled;
}
static void PinSetAntiSettled(DWORD pid) {
    EnterCriticalSection(&g_pinCS);
    for (int i = 0; i < g_pinN; i++) {
        if (g_pinPids[i].pid == pid) { g_pinPids[i].antiSettled = TRUE; break; }
    }
    LeaveCriticalSection(&g_pinCS);
}
// 已抓取偏移、提示本进程重启游戏生效：看门狗不再重试同一进程。
// 否则重试线程会在注册窗口（~0.76s）早已过去后写入，回读虽然能过，
// 但 StartupService 已按 1 出生、材质状态已烘焙，状态会误报成全绿。
static void PinMarkRestart(DWORD pid) {
    EnterCriticalSection(&g_pinCS);
    for (int i = 0; i < g_pinN; i++) {
        if (g_pinPids[i].pid == pid) { g_pinPids[i].needRestart = TRUE; break; }
    }
    LeaveCriticalSection(&g_pinCS);
}
// ============================================================================
// [04] 载入界面扫描（DB2 Locale）
// ============================================================================
// 写 4 字节 Locale 值并打日志；写后回读一致返回 2，回读不一致返回 1，
// 写入但回读不可读返回 3，写入失败返回 0。
// verifyOnly 时只读不写，用于窗口已过时判断实际状态。
static int WriteLocaleDword(HANDLE h, SIZE_T addr, unsigned cur, unsigned want, const char *tag, BOOL verifyOnly) {
    if (verifyOnly) {
        unsigned back = 0;
        SIZE_T got = 0;
        BOOL readOk = ReadProcessMemory(h, (BYTE*)addr, &back, 4, &got) && got == 4;
        PinLog("loc probe %s addr=%llx cur=%u want=%u back=%u read=%d",
               tag, (unsigned long long)addr, cur, want, back, (int)readOk);
        if (!readOk) return 3;
        return (back == want) ? 2 : 1;
    }
    SIZE_T written = 0;
    if (!WriteProcessMemory(h, (BYTE*)addr, &want, 4, &written) || written != 4) return 0;
    MEMORY_BASIC_INFORMATION vm;
    unsigned long long rb = 0, rs = 0;
    if (VirtualQueryEx(h, (BYTE*)addr, &vm, sizeof(vm))) {
        rb = (unsigned long long)(SIZE_T)vm.BaseAddress;
        rs = (unsigned long long)vm.RegionSize;
    }
    unsigned back = 0;
    SIZE_T got = 0;
    BOOL readOk = ReadProcessMemory(h, (BYTE*)addr, &back, 4, &got) && got == 4;
    BOOL verified = readOk && back == want;
    PinLog("loc write %s addr=%llx old=%u new=%u back=%u read=%d verified=%d rbase=%llx rsize=%llx",
           tag, (unsigned long long)addr, cur, want, back, (int)readOk, (int)verified, rb, rs);
    if (!readOk) return 3;  // 已写入，但回读失败
    return verified ? 2 : 1;  // 2 = 校验通过，1 = 回读值不同
}
static int IsValidMapCap(ULONGLONG cap) {
    return cap >= 4ULL && cap <= 64ULL && (cap & (cap - 1ULL)) == 0ULL;
}
static SIZE_T MapCountEmpty(const unsigned char *buckets, SIZE_T cap) {
    SIZE_T n = 0;
    for (SIZE_T s = 0; s < cap; s++)
        if (IsEmpty8(buckets + s * 8)) n++;
    return n;
}
static int MapHasSlotPair(const unsigned char *buckets, SIZE_T cap, const unsigned char *pair) {
    for (SIZE_T s = 0; s < cap; s++)
        if (memcmp(buckets + s * 8, pair, 8) == 0) return 1;
    return 0;
}
static int IsValidUserPtr(ULONGLONG p) {
    return p >= 0x10000ULL && p < 0x0001000000000000ULL && (p & 7) == 0;
}
// 12.1.7+：Locale common_data 的三个连续 0x28 映射描述符。
// 即使各自的桶表相隔数 MB，它们仍紧挨在一起，所以这条路径
// 不依赖 t2 距离也能找到运行时映射。
static int CheckRetailDescAt(HANDLE h, const unsigned char *buf, SIZE_T size, int target, SIZE_T p,
                             int *parsedWritten, int *parsedVerified, int *parsedWriteFailed, int *parsedUnread,
                             BOOL verifyOnly) {
    if (p + 0x70 > size) return 0;
    DWORD lf[3];
    memcpy(&lf[0], buf + p, 4);
    memcpy(&lf[1], buf + p + 0x28, 4);
    memcpy(&lf[2], buf + p + 0x50, 4);
    if (lf[0] != 0x3F400000 || lf[1] != 0x3F400000 || lf[2] != 0x3F400000) return 0;
    ULONGLONG cap[3], ptr[3], cnt[3];
    for (int i = 0; i < 3; i++) {
        memcpy(&cap[i], buf + p + i * 0x28 + 0x08, 8);
        memcpy(&ptr[i], buf + p + i * 0x28 + 0x10, 8);
        memcpy(&cnt[i], buf + p + i * 0x28 + 0x18, 8);
    }
    if (!IsValidMapCap(cap[0]) || !IsValidMapCap(cap[1]) || !IsValidMapCap(cap[2])) return 0;
    if (cnt[0] < 1 || cnt[0] > cap[0] || cnt[1] < 2 || cnt[1] > cap[1] ||
        cnt[2] < 2 || cnt[2] > cap[2]) return 0;
    if (!IsValidUserPtr(ptr[0]) || !IsValidUserPtr(ptr[1]) || !IsValidUserPtr(ptr[2])) return 0;
    if (ptr[0] == ptr[1] || ptr[0] == ptr[2] || ptr[1] == ptr[2]) return 0;

    unsigned char b[3][64 * 8];
    SIZE_T got = 0;
    for (int i = 0; i < 3; i++) {
        SIZE_T want = (SIZE_T)cap[i] * 8;
        if (!ReadProcessMemory(h, (BYTE*)(ULONG_PTR)ptr[i], b[i], want, &got) || got != want)
            return 0;
        if (MapCountEmpty(b[i], (SIZE_T)cap[i]) != (SIZE_T)(cap[i] - cnt[i])) return 0;
    }
    int hit = -1;
    unsigned int cur = 0;
    for (SIZE_T s = 0; s < (SIZE_T)cap[0]; s++) {
        if (IsEmpty8(b[0] + s * 8)) continue;
        DWORD k = 0, v = 0;
        memcpy(&k, b[0] + s * 8, 4);
        memcpy(&v, b[0] + s * 8 + 4, 4);
        if (k == 6 && v <= 11) {
            if (hit >= 0) return 0;  // 重复的 key 6：有歧义
            hit = (int)s;
            cur = v;
        }
    }
    if (hit < 0) return 0;
    if (!MapHasSlotPair(b[1], (SIZE_T)cap[1], PAIR_161) ||
        !MapHasSlotPair(b[1], (SIZE_T)cap[1], PAIR_91)) return 0;
    if (!MapHasSlotPair(b[2], (SIZE_T)cap[2], PAIR_84) ||
        !MapHasSlotPair(b[2], (SIZE_T)cap[2], PAIR_65)) return 0;

    SIZE_T addr = (SIZE_T)ptr[0] + (SIZE_T)hit * 8 + 4;
    if (cur == (unsigned int)target) {
        if (parsedWritten) (*parsedWritten)++;
        if (parsedVerified) (*parsedVerified)++;
        return 0;  // 已经是目标值；无需写入
    }
    int wr = WriteLocaleDword(h, addr, cur, (unsigned int)target, "t3d", verifyOnly);
    if (wr == 0) {
        if (parsedWriteFailed) (*parsedWriteFailed)++;
    } else {
        if (parsedWritten) (*parsedWritten)++;
        if (wr == 2 && parsedVerified) (*parsedVerified)++;
        if (wr == 3 && parsedUnread) (*parsedUnread)++;
    }
    return wr ? 1 : 0;
}
typedef struct {
    HANDLE h;
    unsigned char *buf;
    SIZE_T size;
    int target;
    SIZE_T baseAddr;
    int patched;
    int *parsedWritten;
    int *parsedVerified;
    int *parsedWriteFailed;
    int *parsedUnread;
    SIZE_T *t2rec;
    int *t2n;
    int t2cap;
    BOOL verifyOnly;
} ScanCtx;

static void ProcessTag6(ScanCtx *c, SIZE_T j) {
    if (j + 24 > c->size || c->buf[j+1] != 0 || c->buf[j+2] != 0 || c->buf[j+3] != 0)
        return;
    // 12.1.7+：zhCN Locale 行是 8 字节 = 4 字节 Name_lang + 打包的
    // ID | WowLocale<<6 | FontFileDataID<<10。ClientDisplayExpansion 已
    // 从该行移入 DB2 common_data 映射（ID 6 -> 6，Legion）。
    // 先改原始 common_data 拷贝（无害；客户端可能保留多份拷贝），
    // 再改解析后的运行时映射。
    if (memcmp(c->buf + j + 8, RAW_CDE + 8, 16) == 0) {
        unsigned int want = (unsigned int)c->target;
        unsigned int cur = 0;
        memcpy(&cur, c->buf + j + 4, 4);
        // ClientDisplayExpansion 是 0..11 的枚举。其他值说明这是无关
        // 堆数据里的误报（指针半截或元数据）；绝不能写入。
        if (cur <= 11) {
            // 即使已经是目标值也记下地址：运行时表可能还没出现，T2 近窗扫描要用它。
            if (c->t2rec) RecAddr(c->t2rec, c->t2n, c->t2cap, c->baseAddr + j + 4);
            if (cur != want && WriteLocaleDword(c->h, c->baseAddr + j + 4, cur, want, "t2", c->verifyOnly))
                c->patched++;
        }
    }
    // 记录 6 的已解析 common_data 映射项：key（6，任意值）后跟
    // 0xFFFFFFFE 哨兵；Locale Cfg 对 (6,5) 和 (8,4) 就在附近。
    // 值可以是任意版本（混乱模式），所以只匹配 key。
    // 只改值，不动行 ID 和 WowLocale。
    if (j + 12 <= c->size && memcmp(c->buf + j + 8, SENTINEL, 4) == 0) {
        int parsedOk = 0;
        SIZE_T lo = j > 0x100 ? j - 0x100 : 0;
        SIZE_T hi = j + 0x100; if (hi > c->size) hi = c->size;
        if (ContainsBytes(c->buf + lo, hi - lo, PAIR_65, 8) &&
            ContainsBytes(c->buf + lo, hi - lo, PAIR_84, 8))
            parsedOk = 1;
        // 堆碎片化后 t3 的兄弟槽可能漂到 ±0x100 之外：用精确 8 槽表 +
        // ±16KB 范围找 (16,1)/(9,1) 或 (8,4)/(6,5) 集群。
        if (!parsedOk && ExactB1TableAt(c->buf, c->size, j)) {
            SIZE_T wlo = j > RETAIL_WIDE_RADIUS ? j - RETAIL_WIDE_RADIUS : 0;
            SIZE_T whi = j + RETAIL_WIDE_RADIUS; if (whi > c->size) whi = c->size;
            if (HasHashPairCluster(c->buf, wlo, whi, PAIR_161, PAIR_91) ||
                HasHashPairCluster(c->buf, wlo, whi, PAIR_84, PAIR_65))
                parsedOk = 1;
        }
        if (parsedOk) {
            unsigned int want = (unsigned int)c->target;
            unsigned int cur = 0;
            memcpy(&cur, c->buf + j + 4, 4);
            if (cur <= 11) {
                if (cur == want) {
                    // 已经是目标值也算验证通过，避免上一轮写后回读失败后
                    // 后续扫描因“值已正确”而永远不再计入验证。
                    if (c->parsedWritten) (*c->parsedWritten)++;
                    if (c->parsedVerified) (*c->parsedVerified)++;
                } else {
                    int wr = WriteLocaleDword(c->h, c->baseAddr + j + 4, cur, want, "t3", c->verifyOnly);
                    if (wr == 0) {
                        if (c->parsedWriteFailed) (*c->parsedWriteFailed)++;
                    } else {
                        c->patched++;
                        if (c->parsedWritten) (*c->parsedWritten)++;
                        if (wr == 2 && c->parsedVerified) (*c->parsedVerified)++;
                        if (wr == 3 && c->parsedUnread) (*c->parsedUnread)++;
                    }
                }
            }
        }
    }
}

static void ProcessTag40(ScanCtx *c, SIZE_T k, SIZE_T end) {
    // 第三条路径：0.75f 描述符数组，不依赖 t2 距离。
    if (k + 2 > end || k < 2 || k + 1 >= c->size || c->buf[k + 1] != 0x3F)
        return;
    c->patched += CheckRetailDescAt(c->h, c->buf, c->size, c->target, k - 2,
                                    c->parsedWritten, c->parsedVerified,
                                    c->parsedWriteFailed, c->parsedUnread, c->verifyOnly);
}

#if defined(CNWOW_SSE2)
static int Ctz32(unsigned m) {
#if defined(_MSC_VER)
    unsigned long idx;
    _BitScanForward(&idx, m);
    return (int)idx;
#else
    return __builtin_ctz(m);
#endif
}
#endif

// 两字节扫描前缀：第一对用于 t2/t3 行，第二对用于 0.75f 描述符。
// 来自 ini [retail] expan_pairs；缺失/非法时退回单字节扫描。
static unsigned char g_expanPairs[2][2];
static BOOL g_expanPairsValid = FALSE;
static int ScanRegion(HANDLE h, unsigned char *buf, SIZE_T size, SIZE_T baseAddr, int target, SIZE_T limit,
                      int *parsedWritten, int *parsedVerified, int *parsedWriteFailed, int *parsedUnread,
                      SIZE_T *t2rec, int *t2n, int t2cap, int byteMode, BOOL verifyOnly) {
    ScanCtx c;
    c.h = h;
    c.buf = buf;
    c.size = size;
    c.target = target;
    c.baseAddr = baseAddr;
    c.patched = 0;
    c.parsedWritten = parsedWritten;
    c.parsedVerified = parsedVerified;
    c.parsedWriteFailed = parsedWriteFailed;
    c.parsedUnread = parsedUnread;
    c.t2rec = t2rec;
    c.t2n = t2n;
    c.t2cap = t2cap;
    c.verifyOnly = verifyOnly;

    SIZE_T end = (limit < size) ? limit : size;
    SIZE_T i = 0;
#if defined(CNWOW_SSE2)
    if (!byteMode && g_expanPairsValid) {
        // 两字节 SIMD 预筛：只进入完整前缀出现的块，减少大量伪候选。
        const __m128i t2a = _mm_set1_epi8((char)g_expanPairs[0][0]);
        const __m128i t2b = _mm_set1_epi8((char)g_expanPairs[0][1]);
        const __m128i da = _mm_set1_epi8((char)g_expanPairs[1][0]);
        const __m128i db = _mm_set1_epi8((char)g_expanPairs[1][1]);
        for (; i + 16 <= end && i + 17 <= size; i += 16) {
            __m128i va = _mm_loadu_si128((const __m128i*)(buf + i));
            __m128i vb = _mm_loadu_si128((const __m128i*)(buf + i + 1));
            unsigned m2 = (unsigned)_mm_movemask_epi8(
                _mm_and_si128(_mm_cmpeq_epi8(va, t2a), _mm_cmpeq_epi8(vb, t2b)));
            unsigned md = (unsigned)_mm_movemask_epi8(
                _mm_and_si128(_mm_cmpeq_epi8(va, da), _mm_cmpeq_epi8(vb, db)));
            while (m2 || md) {
                int b2 = m2 ? Ctz32(m2) : 16;
                int bd = md ? Ctz32(md) : 16;
                if (b2 <= bd) {
                    ProcessTag6(&c, i + (SIZE_T)b2);
                    m2 &= m2 - 1;
                } else {
                    ProcessTag40(&c, i + (SIZE_T)bd, end);
                    md &= md - 1;
                }
            }
        }
        for (; i < end; i++) {
            if (i + 1 >= size) break;
            if (buf[i] == g_expanPairs[0][0] && buf[i+1] == g_expanPairs[0][1])
                ProcessTag6(&c, i);
            if (buf[i] == g_expanPairs[1][0] && buf[i+1] == g_expanPairs[1][1])
                ProcessTag40(&c, i, end);
        }
        return c.patched;
    }
    // byteMode：保留单字节预筛，作为 ini 前缀失效时的兜底。
    const __m128i six = _mm_set1_epi8(0x06);
    const __m128i forty = _mm_set1_epi8(0x40);
    for (; i + 16 <= end; i += 16) {
        __m128i v = _mm_loadu_si128((const __m128i*)(buf + i));
        unsigned m6 = (unsigned)_mm_movemask_epi8(_mm_cmpeq_epi8(v, six));
        unsigned m40 = (unsigned)_mm_movemask_epi8(_mm_cmpeq_epi8(v, forty));
        while (m6 || m40) {
            int b6 = m6 ? Ctz32(m6) : 16;
            int b40 = m40 ? Ctz32(m40) : 16;
            if (b6 <= b40) {
                ProcessTag6(&c, i + (SIZE_T)b6);
                m6 &= m6 - 1;
            } else {
                ProcessTag40(&c, i + (SIZE_T)b40, end);
                m40 &= m40 - 1;
            }
        }
    }
#endif
    for (; i < end; i++) {
        if (buf[i] == 0x06) ProcessTag6(&c, i);
        else if (buf[i] == 0x40) ProcessTag40(&c, i, end);
    }
    return c.patched;
}

// 可写内存区域：私有可写页 + 映射文件的可写时复制页（DB2 源数据可能在这里；
// 写 COW 页只会产生进程内副本，不会改磁盘文件）。
static int WritableRegion(const MEMORY_BASIC_INFORMATION *m) {
    if (m->State != MEM_COMMIT) return 0;
    if (m->Type == MEM_PRIVATE)
        return (m->Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE | PAGE_WRITECOPY)) != 0;
    if (m->Type == MEM_MAPPED)
        return (m->Protect & (PAGE_WRITECOPY | PAGE_EXECUTE_WRITECOPY)) != 0;
    return 0;
}

typedef struct { HANDLE h; unsigned char *base; SIZE_T size; SIZE_T scan; int target; int result;
                 int parsedWritten; int parsedVerified; int parsedWriteFailed; int parsedUnread;
                 int byteMode; BOOL verifyOnly; ULONGLONG endTick; SIZE_T t2rec[4]; int t2n;
                 volatile LONG *cancel; } ScanJob;
// 任务数组来自未清零的堆内存：创建时整体清零，被跳过（未执行）的任务汇总时贡献为零。
static void InitScanJob(ScanJob *job, HANDLE h) {
    *job = (ScanJob){0};
    job->h = h;
}
static DWORD WINAPI ScanWorker(LPVOID p) {
    ScanJob *job = (ScanJob*)p;
    job->result = 0;
    job->parsedWritten = 0;
    job->parsedVerified = 0;
    job->parsedWriteFailed = 0;
    job->parsedUnread = 0;
    job->t2n = 0;
    SIZE_T maxChunk = min(4*1024*1024 + 0x220, job->size);
    unsigned char *buf = malloc(maxChunk);
    if (!buf) return 0;
    // size 是读取跨度（含 0x220 尾部重叠），scan 是实际扫描长度。
    // 尾部重叠用来抓住跨 4MB 边界的签名。
    for (SIZE_T off = 0; off < job->scan; off += 4*1024*1024) {
        if (job->endTick && GetTickCount64() >= job->endTick) break;  // 进程已过 2 分钟硬上限
        if (job->cancel && *job->cancel) break;  // 锚点路径已命中，停止全堆扫描
        SIZE_T chunk = min(4*1024*1024, job->scan - off);
        SIZE_T want = min(chunk + 0x220, job->size - off);
        SIZE_T read = 0;
        if (ReadProcessMemory(job->h, job->base + off, buf, want, &read) && read > 0)
            job->result += ScanRegion(job->h, buf, read, (SIZE_T)(job->base + off), job->target, chunk,
                                      &job->parsedWritten, &job->parsedVerified, &job->parsedWriteFailed,
                                      &job->parsedUnread, job->t2rec, &job->t2n, 4, job->byteMode, job->verifyOnly);
    }
    free(buf);
    return 0;
}
// 全局任务队列：大内存区分成 8MB 片段，线程做完一个再取下一个，避免某个
// 超大区域把其余线程晾在一边（原先按区一任务，8 线程批处理要等最慢的）。
typedef struct { ScanJob *jobs; const int *idx; int count; volatile LONG next; } ScanQueue;
static DWORD WINAPI ScanQueueWorker(LPVOID p) {
    ScanQueue *q = (ScanQueue*)p;
    for (;;) {
        LONG i = InterlockedIncrement(&q->next) - 1;
        if (i >= q->count) break;
        ScanWorker(&q->jobs[q->idx[i]]);
    }
    return 0;
}
static int RunScanJobs(ScanJob *jobs, const int *idx, int count) {
    if (count <= 0) return 0;
    ScanQueue q;
    q.jobs = jobs; q.idx = idx; q.count = count; q.next = 0;
    const int NT = 8;
    int nt = count < NT ? count : NT;
    HANDLE th[NT];
    int made = 0;
    for (int t = 0; t < nt; t++) {
        HANDLE h = CreateThread(NULL, 0, ScanQueueWorker, &q, 0, NULL);
        if (h) th[made++] = h;
    }
    if (made) WaitForMultipleObjects(made, th, TRUE, INFINITE);
    for (int t = 0; t < made; t++) CloseHandle(th[t]);
    int total = 0;
    for (int i = 0; i < count; i++) total += jobs[idx[i]].result;
    return total;
}
static int PatchPid(DWORD pid, int target, int *outParsedWritten, int *outParsedVerified,
                    int *outParsedWriteFailed, int *outParsedUnread, SIZE_T *outT2, int *outT2N,
                    int byteMode, BOOL verifyOnly, ULONGLONG endTick, volatile LONG *cancel) {
    *outParsedWritten = 0;
    *outParsedVerified = 0;
    *outParsedWriteFailed = 0;
    *outParsedUnread = 0;
    *outT2N = 0;
    if (endTick && GetTickCount64() >= endTick) return 0;
    HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_VM_WRITE |
                           PROCESS_VM_OPERATION | SYNCHRONIZE, FALSE, pid);
    if (!h) return 0;
    int cap = 256;
    ScanJob *jobs = malloc(sizeof(ScanJob) * cap);
    int *idxP = malloc(sizeof(int) * cap);
    int *idxM = malloc(sizeof(int) * cap);
    if (!jobs || !idxP || !idxM) {
        free(jobs); free(idxP); free(idxM);
        CloseHandle(h);
        return 0;
    }
    int nj = 0, nP = 0, nM = 0;
    unsigned char *addr = NULL;
    MEMORY_BASIC_INFORMATION mbi;
    const SIZE_T SEG = 8 * 1024 * 1024;
    while (VirtualQueryEx(h, addr, &mbi, sizeof(mbi))) {
        SIZE_T base = (SIZE_T)mbi.BaseAddress;
        SIZE_T size = mbi.RegionSize;
        addr = (unsigned char*)(base + size);
        if (!WritableRegion(&mbi)) continue;
        int nseg = (int)((size + SEG - 1) / SEG);
        if (nseg <= 0) continue;
        if (nj + nseg > cap) {
            int ncap = cap;
            while (ncap < nj + nseg) ncap *= 2;
            ScanJob *njobs = malloc(sizeof(ScanJob) * ncap);
            int *np = malloc(sizeof(int) * ncap);
            int *nm = malloc(sizeof(int) * ncap);
            if (!njobs || !np || !nm) {
                free(njobs); free(np); free(nm);
                break;
            }
            memcpy(njobs, jobs, sizeof(ScanJob) * nj);
            memcpy(np, idxP, sizeof(int) * nP);
            memcpy(nm, idxM, sizeof(int) * nM);
            free(jobs); free(idxP); free(idxM);
            jobs = njobs; idxP = np; idxM = nm; cap = ncap;
        }
        for (SIZE_T so = 0; so < size; so += SEG) {
            SIZE_T scanLen = min(SEG, size - so);
            SIZE_T readLen = min(scanLen + 0x220, size - so);
            InitScanJob(&jobs[nj], h);
            jobs[nj].base = (unsigned char*)(base + so);
            jobs[nj].size = readLen;
            jobs[nj].scan = scanLen;
            jobs[nj].target = target;
            jobs[nj].byteMode = byteMode;
            jobs[nj].verifyOnly = verifyOnly;
            jobs[nj].endTick = endTick;
            jobs[nj].cancel = cancel;
            if (mbi.Type == MEM_PRIVATE) idxP[nP++] = nj;
            else idxM[nM++] = nj;
            nj++;
        }
    }
    // 先扫私有堆；找到 t2/t3 就不再扫文件映射的 COW 页。
    int total = RunScanJobs(jobs, idxP, nP);
    BOOL found = total > 0;
    for (int i = 0; i < nP && !found; i++)
        if (jobs[idxP[i]].parsedWritten > 0 || jobs[idxP[i]].t2n > 0) found = TRUE;
    if (!found) total += RunScanJobs(jobs, idxM, nM);
    for (int j = 0; j < nj; j++) {
        *outParsedWritten += jobs[j].parsedWritten;
        *outParsedVerified += jobs[j].parsedVerified;
        *outParsedWriteFailed += jobs[j].parsedWriteFailed;
        *outParsedUnread += jobs[j].parsedUnread;
        int nrec = min(jobs[j].t2n, (int)ARRAYSIZE(jobs[j].t2rec));
        for (int k = 0; k < nrec; k++)
            RecAddr(outT2, outT2N, 4, jobs[j].t2rec[k]);
    }
    free(jobs); free(idxP); free(idxM);
    CloseHandle(h);
    return total;
}

// DB2 原始副本（t2）出现后，运行时表（t3）通常在同一堆区几 MB 外，而且只在
// 载入界面生成前后存在很短一段时间。全量扫描一轮太慢，这里围绕 t2 地址开
// 一个 ±16 MB 的高频窗口，每 20 ms 扫一轮，直到抓到 t3 或窗口结束。
#define T2_SCAN_RADIUS 0x1000000
typedef struct { DWORD pid; int target; SIZE_T center[4]; int n; ULONGLONG endTick; } T2ScanJob;
static int ScanWindow(HANDLE h, unsigned char *buf, SIZE_T lo, SIZE_T hi, int target,
                      int *parsedWritten, int *parsedVerified, int *parsedWriteFailed, int *parsedUnread,
                      int byteMode, BOOL verifyOnly, ULONGLONG endTick) {
    int patched = 0;
    unsigned char *addr = (unsigned char*)lo;
    MEMORY_BASIC_INFORMATION mbi;
    while ((SIZE_T)addr < hi && VirtualQueryEx(h, addr, &mbi, sizeof(mbi))) {
        SIZE_T base = (SIZE_T)mbi.BaseAddress;
        SIZE_T next = base + mbi.RegionSize;
        if (WritableRegion(&mbi)) {
            SIZE_T s = base > lo ? base : lo;
            SIZE_T e = next < hi ? next : hi;
            for (SIZE_T off = s; off < e; off += 4 * 1024 * 1024) {
                if (endTick && GetTickCount64() >= endTick) return patched;  // 进程已过 2 分钟硬上限
                SIZE_T chunk = min(4 * 1024 * 1024, e - off);
                SIZE_T want = min(chunk + 0x220, e - off);
                SIZE_T read = 0;
                if (ReadProcessMemory(h, (BYTE*)off, buf, want, &read) && read > 0)
                    patched += ScanRegion(h, buf, read, off, target, chunk, parsedWritten, parsedVerified,
                                          parsedWriteFailed, parsedUnread, NULL, NULL, 0, byteMode, verifyOnly);
            }
        }
        if (next <= (SIZE_T)addr) break;
        addr = (unsigned char*)next;
    }
    return patched;
}
static DWORD WINAPI T2ScanThread(LPVOID p) {
    T2ScanJob *j = (T2ScanJob*)p;
    HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_VM_WRITE |
                           PROCESS_VM_OPERATION | SYNCHRONIZE, FALSE, j->pid);
    BOOL done = FALSE;
    if (h) {
        unsigned char *buf = malloc(4 * 1024 * 1024 + 0x220);
        if (buf) {
            while (g_thrRunning && GetTickCount64() < j->endTick) {
                // 锚点路径已命中并取消本目标：不再补扫。
                BOOL resolved = FALSE;
                EnterCriticalSection(&g_patchCS);
                for (int i = 0; i < g_targetCount; i++) {
                    if (g_targets[i].pid == j->pid && g_targets[i].target == j->target &&
                        g_targets[i].cancel) { resolved = TRUE; break; }
                }
                LeaveCriticalSection(&g_patchCS);
                if (resolved) break;
                int parsed = 0, parsedVerified = 0, parsedWriteFailed = 0, parsedUnread = 0;
                for (int c = 0; c < j->n; c++) {
                    if (j->endTick && GetTickCount64() >= j->endTick) break;
                    SIZE_T lo = j->center[c] > T2_SCAN_RADIUS ? j->center[c] - T2_SCAN_RADIUS : 0;
                    ScanWindow(h, buf, lo, j->center[c] + T2_SCAN_RADIUS, j->target,
                               &parsed, &parsedVerified, &parsedWriteFailed, &parsedUnread, 0, FALSE,
                               j->endTick);
                }
                if (parsedVerified > 0) {
                    VerifySetLocale(j->pid, 1);
                    if (!done) {
                        done = TRUE;
                        EnterCriticalSection(&g_patchCS);
                        for (int i = 0; i < g_targetCount; i++)
                            if (g_targets[i].pid == j->pid && g_targets[i].target == j->target) {
                                g_targets[i].parsedDone = TRUE;
                                break;
                        }
                        LeaveCriticalSection(&g_patchCS);
                    }
                    break;  // 回读成功即停：按“界面值写入一次后不会变”的假设，不再补扫后续副本
                } else if (parsedWriteFailed > 0) {
                    VerifySetLocale(j->pid, 5);
                } else if (parsedUnread > 0) {
                    VerifySetLocale(j->pid, 3);
                } else if (parsed > 0) {
                    VerifySetLocale(j->pid, 2);
                }
                if (WaitForSingleObject(h, 0) == WAIT_OBJECT_0) break;
                Sleep(20);
            }
            free(buf);
        }
        CloseHandle(h);
    }
    EnterCriticalSection(&g_patchCS);
    for (int i = 0; i < g_targetCount; i++) {
        if (g_targets[i].pid == j->pid && g_targets[i].target == j->target) {
            if (done) g_targets[i].parsedDone = TRUE;
            g_targets[i].t2Scan = FALSE;
            break;
        }
    }
    LeaveCriticalSection(&g_patchCS);
    free(j);
    return 0;
}

// 全量扫描实测可达 25 秒（跨进程读内存受换页限制），放在后台线程跑，避免
// 堵住状态轮询。同一时间只允许一个全量扫描。
typedef struct { DWORD pid; int target; ClientKind kind; BOOL verifyOnly; ULONGLONG endTick; ULONGLONG startFt; } FullScanJob;
static volatile LONG g_fullScanBusy = 0;
static int g_scanTurn = 0;
static BOOL AnchorLocaleReady(void);
static BOOL AnchorLocaleCalibrate(DWORD pid, ULONGLONG startFt, int target);
static BOOL AnchorLocaleProbe(DWORD pid, int target, int *outWritten, int *outVerified,
                              int *outFailed, int *outUnread, int *outReads);
typedef struct { DWORD pid; int target; ULONGLONG startFt; ULONGLONG endTick; } AnchorProbeArg;
static DWORD WINAPI AnchorProbeThread(LPVOID p);
static DWORD WINAPI FullScanThread(LPVOID p) {
    FullScanJob *j = (FullScanJob*)p;
    int parsedWritten = 0, parsedVerified = 0, parsedWriteFailed = 0, parsedUnread = 0;
    SIZE_T t2[4]; int t2n = 0;
    ULONGLONG t0 = GetTickCount64();
    int c = 0;
    volatile LONG *cancel = NULL;
    BOOL anchorProbeHit = FALSE;
    // 载入界面：锚点线程与全堆扫描并行跑，谁先命中谁负责；锚点命中会取消扫描。
    if (j->kind == CK_RETAIL) {
        if (j->verifyOnly) {
            if (!AnchorLocaleReady()) AnchorLocaleCalibrate(j->pid, j->startFt, j->target);
            if (AnchorLocaleReady()) {
                int w = 0, v = 0, f = 0, u = 0, rd = 0;
                if (AnchorLocaleProbe(j->pid, j->target, &w, &v, &f, &u, &rd)) {
                    parsedWritten = w; parsedVerified = v; parsedWriteFailed = f; parsedUnread = u;
                    c = w;
                    anchorProbeHit = TRUE;
                    PinLog("locale anchor pid=%lu reads=%d written=%d verified=%d unread=%d failed=%d (probe)",
                           (unsigned long)j->pid, rd, w, v, f, u);
                }
            }
        } else {
            BOOL startProbe = FALSE;
            EnterCriticalSection(&g_patchCS);
            for (int i = 0; i < g_targetCount; i++) {
                if (g_targets[i].pid == j->pid && g_targets[i].target == j->target &&
                    g_targets[i].startTime == j->startFt) {
                    g_targets[i].cancel = 0;
                    cancel = &g_targets[i].cancel;
                    if (!g_targets[i].anchorRun) {
                        g_targets[i].anchorRun = TRUE;
                        startProbe = TRUE;
                    }
                    break;
                }
            }
            LeaveCriticalSection(&g_patchCS);
            if (startProbe) {
                AnchorProbeArg *ap = (AnchorProbeArg*)malloc(sizeof(AnchorProbeArg));
                if (ap) {
                    ap->pid = j->pid; ap->target = j->target; ap->startFt = j->startFt; ap->endTick = j->endTick;
                    HANDLE t = CreateThread(NULL, 0, AnchorProbeThread, ap, 0, NULL);
                    if (t) CloseHandle(t);
                    else {
                        free(ap);
                        EnterCriticalSection(&g_patchCS);
                        for (int i = 0; i < g_targetCount; i++)
                            if (g_targets[i].pid == j->pid && g_targets[i].target == j->target &&
                                g_targets[i].startTime == j->startFt) { g_targets[i].anchorRun = FALSE; break; }
                        LeaveCriticalSection(&g_patchCS);
                    }
                } else {
                    EnterCriticalSection(&g_patchCS);
                    for (int i = 0; i < g_targetCount; i++)
                        if (g_targets[i].pid == j->pid && g_targets[i].target == j->target &&
                            g_targets[i].startTime == j->startFt) { g_targets[i].anchorRun = FALSE; break; }
                    LeaveCriticalSection(&g_patchCS);
                }
            }
        }
    }
    if (!anchorProbeHit) {
        c = PatchPid(j->pid, j->target, &parsedWritten, &parsedVerified, &parsedWriteFailed,
                     &parsedUnread, t2, &t2n, 0, j->verifyOnly, j->endTick, cancel);
        if (cancel && *cancel) {
            PinLog("scan canceled pid=%lu (anchor)", (unsigned long)j->pid);
            InterlockedExchange(&g_fullScanBusy, 0);
            free(j);
            return 0;
        }
        // 两字节前缀一个候选都没有：可能是客户端格式变了，用单字节预筛重扫一次。
        // 前缀配置缺失时 ScanRegion 本身已经走单字节路径，不要再重复扫一遍。
        if (g_expanPairsValid &&
            parsedWritten == 0 && parsedVerified == 0 && parsedWriteFailed == 0 &&
            parsedUnread == 0 && t2n == 0) {
            PinLog("scan pair miss pid=%lu, byte fallback", (unsigned long)j->pid);
            c = PatchPid(j->pid, j->target, &parsedWritten, &parsedVerified, &parsedWriteFailed,
                         &parsedUnread, t2, &t2n, 1, j->verifyOnly, j->endTick, cancel);
        }
    }
    ULONGLONG dur = GetTickCount64() - t0;
    if (dur >= 500)
        PinLog("scan slow pid=%lu ms=%llu", (unsigned long)j->pid, (unsigned long long)dur);
    if (parsedVerified > 0) VerifySetLocale(j->pid, 1);
    else if (parsedWriteFailed > 0) VerifySetLocale(j->pid, 5);
    else if (parsedUnread > 0) VerifySetLocale(j->pid, 3);
    else if (parsedWritten > 0) VerifySetLocale(j->pid, 2);
    else if (j->verifyOnly) VerifySetLocale(j->pid, 3);
    EnterCriticalSection(&g_patchCS);
    for (int i = 0; i < g_targetCount; i++) {
        if (g_targets[i].pid == j->pid && g_targets[i].target == j->target) {
            if (parsedWritten > 0) g_targets[i].parsedDone = TRUE;
            if (!j->verifyOnly && parsedVerified == 0 && t2n > 0 && !g_targets[i].t2Scan && g_targets[i].startTime) {
                FILETIME nft; GetSystemTimeAsFileTime(&nft);
                ULONGLONG nnow = ((ULONGLONG)nft.dwHighDateTime << 32) | nft.dwLowDateTime;
                ULONGLONG age = nnow > g_targets[i].startTime ? (nnow - g_targets[i].startTime) / 10000 : 0;
                ULONGLONG win = LocaleScanWindowMs();
                if (age < win && !(j->endTick && GetTickCount64() >= j->endTick)) {
                    T2ScanJob *tj = (T2ScanJob*)malloc(sizeof(T2ScanJob));
                    if (tj) {
                        tj->pid = j->pid; tj->target = j->target; tj->n = t2n;
                        for (int k = 0; k < t2n; k++) tj->center[k] = t2[k];
                        // 跟随到 t3 回读成功 / 进程退出 / 扫描窗口结束，不另设固定时长。
                        ULONGLONG span = win - age;
                        ULONGLONG tend = GetTickCount64() + span;
                        if (j->endTick && j->endTick < tend) tend = j->endTick;
                        tj->endTick = tend;
                        g_targets[i].t2Scan = TRUE;
                        HANDLE t = CreateThread(NULL, 0, T2ScanThread, tj, 0, NULL);
                        if (t) { CloseHandle(t); PinLog("t2 scan begin pid=%lu n=%d", (unsigned long)j->pid, t2n); }
                        else { g_targets[i].t2Scan = FALSE; free(tj); }
                    }
                }
            }
            if (c > 0 && !j->verifyOnly) {
                LogMsg(L"PID %lu: 已修改 %d 处 → 值 %d", (unsigned long)j->pid, c, j->target + 1);
                PinLog("locale patch pid=%lu count=%d target=%d", (unsigned long)j->pid, c, j->target);
            }
            break;
        }
    }
    LeaveCriticalSection(&g_patchCS);
    if (j->verifyOnly)
        PinLog("locale probe pid=%lu verified=%d written=%d unread=%d failed=%d",
               (unsigned long)j->pid, parsedVerified, parsedWritten, parsedUnread, parsedWriteFailed);
    InterlockedExchange(&g_fullScanBusy, 0);
    free(j);
    return 0;
}

// ============================================================================
// [05] 客户端偏移表与运行日志
// ============================================================================
// 版本相关偏移：exe 内置 "CN-WoW Patcher.ini" 只放通用设置，不含客户端偏移；
// 偏移由首次运行/客户端更新后的自动扫描写入
// %LOCALAPPDATA%\CN-WoW Patcher\CN-WoW Patcher.ini（唯一配置文件）。
typedef struct {
    DWORD uncensor_rva, sig_rva, region_rva, svc_rva, svc_value_off, locale_db_rva, violence_rva;
} ClientOffsets;
static ClientOffsets g_offRetail  = { 0 };
static ClientOffsets g_offForever = { 0 };
// 其他国服客户端同样是空配置，扫描后写入缓存；全 0 表示未适配（跳过）
static ClientOffsets g_offClassicEra   = { 0 };  // _classic_era_  永久 60
static ClientOffsets g_offAnniversary  = { 0 };  // _anniversary_  周年服（TBC）
static ClientOffsets g_offClassicTitan = { 0 };  // _classic_titan_ 时光服
static ClientOffsets g_offClassic      = { 0 };  // _classic_      熊猫人怀旧
// 客户端类型 -> ini 段名 / 偏移表（顺序与 ClientKind 枚举一致）。
typedef struct { const wchar_t *sec; ClientOffsets *off; } IniSection;
static const IniSection g_iniSections[] = {
    { L"retail",        &g_offRetail },
    { L"forever",       &g_offForever },
    { L"classic_era",   &g_offClassicEra },
    { L"anniversary",   &g_offAnniversary },
    { L"classic_titan", &g_offClassicTitan },
    { L"classic",       &g_offClassic },
};
#define INI_SECTION_COUNT ((int)(sizeof(g_iniSections) / sizeof(g_iniSections[0])))
static const wchar_t *SectionForKind(ClientKind k) {
    if ((unsigned)k >= (unsigned)INI_SECTION_COUNT) return NULL;
    return g_iniSections[k].sec;
}
static BOOL OffReady(const ClientOffsets *o) {
    // region_rva 只用于日志探测，不参与写入；svc_value_off 默认 0x120，缺失不阻止生效。
    return o && o->uncensor_rva && o->svc_rva && o->sig_rva;
}
static const ClientOffsets *OffForKind(ClientKind k) {
    if ((unsigned)k >= (unsigned)INI_SECTION_COUNT) return NULL;
    return g_iniSections[k].off;
}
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

// 启动时裁剪日志：从末尾回读最多 4 MiB，保留最近 19 个旧会话，当前会话另占 1 个。
// 运行中只追加不裁剪，日志文件本身可能超过 4 MiB。
#define PIN_LOG_MAX_SESSIONS 20
#define PIN_LOG_MAX_BYTES (4 * 1024 * 1024)

static void TrimPinLog(const wchar_t *path) {
    FILE *f = _wfopen(path, L"rb");
    if (!f) return;
    if (_fseeki64(f, 0, SEEK_END) != 0) { fclose(f); return; }
    long long sz = _ftelli64(f);
    if (sz <= 0) { fclose(f); return; }
    long long readStart = sz > PIN_LOG_MAX_BYTES ? sz - PIN_LOG_MAX_BYTES : 0;
    size_t len = (size_t)(sz - readStart);
    if (_fseeki64(f, readStart, SEEK_SET) != 0) { fclose(f); return; }
    char *buf = (char*)malloc(len + 1);
    if (!buf) { fclose(f); return; }
    size_t got = fread(buf, 1, len, f);
    fclose(f);
    buf[got] = 0;
    size_t base = 0;
    if (readStart > 0) {
        // 从中间读起时，丢掉第一行残片，只按完整行判断会话。
        char *nl = (char*)memchr(buf, '\n', got);
        if (!nl) { free(buf); return; }
        base = (size_t)(nl - buf) + 1;
    }
    const char *marker = "session start";
    size_t mlen = strlen(marker);
    size_t keep = base;
    int found = 0;
    size_t end = got;
    while (end > base) {
        while (end > base && buf[end - 1] == '\n') end--;  // 跳过行尾换行（含 CRLF）
        if (end <= base) break;
        size_t start = end;
        while (start > base && buf[start - 1] != '\n') start--;
        size_t span = end - start;
        BOOL plain = span >= mlen && memcmp(buf + start, marker, mlen) == 0;
        BOOL stamped = span >= mlen + 13 && memcmp(buf + start + 13, marker, mlen) == 0;
        if (plain || stamped) {
            // 行首可能是裸 "session start"，也可能带 PinLog 的 13 字节 "HH:MM:SS.mmm " 时间戳。
            // 当前会话的 session start 还没写：保留 19 个旧会话，加上当前共 20。
            if (++found == PIN_LOG_MAX_SESSIONS - 1) { keep = start; break; }
        }
        end = start;
    }
    if (readStart == 0 && keep == 0) { free(buf); return; }
    FILE *w = _wfopen(path, L"wb");
    if (!w) { free(buf); return; }
    fwrite(buf + keep, 1, got - keep, w);
    fclose(w);
    free(buf);
}

static FILE *g_pinLog = NULL;
static CRITICAL_SECTION g_pinFileCS;
static INIT_ONCE g_pinFileOnce = INIT_ONCE_STATIC_INIT;
static BOOL CALLBACK PinLogCsInit(PINIT_ONCE once, PVOID param, PVOID *ctx) {
    (void)once; (void)param; (void)ctx;
    InitializeCriticalSection(&g_pinFileCS);
    return TRUE;
}
static wchar_t g_pinLogDir[MAX_PATH];

// 配置和日志统一放 %LOCALAPPDATA%\CN-WoW Patcher：程序目录只读/中文/Program Files 都不受影响。
static BOOL AppDataDir(wchar_t *dir, DWORD cap) {
    wchar_t base[MAX_PATH] = L"";
    if (SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA | CSIDL_FLAG_CREATE, NULL, 0, base) != S_OK) {
        DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH);
        if (!n || n >= MAX_PATH) return FALSE;
    }
    if (_snwprintf(dir, cap, L"%ls\\CN-WoW Patcher", base) <= 0) return FALSE;
    CreateDirectoryW(dir, NULL);
    return TRUE;
}
static void PinLogInit(void) {
    wchar_t path[MAX_PATH * 2];
    wchar_t dir[MAX_PATH] = L"";
    if (AppDataDir(dir, MAX_PATH)) {
        _snwprintf(g_pinLogDir, MAX_PATH, L"%ls\\", dir);
        _snwprintf(path, ARRAYSIZE(path), L"%ls\\cnwow_pin.log", dir);
        TrimPinLog(path);
        g_pinLog = _wfopen(path, L"a");
    }
    if (!g_pinLog) {
        wchar_t tmp2[MAX_PATH] = L"";
        if (GetTempPathW(MAX_PATH, tmp2)) {
            wcscpy(g_pinLogDir, tmp2);
            _snwprintf(path, ARRAYSIZE(path), L"%ls%ls", tmp2, L"cnwow_pin.log");
            TrimPinLog(path);
            g_pinLog = _wfopen(path, L"a");
        }
    }
}
static void PinLog(const char *fmt, ...) {
    InitOnceExecuteOnce(&g_pinFileOnce, PinLogCsInit, NULL, NULL);
    EnterCriticalSection(&g_pinFileCS);
    if (!g_pinLog) PinLogInit();
    if (g_pinLog) {
        SYSTEMTIME st; GetLocalTime(&st);
        fprintf(g_pinLog, "%02d:%02d:%02d.%03d ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
        va_list ap; va_start(ap, fmt); vfprintf(g_pinLog, fmt, ap); va_end(ap);
        char nl = (char)10;
        fputc(nl, g_pinLog); fflush(g_pinLog);
    }
    LeaveCriticalSection(&g_pinFileCS);
}
// 含宽字符参数的日志走 UTF-8：窄字符 printf 的 %ls 在 C locale 下遇到中文会截断，
// 中文目录的 ini/游戏路径在日志里只剩 "E:\"，无法远程定位。
static void PinLogW(const wchar_t *fmt, ...) {
    InitOnceExecuteOnce(&g_pinFileOnce, PinLogCsInit, NULL, NULL);
    EnterCriticalSection(&g_pinFileCS);
    if (!g_pinLog) PinLogInit();
    if (g_pinLog) {
        wchar_t wbuf[1024];
        va_list ap; va_start(ap, fmt);
        _vsnwprintf(wbuf, 1024, fmt, ap);
        va_end(ap);
        wbuf[1023] = 0;
        char u8[4096];
        int n = WideCharToMultiByte(CP_UTF8, 0, wbuf, -1, u8, sizeof(u8), NULL, NULL);
        if (n > 1) {
            SYSTEMTIME st; GetLocalTime(&st);
            fprintf(g_pinLog, "%02d:%02d:%02d.%03d ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
            fwrite(u8, 1, (size_t)n - 1, g_pinLog);
            char nl = (char)10;
            fputc(nl, g_pinLog); fflush(g_pinLog);
        }
    }
    LeaveCriticalSection(&g_pinFileCS);
}
// ============================================================================
// [06] INI 配置与持久化
// ============================================================================
// 两层来源：%LOCALAPPDATA%\CN-WoW Patcher\CN-WoW Patcher.ini（自动扫描写回，
// 唯一配置文件；exe 同目录的 ini 不读取也不写入）
// exe 内置 RCDATA 默认值（发版时由仓库同名 ini 编译进来，仅含 [settings]）。
// 0 = 明确未配置（placeholder）；RVA 的 1..0xFFFF 视为写错，忽略该键。
#define INI_FILE_NAME L"CN-WoW Patcher.ini"

static wchar_t g_iniCachePath[1200];
static wchar_t g_iniActivePath[1200];  // 缓存 ini 存在时 == g_iniCachePath；不存在时为空（用内置资源）
// 按客户端类型记录最近写入成功的 ini，不改其它段的读取来源。
static PVOID volatile g_savedIniPath[CK_NONE];
// 启动整理 ini 的状态：被判定丢弃的段在写回成功前不能再从旧文件读出来；
// 已有 ini 读不出来时本次运行禁止写配置，避免默认值覆盖原文件。
enum { INI_STATE_OK = 0, INI_STATE_RETRY, INI_STATE_UNREADABLE };
static BOOL g_iniRejected[INI_SECTION_COUNT];
static int g_iniState = INI_STATE_OK;
static volatile BOOL g_injectAllowed = FALSE;
static volatile BOOL g_injectManualOff = FALSE;  // 用户手动关闭注入后，不再弹出开启建议
static volatile BOOL g_exitAfterGame = FALSE;    // 游戏正常运行后定时退出本程序
static ULONGLONG g_exitAt = 0;                   // 自动退出时间点；0 = 未安排
static volatile LONG g_injectHintShown = 0;
static volatile LONG g_injectRecommended = 0;  // 检测到真实失败：菜单里提示“建议开启”
static BOOL g_iniResolved = FALSE;

static const BYTE *g_resIni = NULL;
static DWORD g_resIniSize = 0;
static BOOL g_resIniTried = FALSE;

// 慢机器（注入模式已开）上运行时界面表可能晚于 20 秒才建立：界面扫描窗口
// 单独放宽。反和谐的默认值写入仍按 PATCH_ACTIVE_MS，出生窗口交给注入。
#define SLOW_LOCALE_SCAN_MS 90000
static ULONGLONG LocaleScanWindowMs(void) {
    return g_injectAllowed ? SLOW_LOCALE_SCAN_MS : PATCH_ACTIVE_MS;
}

static BOOL LoadResIni(void) {
    if (g_resIni) return TRUE;
    if (g_resIniTried) return FALSE;
    g_resIniTried = TRUE;
    HRSRC r = FindResourceW(NULL, MAKEINTRESOURCEW(1), RT_RCDATA);
    if (!r) return FALSE;
    DWORD sz = SizeofResource(NULL, r);
    HGLOBAL h = LoadResource(NULL, r);
    if (!h || !sz) return FALSE;
    const BYTE *p = (const BYTE*)LockResource(h);
    if (!p) return FALSE;
    if (sz >= 3 && p[0] == 0xEF && p[1] == 0xBB && p[2] == 0xBF) { p += 3; sz -= 3; }
    g_resIni = p;
    g_resIniSize = sz;
    return TRUE;
}

// 内存 INI 解析：内置默认值只用到 ASCII 键值，按行扫即可。
static BOOL ResIniString(const char *section, const char *key, char *out, size_t cap) {
    if (!out || !cap) return FALSE;
    out[0] = 0;
    if (!LoadResIni()) return FALSE;
    const char *p = (const char*)g_resIni, *end = p + g_resIniSize;
    size_t sl = strlen(section), kl = strlen(key);
    BOOL inSec = FALSE;
    while (p < end) {
        const char *line = p;
        const char *nl = (const char*)memchr(p, '\n', (size_t)(end - p));
        const char *lineEnd = nl ? nl : end;
        p = nl ? nl + 1 : end;
        const char *a = line, *b = lineEnd;
        while (a < b && (*a == ' ' || *a == '\t')) a++;
        while (b > a && (b[-1] == '\r' || b[-1] == ' ' || b[-1] == '\t')) b--;
        if (a == b || *a == ';' || *a == '#') continue;
        if (*a == '[') {
            const char *close = (const char*)memchr(a + 1, ']', (size_t)(b - (a + 1)));
            size_t n = close ? (size_t)(close - (a + 1)) : 0;
            inSec = close && n == sl && _strnicmp(a + 1, section, sl) == 0;
            continue;
        }
        if (!inSec) continue;
        const char *eq = (const char*)memchr(a, '=', (size_t)(b - a));
        if (!eq) continue;
        const char *ka = a, *kb = eq;
        while (kb > ka && (kb[-1] == ' ' || kb[-1] == '\t')) kb--;
        if ((size_t)(kb - ka) != kl || _strnicmp(ka, key, kl) != 0) continue;
        const char *va = eq + 1, *vb = b;
        while (va < vb && (*va == ' ' || *va == '\t')) va++;
        while (vb > va && (vb[-1] == ' ' || vb[-1] == '\t')) vb--;
        size_t vn = (size_t)(vb - va);
        if (vn >= cap) vn = cap - 1;
        memcpy(out, va, vn);
        out[vn] = 0;
        return TRUE;
    }
    return FALSE;
}
static BOOL ResIniWide(const wchar_t *section, const wchar_t *key, wchar_t *out, DWORD cap) {
    char sec[32], k[64], v[256];
    DWORD i = 0;
    for (; section[i] && i + 1 < sizeof(sec); i++) sec[i] = (char)section[i];
    sec[i] = 0;
    for (i = 0; key[i] && i + 1 < sizeof(k); i++) k[i] = (char)key[i];
    k[i] = 0;
    if (!ResIniString(sec, k, v, sizeof(v))) return FALSE;
    for (i = 0; v[i] && i + 1 < cap; i++) out[i] = (wchar_t)(unsigned char)v[i];
    out[i] = 0;
    return TRUE;
}

static BOOL ParseIniU32(const wchar_t *buf, BOOL small, DWORD *out) {
    wchar_t *end = NULL;
    unsigned long v = wcstoul(buf, &end, 0);
    while (end && (*end == L' ' || *end == L'\t' || *end == L'\r' || *end == L'\n')) end++;
    if (!end || *end || v >= 0x80000000UL || (!small && v != 0 && v < 0x10000UL)) return FALSE;
    *out = (DWORD)v;
    return TRUE;
}
static BOOL IniTryFile(const wchar_t *ini, const wchar_t *section, const wchar_t *key, BOOL small, DWORD *out) {
    wchar_t buf[64] = L"";
    GetPrivateProfileStringW(section, key, L"", buf, 64, ini);
    if (!buf[0]) return FALSE;
    if (!ParseIniU32(buf, small, out)) {
        PinLogW(L"ini ignore %ls/%ls=%ls", section, key, buf);
        return FALSE;
    }
    return TRUE;
}
// 读字符串键：ini 为空表示内置资源。用于 version / sha256。
static BOOL IniGetString(const wchar_t *ini, const wchar_t *section, const wchar_t *key,
                         wchar_t *out, DWORD cap) {
    if (out && cap) out[0] = 0;
    if (!out || cap < 2) return FALSE;
    if (!ini || !ini[0]) return ResIniWide(section, key, out, cap);
    DWORD n = GetPrivateProfileStringW(section, key, L"", out, cap, ini);
    return n > 0 && out[0] != 0;
}
// 读记录字段：优先该客户端最近写入成功的 ini，其次启动时选定的来源，最后内置配置。
static BOOL ReadRecordedKey(ClientKind kind, const wchar_t *key, wchar_t *out, DWORD cap) {
    const wchar_t *sec = SectionForKind(kind);
    if (!sec || !out || !cap) return FALSE;
    const wchar_t *ini = InterlockedCompareExchangePointer(&g_savedIniPath[kind], NULL, NULL);
    if (!ini && !g_iniRejected[kind]) ini = g_iniActivePath;
    BOOL ok = FALSE;
    if (ini && ini[0]) ok = IniGetString(ini, sec, key, out, cap);
    if (!ok) ok = IniGetString(NULL, sec, key, out, cap);
    return ok;
}
// version / sha256 两键齐全才是完整的构建记录（日志用）；sig 校验通过后，
// 日志直接用记录值，不重算 Wow.exe 的 SHA256（100+ MB，启动窗口里不合算）。
static BOOL ReadRecordedBuild(ClientKind kind, wchar_t *ver, DWORD vcap, wchar_t *sha, DWORD scap) {
    if (!sha || !scap) return FALSE;
    return ReadRecordedKey(kind, L"version", ver, vcap) && ReadRecordedKey(kind, L"sha256", sha, scap);
}
static BOOL IniTryRes(const wchar_t *section, const wchar_t *key, BOOL small, DWORD *out) {
    wchar_t buf[64] = L"";
    if (!ResIniWide(section, key, buf, 64)) return FALSE;
    if (!ParseIniU32(buf, small, out)) {
        PinLog("res ini ignore %ls/%ls=%ls", section, key, buf);
        return FALSE;
    }
    return TRUE;
}

static ULONGLONG IniFileTime(const wchar_t *path) {
    WIN32_FILE_ATTRIBUTE_DATA fd;
    if (!path || !path[0] || !GetFileAttributesExW(path, GetFileExInfoStandard, &fd)) return 0;
    return ((ULONGLONG)fd.ftLastWriteTime.dwHighDateTime << 32) | fd.ftLastWriteTime.dwLowDateTime;
}
// 只关联 %LOCALAPPDATA% 下的缓存 ini；exe 同目录的 ini 不读取也不写入。
static void ResolveIniSources(void) {
    if (g_iniResolved) return;
    g_iniResolved = TRUE;
    g_iniCachePath[0] = 0;
    g_iniActivePath[0] = 0;
    wchar_t dir[MAX_PATH] = L"";
    if (AppDataDir(dir, MAX_PATH))
        _snwprintf(g_iniCachePath, 1200, L"%ls\\%ls", dir, INI_FILE_NAME);
    ULONGLONG cacheT = IniFileTime(g_iniCachePath);
    if (cacheT) wcscpy(g_iniActivePath, g_iniCachePath);
    PinLogW(L"ini cache=%ls source=%ls", g_iniCachePath[0] ? g_iniCachePath : L"?",
            g_iniActivePath[0] ? L"cache" : L"embedded");
}
// 启动时可写性探测：提前发现 %LOCALAPPDATA% 配置目录/ini 不可写（权限、只读、
// 杀软拦截），不必等首次扫描保存时才失败。只建/删探针临时文件、以写权限打开
// 已有 ini 但不截断，不改动配置内容。
static BOOL IniWriteProbe(void) {
    if (!g_iniCachePath[0]) return FALSE;
    wchar_t probe[1280];
    _snwprintf(probe, 1280, L"%ls.probe.tmp", g_iniCachePath);
    DeleteFileW(probe);
    FILE *f = _wfopen(probe, L"wb");
    BOOL w = FALSE;
    if (f) {
        w = fwrite("x", 1, 1, f) == 1;
        if (fclose(f) != 0) w = FALSE;
        DeleteFileW(probe);
    }
    if (!w) return FALSE;
    if (GetFileAttributesW(g_iniCachePath) != INVALID_FILE_ATTRIBUTES) {
        HANDLE h = CreateFileW(g_iniCachePath, GENERIC_WRITE,
                               FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h == INVALID_HANDLE_VALUE) return FALSE;
        CloseHandle(h);
    }
    return TRUE;
}

// 解析客户端版本：必须正好 4 段十进制数，每段至多 10 位且 <= 0x7FFFFFFF（防溢出），
// 第一段不能为 0。这里只校验格式和数值范围，不验证版本是否真实发布。
static BOOL ParseClientVersion(const wchar_t *s, int out[4]) {
    if (!s) return FALSE;
    while (*s == L' ' || *s == L'\t') s++;
    int v[4];
    for (int i = 0; i < 4; i++) {
        if (*s < L'0' || *s > L'9') return FALSE;
        unsigned long long n = 0;
        int digits = 0;
        while (*s >= L'0' && *s <= L'9') {
            if (++digits > 10) return FALSE;
            n = n * 10 + (unsigned long long)(*s - L'0');
            if (n > 0x7FFFFFFFULL) return FALSE;
            s++;
        }
        v[i] = (int)n;
        if (i < 3) {
            if (*s != L'.') return FALSE;
            s++;
        }
    }
    while (*s == L' ' || *s == L'\t' || *s == L'\r' || *s == L'\n') s++;
    if (*s || v[0] == 0) return FALSE;
    for (int i = 0; i < 4; i++) out[i] = v[i];
    return TRUE;
}

// 客户端版本是否相同：按 4 段数字比较（容忍前导零/空格），解析失败退回字符串。
static BOOL ClientVersionSame(const wchar_t *a, const wchar_t *b) {
    int va[4], vb[4];
    if (ParseClientVersion(a, va) && ParseClientVersion(b, vb)) {
        for (int i = 0; i < 4; i++)
            if (va[i] != vb[i]) return FALSE;
        return TRUE;
    }
    return a && b && _wcsicmp(a, b) == 0;
}

// patcher 版本（如 v1.37.0）：可带 v，正好 3 段十进制，每段 <= 999。
// 用于 [settings] app_ver / inject_ver 的校验与回退比较。
static BOOL ParseAppVersion(const wchar_t *s, int out[3]) {
    if (!s) return FALSE;
    while (*s == L' ' || *s == L'\t') s++;
    if (*s == L'v' || *s == L'V') s++;
    int v[3];
    for (int i = 0; i < 3; i++) {
        if (*s < L'0' || *s > L'9') return FALSE;
        int n = 0, digits = 0;
        while (*s >= L'0' && *s <= L'9') {
            if (++digits > 3) return FALSE;
            n = n * 10 + (int)(*s - L'0');
            s++;
        }
        v[i] = n;
        if (i < 2) {
            if (*s != L'.') return FALSE;
            s++;
        }
    }
    while (*s == L' ' || *s == L'\t' || *s == L'\r' || *s == L'\n') s++;
    if (*s) return FALSE;
    for (int i = 0; i < 3; i++) out[i] = v[i];
    return TRUE;
}

static int CmpAppVersion(const int a[3], const int b[3]) {
    for (int i = 0; i < 3; i++)
        if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    return 0;
}

// 判定客户端段是否保留：缓存 version 必须合法；内置有合法版本时要求版本号不同
// （回退到旧客户端的情况也算不同），内置没有有效版本（如自测环境）时只要合法就保留。
static BOOL IniSectionVersionKeep(const wchar_t *ini, const wchar_t *sec) {
    wchar_t iv[64] = L"", ev[64] = L"";
    int a[4], b[4];
    if (!IniGetString(ini, sec, L"version", iv, 64) || !ParseClientVersion(iv, a)) return FALSE;
    if (!IniGetString(NULL, sec, L"version", ev, 64) || !ParseClientVersion(ev, b)) return TRUE;
    for (int i = 0; i < 4; i++)
        if (a[i] != b[i]) return TRUE;
    return FALSE;
}

// 段是否完整：version 合法，且 uncensor_rva / svc_rva / sig_rva 三项都非 0；
// svc_value_off 可以省略，写了就必须非 0。
static BOOL IniSectionComplete(const wchar_t *ini, const wchar_t *sec) {
    wchar_t ver[64] = L"";
    int v4[4];
    if (!IniGetString(ini, sec, L"version", ver, 64) || !ParseClientVersion(ver, v4)) return FALSE;
    DWORD v = 0;
    if (!IniTryFile(ini, sec, L"uncensor_rva", FALSE, &v) || !v) return FALSE;
    if (!IniTryFile(ini, sec, L"svc_rva", FALSE, &v) || !v) return FALSE;
    if (!IniTryFile(ini, sec, L"sig_rva", FALSE, &v) || !v) return FALSE;
    if (IniTryFile(ini, sec, L"svc_value_off", TRUE, &v) && !v) return FALSE;  // 缺失按默认 0x120
    return TRUE;
}

static void W2U8(const wchar_t *w, char *out, int cap) {
    if (!out || cap <= 0) return;
    out[0] = 0;
    if (!w) return;
    WideCharToMultiByte(CP_UTF8, 0, w, -1, out, cap, NULL, NULL);
}

// ini 写入锁：pin 线程的首次/更新扫描与界面锚点校准线程会同时写缓存 ini，
// 同进程内两条线程共用同一个 .PID.tmp 临时文件，必须串行化（临界区可重入）。
static CRITICAL_SECTION g_iniSaveCS;
static INIT_ONCE g_iniSaveOnce = INIT_ONCE_STATIC_INIT;
static BOOL CALLBACK IniSaveCsInit(PINIT_ONCE once, PVOID param, PVOID *ctx) {
    (void)once; (void)param; (void)ctx;
    InitializeCriticalSection(&g_iniSaveCS);
    return TRUE;
}
static void IniSaveLock(void) {
    InitOnceExecuteOnce(&g_iniSaveOnce, IniSaveCsInit, NULL, NULL);
    EnterCriticalSection(&g_iniSaveCS);
}
static void IniSaveUnlock(void) { LeaveCriticalSection(&g_iniSaveCS); }

// 读取整个 ini 文件。文件不存在按空内容处理（*missing = TRUE）；读取失败返回 FALSE 并记日志。
static BOOL IniLoadRaw(const wchar_t *path, const wchar_t *who, char **out, long *outLen, BOOL *missing) {
    *out = NULL;
    *outLen = 0;
    if (missing) *missing = FALSE;
    FILE *f = _wfopen(path, L"rb");
    if (!f) {
        if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) {
            if (missing) *missing = TRUE;
            return TRUE;
        }
        PinLogW(L"%ls read fail path=%ls", who, path);
        return FALSE;
    }
    BOOL ok = FALSE;
    char *data = NULL;
    long len = 0;
    if (fseek(f, 0, SEEK_END) == 0) {
        len = ftell(f);
        if (len >= 0 && fseek(f, 0, SEEK_SET) == 0) {
            if (len == 0) {
                ok = TRUE;
            } else {
                data = (char*)malloc((size_t)len);
                if (data && fread(data, 1, (size_t)len, f) == (size_t)len) ok = TRUE;
            }
        }
    }
    fclose(f);
    if (!ok) {
        PinLogW(L"%ls read fail path=%ls", who, path);
        free(data);
        return FALSE;
    }
    *out = data;
    *outLen = len;
    return TRUE;
}

// 写临时文件后原子替换目标 ini；失败时清理临时文件并记日志。
static BOOL IniAtomicWrite(const wchar_t *path, const wchar_t *who, const char *out, size_t o) {
    wchar_t tmp[1280];
    _snwprintf(tmp, 1280, L"%ls.%lu.tmp", path, (unsigned long)GetCurrentProcessId());
    FILE *w = _wfopen(tmp, L"wb");
    if (!w) {
        PinLogW(L"%ls write fail path=%ls", who, tmp);
        return FALSE;
    }
    BOOL ok = fwrite(out, 1, o, w) == o;
    if (fclose(w) != 0) ok = FALSE;
    if (ok && !MoveFileExW(tmp, path, MOVEFILE_REPLACE_EXISTING)) ok = FALSE;
    if (!ok) {
        DeleteFileW(tmp);
        PinLogW(L"%ls write fail path=%ls", who, path);
    }
    return ok;
}

// 换行风格：原文件出现过 CRLF 就沿用 CRLF，否则用 LF；空文件用 CRLF。
static const char *IniNewline(const char *data, long len) {
    if (!len || !data) return "\r\n";
    for (long i = 0; i + 1 < len; i++)
        if (data[i] == '\r' && data[i + 1] == '\n') return "\r\n";
    return "\n";
}
static long IniBomSize(const char *data, long len) {
    return data && len >= 3 && (unsigned char)data[0] == 0xEF &&
           (unsigned char)data[1] == 0xBB && (unsigned char)data[2] == 0xBF ? 3 : 0;
}
// 原始行：p/n 为去掉行首空白和行尾换行后的内容；next 是下一行的起点。
typedef struct { const char *p; size_t n; long next; } IniRawLine;
static IniRawLine IniNextLine(const char *data, long len, long start) {
    long e = start;
    while (e < len && data[e] != '\n') e++;
    long next = e < len ? e + 1 : e;
    long cs = start, ce = e;
    if (ce > cs && data[ce - 1] == '\r') ce--;
    while (cs < ce && (data[cs] == ' ' || data[cs] == '\t')) cs++;
    return (IniRawLine){ data + cs, (size_t)(ce - cs), next };
}
// 段头匹配：忽略行首缩进、方括号内空格和大小写。
static BOOL IniLineIsSection(const IniRawLine *ln, const char *name) {
    if (!ln->n || ln->p[0] != '[') return FALSE;
    const char *p = ln->p + 1, *e = ln->p + ln->n;
    const char *rb = (const char*)memchr(p, ']', (size_t)(e - p));
    if (rb) e = rb;
    while (p < e && (*p == ' ' || *p == '\t')) p++;
    while (e > p && (e[-1] == ' ' || e[-1] == '\t')) e--;
    size_t n = (size_t)(e - p);
    return n == strlen(name) && _strnicmp(p, name, n) == 0;
}
static BOOL IniLineIsComment(const IniRawLine *ln) {
    return ln->n && (ln->p[0] == ';' || ln->p[0] == '#');
}
// 旧格式散落在客户端段里的共用设置键（inject / inject_ver / exit_after_game）。
static BOOL IniLineIsLegacySetting(const IniRawLine *ln) {
    if (!ln->n || ln->p[0] == ';' || ln->p[0] == '#') return FALSE;
    size_t n = 0;
    while (n < ln->n && ln->p[n] != '=' && ln->p[n] != ' ' && ln->p[n] != '\t') n++;
    return (n == 6 && _strnicmp(ln->p, "inject", n) == 0) ||
           (n == 10 && _strnicmp(ln->p, "inject_ver", n) == 0) ||
           (n == 15 && _strnicmp(ln->p, "exit_after_game", n) == 0);
}
static BOOL IniOutAppend(char *out, size_t cap, size_t *o, const char *p, size_t n) {
    if (*o + n > cap) return FALSE;
    memcpy(out + *o, p, n);
    *o += n;
    return TRUE;
}
// 客户端段按 CRLF 生成；目标文件是 LF 时转成 LF 再写入。
static size_t IniEmitBlock(char *out, const char *block, const char *nl) {
    if (nl[0] == '\r') {
        size_t n = strlen(block);
        memcpy(out, block, n);
        return n;
    }
    size_t n = 0;
    for (; *block; block++)
        if (*block != '\r') out[n++] = *block;
    return n;
}

// 重写 ini 的公共开头：复制原 BOM，按原换行风格写出规范化 [settings] 段；
// 返回写入后的偏移，同时带出 BOM 长度和换行符供后续逐行处理。
static size_t IniEmitSettingsHeader(char *out, size_t cap, const char *data, long len,
                                    BOOL injectOn, BOOL exitOn, BOOL writeVer,
                                    long *outBom, const char **outNl) {
    long bom = IniBomSize(data, len);
    const char *nl = IniNewline(data, len);
    char verA[32] = "";
    W2U8(APP_VER, verA, (int)sizeof(verA));
    size_t o = 0;
    if (bom) { memcpy(out, data, (size_t)bom); o += (size_t)bom; }
    // UTF-8 BOM 紧贴 [settings] 时系统 profile API 读不到首段；BOM 后先换行。
    o += (size_t)snprintf(out + o, cap - o, "%s[settings]%s", bom ? nl : "", nl);
    o += (size_t)snprintf(out + o, cap - o, "inject = %d%s", injectOn ? 1 : 0, nl);
    if (writeVer) o += (size_t)snprintf(out + o, cap - o, "inject_ver = %s%s", verA, nl);
    o += (size_t)snprintf(out + o, cap - o, "exit_after_game = %d%s", exitOn ? 1 : 0, nl);
    o += (size_t)snprintf(out + o, cap - o, "app_ver = %s%s", verA, nl);
    o += (size_t)snprintf(out + o, cap - o, "%s", nl);
    *outBom = bom;
    *outNl = nl;
    return o;
}

// 启动整理被判丢弃的段：保存前按当前文件内容复查一次（用户可能已解除占用或还原备份）。
static BOOL IniSectionStillDrop(const wchar_t *path, int i) {
    const wchar_t *sec = g_iniSections[i].sec;
    wchar_t keys[8];
    if (GetPrivateProfileSectionW(sec, keys, ARRAYSIZE(keys), path) == 0) return FALSE;
    if (!IniSectionComplete(path, sec)) return TRUE;
    wchar_t appVer[64] = L"";
    int cur[3], rec[3];
    BOOL trust = FALSE;
    if (ParseAppVersion(APP_VER, cur) &&
        IniGetString(path, L"settings", L"app_ver", appVer, 64) &&
        ParseAppVersion(appVer, rec) && CmpAppVersion(rec, cur) >= 0)
        trust = TRUE;
    return !trust && !IniSectionVersionKeep(path, sec);
}

// 由调用方持有 IniSaveLock。把 [settings] 和可选的客户端段合并成一次原子替换：
// 清掉旧 [settings] 与散落的旧格式键、丢弃无效段，保留其余段/注释与换行风格。
// 启动整理未能写回（旧文件被占用）时，在本次保存中一并完成整理。
static BOOL IniWriteFile(const wchar_t *path, const wchar_t *who,
                         const wchar_t *section, const char *block) {
    if (!path || !path[0] || g_iniState == INI_STATE_UNREADABLE) return FALSE;
    char *data = NULL;
    long len = 0;
    BOOL missing = FALSE;
    if (!IniLoadRaw(path, who, &data, &len, &missing)) { free(data); return FALSE; }
    if (missing) { free(data); data = NULL; len = 0; }
    size_t cap = (size_t)len + 8192 + (block ? strlen(block) + 64 : 0);
    char *out = (char*)malloc(cap);
    if (!out) { free(data); return FALSE; }
    long bom = 0;
    const char *nl = "\r\n";
    // 只切换自动退出/自动保存时保留“未选择”和“手动关闭”的区别：没手动选过就不写 inject_ver。
    size_t o = IniEmitSettingsHeader(out, cap, data, len, g_injectAllowed, g_exitAfterGame,
                                     g_injectAllowed || g_injectManualOff, &bom, &nl);
    char secName[32] = "";
    if (section) W2U8(section, secName, (int)sizeof(secName));
    BOOL haveBlock = block && block[0] && secName[0];
    BOOL drop[INI_SECTION_COUNT];
    ZeroMemory(drop, sizeof(drop));
    if (g_iniState == INI_STATE_RETRY) {
        for (int i = 0; i < INI_SECTION_COUNT; i++)
            if (g_iniRejected[i] && IniSectionStillDrop(path, i)) drop[i] = TRUE;
    }
    BOOL inSettings = FALSE, skipSection = FALSE, preamble = TRUE, ok = TRUE;
    for (long i = bom; data && i < len && ok;) {
        long ls = i;
        IniRawLine ln = IniNextLine(data, len, i);
        i = ln.next;
        size_t rawN = (size_t)(i - ls);
        if (ln.n && ln.p[0] == '[') {
            inSettings = FALSE;
            skipSection = FALSE;
            preamble = FALSE;
            if (IniLineIsSection(&ln, "settings")) { inSettings = TRUE; continue; }
            if (section && IniLineIsSection(&ln, secName)) {
                if (haveBlock) {
                    o += IniEmitBlock(out + o, block, nl);
                    haveBlock = FALSE;
                }
                skipSection = TRUE;
                continue;
            }
            for (int k = 0; k < INI_SECTION_COUNT; k++) {
                char nm[32] = "";
                W2U8(g_iniSections[k].sec, nm, (int)sizeof(nm));
                if (drop[k] && IniLineIsSection(&ln, nm)) { skipSection = TRUE; break; }
            }
            if (skipSection) continue;
            ok = IniOutAppend(out, cap, &o, data + ls, rawN);
            continue;
        }
        if (inSettings) {
            if (IniLineIsComment(&ln)) ok = IniOutAppend(out, cap, &o, data + ls, rawN);
            continue;
        }
        if (skipSection) continue;
        if (IniLineIsLegacySetting(&ln)) continue;
        if (preamble && !ln.n) continue;
        ok = IniOutAppend(out, cap, &o, data + ls, rawN);
    }
    if (ok && haveBlock) {
        if (o > 0 && out[o - 1] != '\n')
            ok = IniOutAppend(out, cap, &o, nl, strlen(nl));
        if (ok) o += IniEmitBlock(out + o, block, nl);
    }
    BOOL wok = FALSE;
    if (ok) {
        wok = IniAtomicWrite(path, who, out, o);
        if (wok && g_iniState == INI_STATE_RETRY) {
            g_iniState = INI_STATE_OK;
            ZeroMemory(g_iniRejected, sizeof(g_iniRejected));
        }
    }
    free(out);
    free(data);
    return wok;
}

static BOOL IniWriteSettings(const wchar_t *path) {
    IniSaveLock();
    BOOL ok = IniWriteFile(path, L"ini settings", NULL, NULL);
    IniSaveUnlock();
    return ok;
}

// 启动整理 ini 的结果：0 完成/无需改写，1 已判定但写回失败（下次保存时重试），2 读不出来。
#define INI_REC_OK 0
#define INI_REC_RETRY 1
#define INI_REC_UNREADABLE 2

// 每次启动都整理 ini：客户端段必须完整才保留——app_ver 为当前版本或更新
// （用户回退旧 exe）时直接保留，其余情况要求版本不同于内置配置；有段被丢弃
// 就重写文件，并把 [settings] 的 app_ver 刷新为当前版本。
// 写回失败（文件被占用）也不丢已读到的选择：本次仍按整理结果生效，下次保存时重试。
static int IniReconcileOnUpdate(const wchar_t *path) {
    ZeroMemory(g_iniRejected, sizeof(g_iniRejected));
    if (!path || !path[0]) return INI_REC_OK;
    if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) return INI_REC_OK;
    char *data = NULL;
    long len = 0;
    BOOL missing = FALSE;
    if (!IniLoadRaw(path, L"ini reconcile", &data, &len, &missing) || missing) {
        free(data);
        return INI_REC_UNREADABLE;
    }
    long bom = IniBomSize(data, len);
    const char *nl = IniNewline(data, len);
    // 系统 profile API 读不到紧贴 UTF-8 BOM 的段头：先补一个换行再读。
    if (bom && len > bom) {
        IniRawLine first = IniNextLine(data, len, bom);
        if (first.n && first.p[0] == '[') {
            size_t nn = strlen(nl);
            char *fixed = (char*)malloc((size_t)len + nn);
            if (!fixed) { free(data); return INI_REC_UNREADABLE; }
            memcpy(fixed, data, (size_t)bom);
            memcpy(fixed + bom, nl, nn);
            memcpy(fixed + bom + nn, data + bom, (size_t)(len - bom));
            BOOL wok = IniAtomicWrite(path, L"ini fix bom", fixed, (size_t)len + nn);
            free(fixed);
            if (!wok) { free(data); return INI_REC_UNREADABLE; }
        }
    }

    wchar_t appVer[64] = L"", injVer[64] = L"";
    DWORD inj = 0, exitg = 0;
    BOOL haveInj = IniTryFile(path, L"settings", L"inject", TRUE, &inj);
    BOOL haveExit = IniTryFile(path, L"settings", L"exit_after_game", TRUE, &exitg);
    BOOL haveInjVer = IniGetString(path, L"settings", L"inject_ver", injVer, 64);

    int curApp[3] = {0}, recApp[3] = {0}, recInj[3] = {0};
    BOOL markerValid = ParseAppVersion(APP_VER, curApp) &&
                       IniGetString(path, L"settings", L"app_ver", appVer, 64) &&
                       ParseAppVersion(appVer, recApp);
    int cmp = markerValid ? CmpAppVersion(recApp, curApp) : -1;
    BOOL markerOk = markerValid && cmp == 0;
    BOOL markerNewer = markerValid && cmp > 0;
    BOOL markerTrust = markerOk || markerNewer;
    // inject 记录：同版本要求 inject_ver 与当前版本一致；升级/回退后旧版本的
    // inject_ver 仍算有效（写回时刷新），这样文件暂时无法替换也不会丢选择。
    BOOL injVerValid = haveInj && haveInjVer && ParseAppVersion(injVer, recInj) &&
                       (!markerOk || CmpAppVersion(recInj, curApp) == 0);

    // 先把开关选择按整理后的结果载入；写回失败时旧文件还在，不能再用旧文件覆盖。
    if (injVerValid) {
        g_injectAllowed = inj ? TRUE : FALSE;
        g_injectManualOff = inj ? FALSE : TRUE;
    }
    if (haveExit) g_exitAfterGame = exitg ? TRUE : FALSE;

    BOOL complete[INI_SECTION_COUNT] = {0};
    BOOL rewrite = !markerOk || (haveInjVer && !injVerValid);
    for (int i = 0; i < INI_SECTION_COUNT; i++) {
        const wchar_t *sec = g_iniSections[i].sec;
        wchar_t keys[8];
        BOOL present = GetPrivateProfileSectionW(sec, keys, ARRAYSIZE(keys), path) != 0;
        complete[i] = present && IniSectionComplete(path, sec);
        BOOL keep = complete[i] && (markerTrust || IniSectionVersionKeep(path, sec));
        g_iniRejected[i] = present && !keep;
        if (g_iniRejected[i]) rewrite = TRUE;
        // 旧缓存里非正式服段残留的 locale_db_rva 顺手清掉（段本身保留）。
        wchar_t locTmp[64] = L"";
        if (present && wcscmp(sec, L"retail") != 0 &&
            IniGetString(path, sec, L"locale_db_rva", locTmp, 64))
            rewrite = TRUE;
    }

    if (!rewrite) { free(data); return INI_REC_OK; }
    // 只有改写或丢段时才留决策日志，避免每次启动多一行。
    {
        char appU[64] = "", keepU[96] = "";
        W2U8(appVer, appU, (int)sizeof(appU));
        size_t kn = 0;
        for (int i = 0; i < INI_SECTION_COUNT; i++) {
            if (!complete[i] || g_iniRejected[i]) continue;
            char secU[32] = "";
            W2U8(g_iniSections[i].sec, secU, (int)sizeof(secU));
            int n = snprintf(keepU + kn, sizeof(keepU) - kn, "%s%s", kn ? "," : "", secU);
            if (n <= 0 || (size_t)n >= sizeof(keepU) - kn) break;
            kn += (size_t)n;
        }
        const char *mark = !appVer[0] ? "none" :
                           !markerValid ? "bad" :
                           markerOk ? "ok" : markerNewer ? "rollback" : "update";
        PinLog("ini reconcile marker=%s app=%s cur=%ls inj=%s rewrite=%d keep=%s",
               mark, appU[0] ? appU : "?", APP_VER,
               injVerValid ? "ok" : haveInjVer ? "bad" : "none",
               (int)rewrite, keepU[0] ? keepU : "-");
    }
    for (int i = 0; i < INI_SECTION_COUNT; i++) {
        if (!g_iniRejected[i]) continue;
        char secU[32] = "";
        W2U8(g_iniSections[i].sec, secU, (int)sizeof(secU));
        PinLog("ini drop section=%s reason=%s", secU, complete[i] ? "samever" : "incomplete");
    }

    size_t cap = (size_t)len + 16384;
    char *out = (char*)malloc(cap);
    if (!out) { free(data); return INI_REC_RETRY; }
    long outBom = bom;
    const char *outNl = nl;
    // inject_ver 无效（乱填/缺失）时不算有效绑定，inject 一并归零，等用户重新确认。
    size_t o = IniEmitSettingsHeader(out, cap, data, len,
                                     (injVerValid && inj) ? 1 : 0,
                                     (haveExit && exitg) ? 1 : 0, injVerValid,
                                     &outBom, &outNl);
    (void)outBom;
    (void)outNl;
    // 首个段之前的注释保留在 [settings] 之后（跳过空行和旧格式设置键）。
    for (long i = bom; data && i < len;) {
        long ls = i;
        IniRawLine ln = IniNextLine(data, len, i);
        i = ln.next;
        if (ln.n && ln.p[0] == '[') break;
        if (!ln.n || IniLineIsLegacySetting(&ln)) continue;
        size_t n = (size_t)(i - ls);
        if (o + n <= cap) { memcpy(out + o, data + ls, n); o += n; }
    }

    for (int i = 0; i < INI_SECTION_COUNT && o + 1536 < cap; i++) {
        if (!complete[i] || g_iniRejected[i]) continue;
        const wchar_t *sec = g_iniSections[i].sec;
        wchar_t ver[64] = L"", sha[80] = L"", expan[128] = L"";
        char verU[64] = "", shaU[96] = "", expanU[160] = "", secU[32] = "";
        IniGetString(path, sec, L"version", ver, 64);
        BOOL hasSha = IniGetString(path, sec, L"sha256", sha, 80);
        BOOL hasExp = (wcscmp(sec, L"retail") == 0) &&
                      IniGetString(path, sec, L"expan_pairs", expan, 128);
        W2U8(sec, secU, (int)sizeof(secU));
        W2U8(ver, verU, (int)sizeof(verU));
        if (hasSha) W2U8(sha, shaU, (int)sizeof(shaU));
        if (hasExp) W2U8(expan, expanU, (int)sizeof(expanU));
        DWORD u = 0, sv = 0, rg = 0, sg = 0, vi = 0, loc = 0, voff = 0;
        IniTryFile(path, sec, L"uncensor_rva", FALSE, &u);
        IniTryFile(path, sec, L"svc_rva", FALSE, &sv);
        IniTryFile(path, sec, L"region_rva", FALSE, &rg);
        IniTryFile(path, sec, L"sig_rva", FALSE, &sg);
        IniTryFile(path, sec, L"violence_rva", FALSE, &vi);
        IniTryFile(path, sec, L"locale_db_rva", FALSE, &loc);
        IniTryFile(path, sec, L"svc_value_off", TRUE, &voff);
        char block[1536];
        int bo = 0;
        bo += snprintf(block + bo, sizeof(block) - bo, "[%s]%s", secU, nl);
        bo += snprintf(block + bo, sizeof(block) - bo, "version = %s%s", verU, nl);
        if (hasSha) bo += snprintf(block + bo, sizeof(block) - bo, "sha256 = %s%s", shaU, nl);
        if (hasExp) bo += snprintf(block + bo, sizeof(block) - bo, "expan_pairs = %s%s", expanU, nl);
        bo += snprintf(block + bo, sizeof(block) - bo,
                       "uncensor_rva = 0x%lX%ssig_rva      = 0x%lX%sregion_rva   = 0x%lX%ssvc_rva      = 0x%lX%s",
                       (unsigned long)u, nl, (unsigned long)sg, nl, (unsigned long)rg, nl, (unsigned long)sv, nl);
        // 载入界面锚点只用于正式服。
        if (wcscmp(sec, L"retail") == 0)
            bo += snprintf(block + bo, sizeof(block) - bo,
                           "locale_db_rva = 0x%lX%s", (unsigned long)loc, nl);
        bo += snprintf(block + bo, sizeof(block) - bo,
                       "violence_rva = 0x%lX%s", (unsigned long)vi, nl);
        if (voff && voff != DEFAULT_SVC_VALUE_OFF)
            bo += snprintf(block + bo, sizeof(block) - bo, "svc_value_off = 0x%lX%s", (unsigned long)voff, nl);
        bo += snprintf(block + bo, sizeof(block) - bo, "%s", nl);
        if (bo > 0 && (size_t)bo < sizeof(block) && o + (size_t)bo <= cap) {
            memcpy(out + o, block, (size_t)bo); o += (size_t)bo;
        }
    }

    BOOL ok = IniAtomicWrite(path, L"ini reconcile", out, o);
    free(data);
    free(out);
    if (!ok) return INI_REC_RETRY;
    ZeroMemory(g_iniRejected, sizeof(g_iniRejected));
    return INI_REC_OK;
}

static void ApplyIniOffsetsRes(void) {
    for (int i = 0; i < INI_SECTION_COUNT; i++) {
        ClientOffsets *o = g_iniSections[i].off;
        DWORD v;
        if (IniTryRes(g_iniSections[i].sec, L"uncensor_rva", FALSE, &v)) o->uncensor_rva = v;
        if (IniTryRes(g_iniSections[i].sec, L"sig_rva", FALSE, &v)) o->sig_rva = v;
        if (IniTryRes(g_iniSections[i].sec, L"region_rva", FALSE, &v)) o->region_rva = v;
        if (IniTryRes(g_iniSections[i].sec, L"svc_rva", FALSE, &v)) o->svc_rva = v;
        if (IniTryRes(g_iniSections[i].sec, L"svc_value_off", TRUE, &v)) o->svc_value_off = v;
        if (IniTryRes(g_iniSections[i].sec, L"locale_db_rva", FALSE, &v)) o->locale_db_rva = v;
        if (IniTryRes(g_iniSections[i].sec, L"violence_rva", FALSE, &v)) o->violence_rva = v;
    }
    // 共用设置统一在 [settings]；inject 只信任与当前 patcher 版本匹配的记录。
    DWORD v = 0;
    wchar_t iv[64] = L"";
    int curApp[3] = {0}, recInj[3] = {0};
    if (IniGetString(NULL, L"settings", L"inject_ver", iv, 64) &&
        ParseAppVersion(iv, recInj) && ParseAppVersion(APP_VER, curApp) &&
        CmpAppVersion(recInj, curApp) == 0 &&
        IniTryRes(L"settings", L"inject", TRUE, &v)) {
        g_injectAllowed = v ? TRUE : FALSE;
        g_injectManualOff = v ? FALSE : TRUE;
    }
    if (IniTryRes(L"settings", L"exit_after_game", TRUE, &v))
        g_exitAfterGame = v ? TRUE : FALSE;
}
static void ApplyIniOffsetsFile(const wchar_t *ini) {
    for (int i = 0; i < INI_SECTION_COUNT; i++) {
        if (g_iniRejected[i]) continue;
        ClientOffsets *o = g_iniSections[i].off;
        DWORD v;
        if (IniTryFile(ini, g_iniSections[i].sec, L"uncensor_rva", FALSE, &v)) o->uncensor_rva = v;
        if (IniTryFile(ini, g_iniSections[i].sec, L"sig_rva", FALSE, &v)) o->sig_rva = v;
        if (IniTryFile(ini, g_iniSections[i].sec, L"region_rva", FALSE, &v)) o->region_rva = v;
        if (IniTryFile(ini, g_iniSections[i].sec, L"svc_rva", FALSE, &v)) o->svc_rva = v;
        if (IniTryFile(ini, g_iniSections[i].sec, L"svc_value_off", TRUE, &v)) o->svc_value_off = v;
        if (IniTryFile(ini, g_iniSections[i].sec, L"locale_db_rva", FALSE, &v)) o->locale_db_rva = v;
        if (IniTryFile(ini, g_iniSections[i].sec, L"violence_rva", FALSE, &v)) o->violence_rva = v;
    }
    // 共用设置已由 IniReconcileOnUpdate 按整理结果载入（写回失败时也生效）。
}

static int LoadOffsets(void) {
    ResolveIniSources();
    ZeroMemory(g_iniRejected, sizeof(g_iniRejected));
    g_iniState = INI_STATE_OK;
    // 先铺内置默认，再整理/读取缓存 ini（整理决定会覆盖开关选择）。
    ApplyIniOffsetsRes();
    if (g_iniActivePath[0]) {
        int rc = IniReconcileOnUpdate(g_iniActivePath);
        if (rc == INI_REC_UNREADABLE) {
            g_iniState = INI_STATE_UNREADABLE;
            g_iniActivePath[0] = 0;
        } else {
            if (rc == INI_REC_RETRY) g_iniState = INI_STATE_RETRY;
            ApplyIniOffsetsFile(g_iniActivePath);
        }
    }
    PinLog("ini loaded retail(u=0x%lX svc=0x%lX region=0x%lX sig=0x%lX loc=0x%lX viol=0x%lX) "
           "forever(u=0x%lX svc=0x%lX region=0x%lX sig=0x%lX viol=0x%lX)",
           (unsigned long)g_offRetail.uncensor_rva, (unsigned long)g_offRetail.svc_rva,
           (unsigned long)g_offRetail.region_rva, (unsigned long)g_offRetail.sig_rva,
           (unsigned long)g_offRetail.locale_db_rva, (unsigned long)g_offRetail.violence_rva,
           (unsigned long)g_offForever.uncensor_rva, (unsigned long)g_offForever.svc_rva,
           (unsigned long)g_offForever.region_rva, (unsigned long)g_offForever.sig_rva,
           (unsigned long)g_offForever.violence_rva);
    PinLog("ini clients classic_era=%d anniversary=%d classic_titan=%d classic=%d (1=已配置)",
           OffReady(&g_offClassicEra), OffReady(&g_offAnniversary),
           OffReady(&g_offClassicTitan), OffReady(&g_offClassic));
    return g_iniState;
}

static BOOL ScanHex(wchar_t c, int *v) {
    if (c >= L'0' && c <= L'9') { *v = c - L'0'; return TRUE; }
    if (c >= L'a' && c <= L'f') { *v = c - L'a' + 10; return TRUE; }
    if (c >= L'A' && c <= L'F') { *v = c - L'A' + 10; return TRUE; }
    return FALSE;
}
// ini [retail] expan_pairs（0x0600, 0x403F 两个 16 位前缀，或 06 00, 40 3F 四个字节）。
static void LoadExpanPairs(void) {
    ResolveIniSources();
    wchar_t buf[128] = L"";
    BOOL got = FALSE;
    if (g_iniActivePath[0] && !g_iniRejected[CK_RETAIL]) {
        GetPrivateProfileStringW(L"retail", L"expan_pairs", L"", buf, 128, g_iniActivePath);
        got = buf[0] != 0;
    }
    // 缓存没有时回退内置资源；当前内置不提供 expan_pairs，
    // 缺失时退回单字节扫描。
    if (!got) ResIniWide(L"retail", L"expan_pairs", buf, 128);
    unsigned vals[4];
    int n = 0;
    const wchar_t *p = buf;
    while (*p && n < 4) {
        int nib = 0;
        while (*p && !ScanHex(*p, &nib)) p++;
        if (!*p) break;
        wchar_t *end = NULL;
        unsigned long v = wcstoul(p, &end, 16);
        if (end == p || v > 0xFFFF) break;
        vals[n++] = (unsigned)v;
        p = end;
    }
    if (n == 2) {
        g_expanPairs[0][0] = (unsigned char)(vals[0] >> 8);
        g_expanPairs[0][1] = (unsigned char)(vals[0] & 0xFF);
        g_expanPairs[1][0] = (unsigned char)(vals[1] >> 8);
        g_expanPairs[1][1] = (unsigned char)(vals[1] & 0xFF);
        g_expanPairsValid = TRUE;
    } else if (n == 4 && vals[0] <= 0xFF && vals[1] <= 0xFF && vals[2] <= 0xFF && vals[3] <= 0xFF) {
        g_expanPairs[0][0] = (unsigned char)vals[0];
        g_expanPairs[0][1] = (unsigned char)vals[1];
        g_expanPairs[1][0] = (unsigned char)vals[2];
        g_expanPairs[1][1] = (unsigned char)vals[3];
        g_expanPairsValid = TRUE;
    } else {
        g_expanPairsValid = FALSE;
    }
    if (g_expanPairsValid)
        PinLog("expan_pairs t2=%02X%02X desc=%02X%02X",
               g_expanPairs[0][0], g_expanPairs[0][1], g_expanPairs[1][0], g_expanPairs[1][1]);
    else
        PinLog("expan_pairs missing/invalid (using byte scan)");
}

// ============================================================================
// [07] 首次运行时扫描偏移
// ============================================================================
// 从正在运行（登录界面 .text 已解密）的客户端里抓 RVA，写回 ini。
// 检测模式与 tools/scan_offsets.py 一致：
//   overrideArchive 字符串 -> LEA ref -> sete bl + store bl
//   region：返回 5 的小 getter（mov eax,[rip]; ret）+ 直接 caller
//   svc_value_off：svc 指针对象里的 overrideArchive 名 + 后面的 1.0/1/1 值字段
typedef struct { DWORD va, size; } PeSection;

// ---- PE 映像头解析与校验 ----
// 扫描和偏移校验共用。Windows 加载器/客户端会改写映射头里的少数字段（Machine、
// SizeOfHeaders、NumberOfRvaAndSizes 等），所以解析内存映像时不要求这些字段与
// 磁盘一致；比较"内存映像是不是磁盘上这份 exe"只比稳定字段和节表的映射列。
#define PE_SECT_MAX 96
typedef struct {
    DWORD imageSize;
    DWORD timeDateStamp;
    WORD secCount;
    WORD optSize;
    IMAGE_SECTION_HEADER secs[PE_SECT_MAX];
} PeLayout;

typedef struct { HANDLE h; BYTE *base; } PeMemCtx;
typedef struct { FILE *file; } PeFileCtx;

static BOOL PeMemRead(void *ctx, DWORD rva, void *buf, DWORD len) {
    PeMemCtx *m = (PeMemCtx*)ctx;
    SIZE_T got = 0;
    return ReadProcessMemory(m->h, m->base + rva, buf, len, &got) && got == len;
}
static BOOL PeFileRead(void *ctx, DWORD rva, void *buf, DWORD len) {
    PeFileCtx *f = (PeFileCtx*)ctx;
    if (_fseeki64(f->file, (__int64)rva, SEEK_SET) != 0) return FALSE;
    return fread(buf, 1, len, f->file) == len;
}
static DWORD PeSecSpan(const IMAGE_SECTION_HEADER *s) {
    return s->Misc.VirtualSize ? s->Misc.VirtualSize : s->SizeOfRawData;
}
// 解析 PE32+ 头与节表；mapped=TRUE 用于进程内映射映像（部分字段可被改写）。
static BOOL PeParseHeader(BOOL (*rd)(void*, DWORD, void*, DWORD), void *ctx, BOOL mapped, PeLayout *out) {
    IMAGE_DOS_HEADER dos;
    IMAGE_FILE_HEADER fh;
    IMAGE_OPTIONAL_HEADER64 opt;
    DWORD ntSig = 0, optAt, tabAt, tabBytes;
    if (!rd(ctx, 0, &dos, sizeof(dos))) return FALSE;
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < (LONG)sizeof(dos) ||
        dos.e_lfanew > 0x10000) return FALSE;
    if (!rd(ctx, (DWORD)dos.e_lfanew, &ntSig, sizeof(ntSig)) || ntSig != IMAGE_NT_SIGNATURE) return FALSE;
    if (!rd(ctx, (DWORD)dos.e_lfanew + 4, &fh, sizeof(fh))) return FALSE;
    if (!mapped && fh.Machine != IMAGE_FILE_MACHINE_AMD64) return FALSE;
    if (!fh.NumberOfSections || fh.NumberOfSections > PE_SECT_MAX ||
        fh.SizeOfOptionalHeader < sizeof(IMAGE_OPTIONAL_HEADER64)) return FALSE;
    optAt = (DWORD)dos.e_lfanew + 4 + (DWORD)sizeof(fh);
    if (!rd(ctx, optAt, &opt, sizeof(opt))) return FALSE;
    if (opt.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC || !opt.SizeOfImage) return FALSE;
    if (!mapped && (!opt.SizeOfHeaders || opt.SizeOfHeaders > opt.SizeOfImage ||
                    optAt + fh.SizeOfOptionalHeader > opt.SizeOfHeaders)) return FALSE;
    tabAt = optAt + fh.SizeOfOptionalHeader;
    tabBytes = (DWORD)fh.NumberOfSections * (DWORD)sizeof(IMAGE_SECTION_HEADER);
    if (mapped) {
        if (tabAt > opt.SizeOfImage || tabBytes > opt.SizeOfImage - tabAt) return FALSE;
    } else {
        if (tabAt > opt.SizeOfHeaders || tabBytes > opt.SizeOfHeaders - tabAt) return FALSE;
    }
    memset(out, 0, sizeof(*out));
    out->imageSize = opt.SizeOfImage;
    out->timeDateStamp = fh.TimeDateStamp;
    out->secCount = fh.NumberOfSections;
    out->optSize = fh.SizeOfOptionalHeader;
    for (WORD i = 0; i < fh.NumberOfSections; i++) {
        IMAGE_SECTION_HEADER *s = &out->secs[i];
        if (!rd(ctx, tabAt + (DWORD)i * (DWORD)sizeof(*s), s, sizeof(*s))) return FALSE;
        DWORD span = PeSecSpan(s);
        if (!span) continue;
        if (s->VirtualAddress >= opt.SizeOfImage || span > opt.SizeOfImage - s->VirtualAddress) return FALSE;
        if (!mapped && s->VirtualAddress < opt.SizeOfHeaders) return FALSE;
    }
    for (WORD i = 0; i < fh.NumberOfSections; i++) {
        DWORD a0 = out->secs[i].VirtualAddress, al = PeSecSpan(&out->secs[i]);
        if (!al) continue;
        for (WORD j = i + 1; j < fh.NumberOfSections; j++) {
            DWORD b0 = out->secs[j].VirtualAddress, bl = PeSecSpan(&out->secs[j]);
            if (!bl) continue;
            if (a0 < b0 + bl && b0 < a0 + al) return FALSE;
        }
    }
    return TRUE;
}
static BOOL PeLoadMem(HANDLE h, BYTE *base, PeLayout *out) {
    PeMemCtx m;
    m.h = h; m.base = base;
    return PeParseHeader(PeMemRead, &m, TRUE, out);
}
static BOOL PeLoadFile(const wchar_t *path, PeLayout *out) {
    if (!path || !path[0]) return FALSE;
    FILE *f = _wfopen(path, L"rb");
    if (!f) return FALSE;
    PeFileCtx c;
    c.file = f;
    BOOL ok = PeParseHeader(PeFileRead, &c, FALSE, out);
    fclose(f);
    return ok;
}
// 内存映射映像与磁盘 exe 是否同一份：只比稳定字段和节表的映射列。
static BOOL PeSameImage(const PeLayout *mem, const PeLayout *disk) {
    if (mem->imageSize != disk->imageSize || mem->timeDateStamp != disk->timeDateStamp ||
        mem->secCount != disk->secCount || mem->optSize != disk->optSize) return FALSE;
    for (WORD i = 0; i < mem->secCount; i++) {
        const IMAGE_SECTION_HEADER *a = &mem->secs[i], *b = &disk->secs[i];
        if (memcmp(a->Name, b->Name, IMAGE_SIZEOF_SHORT_NAME) != 0 ||
            a->VirtualAddress != b->VirtualAddress || a->Misc.VirtualSize != b->Misc.VirtualSize ||
            a->Characteristics != b->Characteristics) return FALSE;
    }
    return TRUE;
}
static const IMAGE_SECTION_HEADER *PeSectionOf(const PeLayout *img, DWORD rva, DWORD len) {
    for (WORD i = 0; i < img->secCount; i++) {
        const IMAGE_SECTION_HEADER *s = &img->secs[i];
        DWORD span = PeSecSpan(s);
        if (!span || rva < s->VirtualAddress) continue;
        DWORD off = rva - s->VirtualAddress;
        if (off <= span && len <= span - off) return s;
    }
    return NULL;
}
// 代码节：可执行、可读、不可写。
static BOOL PeSecCode(const IMAGE_SECTION_HEADER *s) {
    return s && (s->Characteristics & (IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE)) ==
                (IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ);
}
// 数据节：可读、可写、不可执行。
static BOOL PeSecData(const IMAGE_SECTION_HEADER *s) {
    return s && (s->Characteristics & (IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE)) ==
                (IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE);
}
// 可读、不可执行的数据段（字符串字面量可能在 .rdata/.data/.rodata）。
static BOOL PeSecReadable(const IMAGE_SECTION_HEADER *s) {
    return s && (s->Characteristics & IMAGE_SCN_MEM_READ) && !(s->Characteristics & IMAGE_SCN_MEM_EXECUTE);
}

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

// [rva, rva+len) 是否落在模块的可写 PE 节：1 是，0 否，-1 PE 头读不到（不确定）。
static int RvaWritable(HANDLE h, BYTE *base, DWORD rva, DWORD len) {
    IMAGE_DOS_HEADER dos;
    if (!ReadProcessMemory(h, base, &dos, sizeof(dos), NULL)) return -1;
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew <= 0 || dos.e_lfanew > 0x1000) return -1;
    BYTE hdr[4 + 20];
    if (!ReadProcessMemory(h, base + dos.e_lfanew, hdr, sizeof(hdr), NULL)) return -1;
    if (*(DWORD*)hdr != IMAGE_NT_SIGNATURE) return -1;
    WORD num = *(WORD*)(hdr + 4 + 2);
    WORD opt = *(WORD*)(hdr + 4 + 16);
    if (!num || num > 64) return -1;
    BYTE secs[64 * 40];
    if (!ReadProcessMemory(h, base + dos.e_lfanew + 4 + 20 + opt, secs, num * 40, NULL)) return -1;
    for (WORD i = 0; i < num; i++) {
        IMAGE_SECTION_HEADER *s = (IMAGE_SECTION_HEADER*)(secs + i * 40);
        DWORD va = s->VirtualAddress;
        DWORD vs = s->Misc.VirtualSize ? s->Misc.VirtualSize : s->SizeOfRawData;
        if (rva < va) continue;
        DWORD off = rva - va;
        if (off > vs || len > vs - off) continue;
        return (s->Characteristics & IMAGE_SCN_MEM_WRITE) ? 1 : 0;
    }
    return 0;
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

// violenceLevel 回调：zhCN/koKR 的档位上限被写成 1（绿血）。特征序列
//   cmp eax,4; je L1; mov ecx,2; cmp eax,1; jne L2; L1: mov ecx,1; L2: mov eax,[global]
// 从紧跟其后的 mov eax,[rip+disp] 里取出运行时档位全局（相对 .text 节的偏移）。
static DWORD FindViolenceRva(const BYTE *tx, DWORD size) {
    for (DWORD i = 0; i + 26 <= size; i++) {
        if (tx[i] != 0x83 || tx[i + 1] != 0xF8 || tx[i + 2] != 0x04 || tx[i + 3] != 0x74) continue;
        if (tx[i + 5] != 0xB9 || *(DWORD*)(tx + i + 6) != 2) continue;
        if (tx[i + 10] != 0x83 || tx[i + 11] != 0xF8 || tx[i + 12] != 0x01 || tx[i + 13] != 0x75) continue;
        if (tx[i + 15] != 0xB9 || *(DWORD*)(tx + i + 16) != 1) continue;
        if (tx[i + 20] != 0x8B || tx[i + 21] != 0x05) continue;
        if ((int)i + 5 + (signed char)tx[i + 4] != (int)i + 15) continue;
        if ((int)i + 15 + (signed char)tx[i + 14] != (int)i + 20) continue;
        return i + 26 + (DWORD)*(int*)(tx + i + 22);
    }
    return 0;
}

// 扫描并校验 violenceLevel 运行时全局：读 .text、跑特征、确认目标可写且当前值 ≤2。
// 成功返回 TRUE，*out 为全局 RVA。正式服/无限服/经典系所有客户端共用。
// .text 有几十 MB，按 1MB 分块流式扫描（尾部留 32 字节重叠），避免每次启动
// 都 malloc 整个代码段（实测 12.1.7.71423 的 .text 约 72MB）。
static BOOL TryScanViolenceRva(HANDLE h, BYTE *base, DWORD *out) {
    PeSection text;
    if (!GetPeSection(h, base, ".text", &text)) return FALSE;
    const DWORD CH = 1024 * 1024, OV = 32;
    BYTE *buf = (BYTE*)malloc(CH + OV);
    if (!buf) return FALSE;
    DWORD found = 0;
    for (DWORD pos = 0; pos < text.size; ) {
        DWORD chunk = text.size - pos;
        if (chunk > CH) chunk = CH;
        DWORD want = chunk + OV;
        if (pos + want > text.size) want = text.size - pos;
        SIZE_T got = 0;
        if (!ReadProcessMemory(h, base + text.va + pos, buf, want, &got) || got < 26) break;
        DWORD off = FindViolenceRva(buf, (DWORD)got);
        if (off) { found = pos + off; break; }
        if (got < want) break;
        pos += chunk;
    }
    free(buf);
    if (!found) return FALSE;
    DWORD rva = text.va + found;
    if (RvaWritable(h, base, rva, (DWORD)sizeof(DWORD)) == 0) return FALSE;
    DWORD cur = 0;
    if (ReadProcessMemory(h, base + rva, &cur, 4, NULL) && cur > 2) return FALSE;
    *out = rva;
    return TRUE;
}

#define CT_CAP (1u << 22)
// voff 必须落在 [SVC_VOFF_MIN, SVC_VOFF_MAX]、4 字节对齐，且前一槽是指向 "1"/"0"
// 字面量的字符串视图指针；否则视为假偏移（来自旧 ini 或邻堆同形数据）。
static BOOL SvcValueOffUsable(HANDLE h, ULONG_PTR obj, DWORD voff) {
    if (!obj || voff < SVC_VOFF_MIN || voff > SVC_VOFF_MAX || (voff & 3)) return FALSE;
    ULONGLONG p = 0;
    if (!ReadProcessMemory(h, (PVOID)(obj + voff - 8), &p, 8, NULL)) return FALSE;
    if (p < 0x10000ULL || p >= 0x0001000000000000ULL) return FALSE;
    char sb[2] = {0, 0};
    if (!ReadProcessMemory(h, (PVOID)(ULONG_PTR)p, sb, 2, NULL)) return FALSE;
    return sb[1] == 0 && (sb[0] == '1' || sb[0] == '0');
}
// 实际读取/写入用的三元组偏移：fullViews 下先校验，不合法回退默认值。
static DWORD SvcEffectiveValueOff(HANDLE h, ULONGLONG svcObj, DWORD voff, BOOL fullViews) {
    if (!voff) voff = DEFAULT_SVC_VALUE_OFF;
    if (fullViews && svcObj && !SvcValueOffUsable(h, (ULONG_PTR)svcObj, voff))
        return DEFAULT_SVC_VALUE_OFF;
    return voff;
}
static SIZE_T ReadObjPrefix(HANDLE h, ULONGLONG addr, BYTE *buf, SIZE_T cap);
static BOOL ObjHasName(HANDLE h, const BYTE *buf, SIZE_T got);
// 配置偏移一致性校验（与扫描同一套规则，不做全量扫描）：
//   sig_rva 处是 sete bl (0F 94 C3)，位于可执行只读节；之前 0x400 字节内
//   有一条 RIP 相对 LEA 引用 "overrideArchive" 字符串；
//   其后 0x200 字节内有 mov [rip+disp32], bl (88 1D) 写到 uncensor_rva，
//   且 uncensor_rva 位于可写不可执行节、当前默认值只能是 0/1；
//   svc_rva 必须等于 uncensor_rva - 0xB8 且 8 字节对齐，同样在可写节；
//   diskPe 非空时（磁盘 exe 的解析结果），内存映像的稳定字段/节表还须与之一致。
// 防止 ini 半过期（sig 碰巧还在、uncensor/svc 却是不配套的旧值）或 PE 头被
// 改写时照写错地址。
static BOOL VerifyConfiguredOffsets(HANDLE h, BYTE *base, DWORD sigRva, DWORD uncRva,
                                    DWORD svcRva, BOOL *sigOk, const PeLayout *diskPe) {
    if (sigOk) *sigOk = FALSE;
    if (!sigRva || !uncRva || !svcRva) return FALSE;
    BYTE win[0x203];
    SIZE_T got = ReadObjPrefix(h, (ULONGLONG)(ULONG_PTR)(base + sigRva), win, sizeof(win));
    if (got < 3 || win[0] != 0x0F || win[1] != 0x94 || win[2] != 0xC3) return FALSE;
    if (sigOk) *sigOk = TRUE;
    if (uncRva < 0xB8 || svcRva != uncRva - 0xB8 || (svcRva & 7)) return FALSE;
    PeLayout img;
    if (!PeLoadMem(h, base, &img)) return FALSE;
    if (diskPe && !PeSameImage(&img, diskPe)) return FALSE;
    const IMAGE_SECTION_HEADER *sigSec = PeSectionOf(&img, sigRva, 3);
    const IMAGE_SECTION_HEADER *uncSec = PeSectionOf(&img, uncRva, 1);
    const IMAGE_SECTION_HEADER *svcSec = PeSectionOf(&img, svcRva, 8);
    if (!PeSecCode(sigSec) || !PeSecData(uncSec) || !PeSecData(svcSec)) return FALSE;
    unsigned char cur = 0xFF;
    SIZE_T one = 0;
    if (!ReadProcessMemory(h, base + uncRva, &cur, 1, &one) || one != 1 || cur > 1) return FALSE;
    BOOL storeOk = FALSE;
    for (SIZE_T k = 3; k + 6 <= got && k + 6 <= 0x200; k++) {
        if (win[k] != 0x88 || win[k + 1] != 0x1D) continue;
        int d = *(const int*)(win + k + 2);
        if ((DWORD)(sigRva + (DWORD)k + 6 + (DWORD)d) == uncRva) { storeOk = TRUE; break; }
    }
    if (!storeOk) return FALSE;
    // 签名前 0x400 字节内须有指向 "overrideArchive" 字符串的 RIP 相对 LEA。
    DWORD back = sigRva - sigSec->VirtualAddress;
    if (back > 0x400) back = 0x400;
    if (back < 7) return FALSE;
    DWORD winStart = sigRva - back;
    BYTE lea[0x400];
    SIZE_T lg = 0;
    if (!ReadProcessMemory(h, base + winStart, lea, back, &lg) || lg != back) return FALSE;
    for (DWORD p = 0; p + 7 <= back; p++) {
        if ((lea[p] & 0xF8) != 0x48 || lea[p + 1] != 0x8D || (lea[p + 2] & 0xC7) != 0x05) continue;
        int d = *(const int*)(lea + p + 3);
        DWORD at = winStart + p + 7 + (DWORD)d;
        const IMAGE_SECTION_HEADER *strSec = PeSectionOf(&img, at, 16);
        if (!PeSecReadable(strSec)) continue;
        char name[16];
        SIZE_T ng = 0;
        if (!ReadProcessMemory(h, base + at, name, sizeof(name), &ng) || ng != sizeof(name)) continue;
        if (memcmp(name, "overrideArchive", 15) == 0 && name[15] == 0) return TRUE;
    }
    return FALSE;
}
// 扫描候选的接受条件：签名必须在可执行只读节、写入目标在可写不可执行节，
// 且当前默认值只能是 0/1。
static BOOL PeCandidateOk(HANDLE h, BYTE *base, const PeLayout *img, DWORD sigRva, DWORD uncRva) {
    const IMAGE_SECTION_HEADER *a = PeSectionOf(img, sigRva, 3);
    const IMAGE_SECTION_HEADER *b = PeSectionOf(img, uncRva, 1);
    if (!PeSecCode(a) || !PeSecData(b)) return FALSE;
    unsigned char cur = 0xFF;
    SIZE_T got = 0;
    return ReadProcessMemory(h, base + uncRva, &cur, 1, &got) && got == 1 && cur <= 1;
}
static BOOL ScanWowOffsets(HANDLE h, BYTE *base, ClientOffsets *out) {
    memset(out, 0, sizeof(*out));
    PeLayout img;
    if (!PeLoadMem(h, base, &img)) {
        PinLog("scan: pe image invalid");
        return FALSE;
    }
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
    for (DWORD i = 0; i + 7 < text.size && !sigRva; i++) {
        if ((tx[i] & 0xF8) != 0x48 || tx[i + 1] != 0x8D || (tx[i + 2] & 0xC7) != 0x05) continue;
        int disp = *(int*)(tx + i + 3);
        if (text.va + i + 7 + disp != strRva) continue;
        DWORD win = (text.size - i > 0x400) ? 0x400 : (text.size - i);
        for (DWORD j = 0; j + 3 < win && !sigRva; j++) {
            if (tx[i + j] != 0x0F || tx[i + j + 1] != 0x94 || tx[i + j + 2] != 0xC3) continue;
            DWORD after = i + j + 0x200;
            if (after > text.size) after = text.size;
            for (DWORD k = i + j + 3; k + 6 <= after; k++) {
                if (tx[k] != 0x88 || tx[k + 1] != 0x1D) continue;
                int d2 = *(int*)(tx + k + 2);
                DWORD csig = text.va + i + j;
                DWORD cunc = (text.va + k) + 6 + d2;
                if (!PeCandidateOk(h, base, &img, csig, cunc)) continue;
                sigRva = csig;
                uncRva = cunc;
                break;
            }
        }
    }
    if (!sigRva || !uncRva) {
        PinLog("scan: registration signature not found");
        free(tx);
        return FALSE;
    }

    DWORD violRva = FindViolenceRva(tx, text.size);
    if (violRva) violRva += text.va;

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
    BOOL nameFound = FALSE, tripleFound = FALSE;
    if (ReadProcessMemory(h, base + (uncRva - 0xB8), &svcPtr, 8, NULL) && svcPtr) {
        BYTE obj[0x400];
        SIZE_T got = ReadObjPrefix(h, svcPtr, obj, sizeof(obj));
        if (got >= 0x18 && ObjHasName(h, obj, got)) {
            nameFound = TRUE;
            DWORD namePos = 0;
            DWORD start = SVC_VOFF_MIN;
            if (MemFind(obj, (DWORD)got, "overrideArchive", &namePos) &&
                namePos + 15 > start)
                start = namePos + 15;  // 名称之后才是默认值字段
            DWORD cand = 0;
            BOOL multi = FALSE;
            for (DWORD k = (start + 3) & ~3u; k <= SVC_VOFF_MAX && k + 12 <= got; k += 4) {
                if (*(DWORD*)(obj + k) != 0x3F800000 ||
                    *(DWORD*)(obj + k + 4) != 1 ||
                    *(DWORD*)(obj + k + 8) != 1) continue;
                if (!SvcValueOffUsable(h, (ULONG_PTR)svcPtr, k)) continue;
                if (cand) { multi = TRUE; break; }
                cand = k;
            }
            if (cand && !multi) {
                svcValueOff = cand;
                tripleFound = TRUE;
            }
            if (!tripleFound) {
                BYTE tb[12];
                SIZE_T tg = ReadObjPrefix(h, (ULONGLONG)(ULONG_PTR)svcPtr + DEFAULT_SVC_VALUE_OFF, tb, sizeof(tb));
                DWORD probe[3] = {0};
                if (tg == sizeof(tb)) memcpy(probe, tb, sizeof(probe));
                if (tg == sizeof(tb) && probe[0] == 0x3F800000 && probe[1] == 1 && probe[2] == 1)
                    tripleFound = TRUE;
                // 名称已确认但对象前缀被页边界截短读不到三元组：回退默认偏移；
                // 写入前 SvcNormalize 仍会校验该处确实是 1/1/1 或 0/0/0。
                svcValueOff = DEFAULT_SVC_VALUE_OFF;
            }
        }
    }

    out->uncensor_rva = uncRva;
    out->svc_rva = uncRva - 0xB8;
    out->sig_rva = sigRva;
    out->region_rva = regionRva;
    out->svc_value_off = svcValueOff;
    out->violence_rva = violRva;
    PinLog("scan: u=0x%lX svc=0x%lX region=0x%lX sig=0x%lX voff=0x%lX viol=0x%lX svcptr=0x%llX name=%d triple=%d",
           (unsigned long)out->uncensor_rva, (unsigned long)out->svc_rva,
           (unsigned long)out->region_rva, (unsigned long)out->sig_rva,
           (unsigned long)out->svc_value_off, (unsigned long)out->violence_rva,
           (unsigned long long)svcPtr, (int)nameFound, (int)tripleFound);
    // region 只是诊断信息；新版本找不到 getter 时仍应保存可用的其余偏移。
    return out->uncensor_rva && out->svc_rva && out->sig_rva && out->svc_value_off;
}

static const char *BuildToken(char *line, int idx) {
    char *p = line;
    for (int i = 0; i < idx; i++) {
        p = strchr(p, '|');
        if (!p) return NULL;
        p++;
    }
    return p;
}
static BOOL BuildTokenIs(const char *tok, const char *want) {
    size_t n = strlen(want);
    if (_strnicmp(tok, want, n) != 0) return FALSE;
    char c = tok[n];
    return c == '|' || c == '\r' || c == '\n' || c == 0;
}
static void GetExeVersion(const wchar_t *path, wchar_t *out, DWORD cap) {
    out[0] = 0;
    // 优先读 Wow.exe 自身的文件版本：偏移只跟 exe 二进制走，.build.info 的
    // Version 只是安装构建信息，回退/自定义 exe 时可能对不上。
    {
        DWORD dummy = 0;
        DWORD sz = GetFileVersionInfoSizeW(path, &dummy);
        if (sz) {
            BYTE *buf = (BYTE*)malloc(sz);
            if (buf) {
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
        }
    }
    if (out[0]) return;
    // 回退：安装根的 .build.info，Version!STRING:0 字段（一个安装可能有多行产品，
    // 按客户端类型 Product 列选对应行，不能只取第一行）。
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
                const ClientMeta *meta = MetaForKind(KindFromPath(path));
                char want[32] = "";
                if (meta) {
                    size_t wl = wcslen(meta->product);
                    if (wl < sizeof(want)) {
                        for (size_t wi = 0; wi < wl; wi++) want[wi] = (char)meta->product[wi];
                        want[wl] = 0;
                    }
                }
                if (fgets(head, sizeof(head), bf)) {
                    int idxVer = -1, idxProd = -1, i = 0;
                    // 手动按 '|' 数空列，不能直接用 strtok（它会跳过空字段，列号会错位）。
                    for (char *hp = head;; i++) {
                        char *bar = strchr(hp, '|');
                        size_t hl = bar ? (size_t)(bar - hp) : strlen(hp);
                        while (hl && (hp[hl - 1] == '\r' || hp[hl - 1] == '\n')) hl--;
                        if (hl >= 7 && strncmp(hp, "Version", 7) == 0) idxVer = i;
                        else if (hl >= 7 && strncmp(hp, "Product", 7) == 0) idxProd = i;
                        if (!bar) break;
                        hp = bar + 1;
                    }
                    char ver[64] = "";
                    BOOL needMatch = (idxProd >= 0 && want[0]);
                    while (idxVer >= 0 && fgets(line, sizeof(line), bf)) {
                        const char *vt = BuildToken(line, idxVer);
                        if (!vt) continue;
                        if (needMatch) {
                            const char *pt = BuildToken(line, idxProd);
                            // 多产品安装里找不到对应产品行时宁可跳过版本校验，
                            // 也不能拿第一行（可能是正式服）去比另一个客户端。
                            if (!pt || !BuildTokenIs(pt, want)) continue;
                        }
                        size_t vn = 0;
                        while (vt[vn] && vt[vn] != '|' && vt[vn] != '\r' && vt[vn] != '\n' && vn < sizeof(ver) - 1) {
                            ver[vn] = vt[vn];
                            vn++;
                        }
                        ver[vn] = 0;
                        break;
                    }
                    if (ver[0]) MultiByteToWideChar(CP_UTF8, 0, ver, -1, out, cap);
                }
                fclose(bf);
            }
        }
    }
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

// 构造一个客户端段的完整文本（CRLF 结尾）；非正式服不写 locale_db_rva。
static BOOL BuildOffsetsBlock(const wchar_t *sec, const ClientMeta *meta, const ClientOffsets *o,
                              const wchar_t *exePath, char *block, size_t cap,
                              wchar_t *verOut, int verCap) {
    wchar_t ver[64] = L"?";
    wchar_t sha[80] = L"?";
    if (exePath && exePath[0]) {
        GetExeVersion(exePath, ver, 64);
        GetExeSha256(exePath, sha, 80);
    }
    if (verOut && verCap > 0) {
        wcsncpy(verOut, ver, (size_t)verCap - 1);
        verOut[verCap - 1] = 0;
    }
    wchar_t expan[64] = L"";
    if (wcscmp(sec, L"retail") == 0 && g_expanPairsValid)
        _snwprintf(expan, 64, L"expan_pairs = 0x%02X%02X, 0x%02X%02X\r\n",
                   g_expanPairs[0][0], g_expanPairs[0][1],
                   g_expanPairs[1][0], g_expanPairs[1][1]);

    // 载入界面锚点只用于正式服；其它客户端不写这个键，避免误解为可用。
    wchar_t locLine[64] = L"";
    if (wcscmp(sec, L"retail") == 0)
        _snwprintf(locLine, 64, L"locale_db_rva = 0x%lX\r\n", (unsigned long)o->locale_db_rva);

    wchar_t voffLine[64] = L"";
    if (o->svc_value_off && o->svc_value_off != DEFAULT_SVC_VALUE_OFF)
        _snwprintf(voffLine, 64, L"svc_value_off = 0x%lX\r\n", (unsigned long)o->svc_value_off);
    wchar_t blockW[2048];
    _snwprintf(blockW, 2048,
        L"[%ls]\r\n; %ls %ls (%ls)\r\nversion = %ls\r\nsha256  = %ls\r\n%ls"
        L"uncensor_rva = 0x%lX\r\nsig_rva      = 0x%lX\r\nregion_rva   = 0x%lX\r\n"
        L"svc_rva      = 0x%lX\r\n%lsviolence_rva = 0x%lX\r\n%ls\r\n",
        sec, meta->label, meta->dir, meta->product, ver, sha, expan,
        (unsigned long)o->uncensor_rva, (unsigned long)o->sig_rva,
        (unsigned long)o->region_rva, (unsigned long)o->svc_rva,
        locLine, (unsigned long)o->violence_rva,
        voffLine);
    int bl = WideCharToMultiByte(CP_UTF8, 0, blockW, -1, block, (int)cap, NULL, NULL);
    return bl > 1;  // 去掉结尾 NUL 后写入
}

static BOOL SaveOffsetsTo(const wchar_t *ini, const wchar_t *sec, const ClientMeta *meta,
                          const ClientOffsets *o, const wchar_t *exePath) {
    if (!ini || !ini[0] || !sec || !meta) return FALSE;
    char block[4096];
    wchar_t ver[64] = L"?";
    if (!BuildOffsetsBlock(sec, meta, o, exePath, block, sizeof(block), ver, 64)) return FALSE;
    BOOL ok = IniWriteFile(ini, L"ini save", sec, block);
    if (ok) PinLogW(L"ini saved section=%ls ver=%ls", sec, ver);
    return ok;
}

static BOOL SaveOffsets(ClientKind k, const ClientOffsets *o, const wchar_t *exePath) {
    const wchar_t *sec = SectionForKind(k);
    const ClientMeta *meta = MetaForKind(k);
    if (!sec || !meta) return FALSE;
    ResolveIniSources();
    if (!g_iniCachePath[0]) return FALSE;
    IniSaveLock();
    // 客户端段与 [settings] 在同一次原子替换里写回，失败不会只写一半。
    BOOL saved = SaveOffsetsTo(g_iniCachePath, sec, meta, o, exePath);
    if (saved) InterlockedExchangePointer(&g_savedIniPath[k], g_iniCachePath);
    IniSaveUnlock();
    return saved;
}

// 重扫并写回 ini；成功返回 TRUE。
// 等待 .text 解密不按固定秒数卡点：解密完成时间随机型而异（实测 0.3~4.5s），
// 只要还在进程的启动/补丁窗口内就重试，直到扫到、进程退出或窗口结束。
static BOOL ScanAndSaveOffsets(HANDLE h, BYTE *base, ClientKind kind, const wchar_t *path, BOOL havePath,
                               ClientOffsets *off, BOOL *saved, ULONGLONG procStartFt) {
    ClientOffsets sc = { 0 };
    BOOL scanOk = FALSE;
    if (saved) *saved = FALSE;
    DWORD prevLoc = off->locale_db_rva;
    PeLayout diskPe;
    BOOL haveDiskPe = havePath && PeLoadFile(path, &diskPe);
    BOOL peLogged = FALSE;
    ULONGLONG waitTick = GetTickCount64();
    for (;;) {
        PeLayout memPe;
        BOOL peOk = PeLoadMem(h, base, &memPe) && (!haveDiskPe || PeSameImage(&memPe, &diskPe));
        if (peOk) {
            scanOk = ScanWowOffsets(h, base, &sc);
        } else if (!peLogged) {
            peLogged = TRUE;
            PinLog("scan: pe image check failed kind=%d%s", (int)kind,
                   haveDiskPe ? " (disk mismatch)" : "");
        }
        if (scanOk) break;
        if (WaitForSingleObject(h, 0) == WAIT_OBJECT_0) break;
        // 窗口外的进程（.text 早已解密）只扫一次；窗口内继续等它解密。
        ULONGLONG age = procStartFt ? ProcAgeMsFromFt(procStartFt) : GetTickCount64() - waitTick;
        if (age >= PATCH_ACTIVE_MS) break;
        Sleep(100);
    }
    if (scanOk) {
        // 扫描期间界面锚点校准线程可能已为当前进程找到新的 locale_db_rva：保留它；
        // 否则扫描结果会把它清零（旧版本的锚点则照常清零，等待重新校准）。
        IniSaveLock();
        if (off->locale_db_rva != prevLoc) sc.locale_db_rva = off->locale_db_rva;
        *off = sc;
        BOOL sv = SaveOffsets(kind, &sc, havePath ? path : NULL);
        IniSaveUnlock();
        if (saved) *saved = sv;
        PinLog("scan result kind=%d saved=%d", (int)kind, (int)sv);
    }
    return scanOk;
}

// ============================================================================
// [08] 载入界面 DB2Storage 锚点
// ============================================================================
// 运行时描述符在堆里，但它的节点指针保存在 .data 的 DB2Storage 对象里。
// 锚点 = 该对象存 DB2Meta_Locale 指针的字段 RVA；运行时只需读 1KB、走一层
// 指针、用 CheckRetailDescAt 校验，避免 4–8GB 的全堆扫描。
// 校准：.rdata 里按 Locale.db2 的 FileDataID/hash 找到 DB2Meta_Locale，再在
// .data 里找值为 base+meta 的 qword，就是锚点字段。
#define ANCHOR_IO_CHUNK (1024 * 1024)
#define ANCHOR_META_FDID 0xC3BAAu
#define ANCHOR_META_HASH 0x3F85ABB7u

static BOOL IsUserPtr64(ULONGLONG p) {
    return p >= 0x10000ULL && p < 0x0001000000000000ULL && (p & 7) == 0;
}

// 字符串指针不要求 8 字节对齐（DB2Meta 的 name 指针实测 4 字节对齐）。
static BOOL IsUserPtr64Any(ULONGLONG p) {
    return p >= 0x10000ULL && p < 0x0001000000000000ULL;
}

static BOOL AnchorLocaleReady(void) {
    return g_offRetail.locale_db_rva != 0;
}

static ULONGLONG ProcAgeMsFromFt(ULONGLONG startFt) {
    if (!startFt) return 0;
    FILETIME nft; GetSystemTimeAsFileTime(&nft);
    ULONGLONG now = ((ULONGLONG)nft.dwHighDateTime << 32) | nft.dwLowDateTime;
    return now > startFt ? (now - startFt) / 10000 : 0;
}

// 扫描一个 1KB 节点；命中描述符时按 verifyOnly 写/验。返回是否命中。
static BOOL AnchorScanNode(HANDLE h, const BYTE *buf, SIZE_T size, int target, BOOL verifyOnly,
                           int *w, int *v, int *f, int *u) {
    int lw = 0, lv = 0, lf = 0, lu = 0;
    for (SIZE_T p = 0; p + 0x70 <= size; p += 4)
        CheckRetailDescAt(h, buf, size, target, p, &lw, &lv, &lf, &lu, verifyOnly);
    *w += lw; *v += lv; *f += lf; *u += lu;
    return (lw || lv || lf || lu) != 0;
}

// 从锚点字段读 4KB，depth=1、budget=64 跟随指针，逐节点校验描述符。
// 三元组在节点内的偏移随堆分配对齐漂移（实测 0x98，也可能落在 1KB 之外），
// 1KB 窗口会漏；指针仍只跟随第一段 1KB，避免无关指针挤掉真正的存储节点。
static BOOL AnchorBfsAt(HANDLE h, BYTE *base, DWORD anchorRva, int target, BOOL verifyOnly,
                        int *pw, int *pv, int *pf, int *pu, int *reads) {
    if (!anchorRva || !base) return FALSE;
    ULONGLONG root = (ULONGLONG)(ULONG_PTR)base + anchorRva;
    ULONGLONG q = 0;
    if (!ReadProcessMemory(h, (BYTE*)(ULONG_PTR)root, &q, sizeof(q), NULL) || !IsUserPtr64(q))
        return FALSE;  // 存储对象还没构造好（或锚点已失效）
    ULONGLONG queue[64];
    int qh = 0, qt = 0;
    queue[qt++] = root;
    BOOL hit = FALSE;
    int nread = 0;
    while (qh < qt && nread < 64) {
        ULONGLONG addr = queue[qh++];
        BYTE buf[4096];
        SIZE_T got = 0;
        nread++;
        if (!ReadProcessMemory(h, (BYTE*)(ULONG_PTR)addr, buf, sizeof(buf), &got) || got < 0x70) {
            // 节点靠近区域边界时 4KB 可能跨到未提交页；退回原来的 1KB。
            got = 0;
            if (!ReadProcessMemory(h, (BYTE*)(ULONG_PTR)addr, buf, 1024, &got) || got < 0x70)
                continue;
        }
        int lw = 0, lv = 0, lf = 0, lu = 0;
        if (AnchorScanNode(h, buf, got, target, verifyOnly, &lw, &lv, &lf, &lu)) {
            hit = TRUE;
            *pw += lw; *pv += lv; *pf += lf; *pu += lu;
        }
        if (addr != root) continue;  // 只跟一层
        SIZE_T follow = got < 1024 ? got : 1024;
        for (SIZE_T off = 0; off + 8 <= follow && qt < 64; off += 8) {
            ULONGLONG ptr = 0;
            memcpy(&ptr, buf + off, 8);
            if (!IsUserPtr64(ptr) || ptr == addr) continue;
            BOOL dup = FALSE;
            for (int k = 0; k < qt; k++) if (queue[k] == ptr) { dup = TRUE; break; }
            if (!dup) queue[qt++] = ptr;
        }
    }
    if (reads) *reads += nread;
    return hit;
}

// 在 .rdata 里按 Locale.db2 的 FileDataID + hash 找 DB2Meta_Locale。
// 返回命中个数（0=还没就绪，>1=不唯一）；唯一命中时写 *outRva。
static int FindDb2MetaLocaleRva(HANDLE h, BYTE *base, DWORD *outRva) {
    PeSection rd;
    if (!GetPeSection(h, base, ".rdata", &rd) || !rd.size) return FALSE;
    BYTE *buf = (BYTE*)malloc(ANCHOR_IO_CHUNK + 0x80);
    if (!buf) return FALSE;
    DWORD found = 0;
    int count = 0;
    for (DWORD off = 0; off < rd.size; ) {
        SIZE_T want = ANCHOR_IO_CHUNK;
        if (rd.size - off < want) want = rd.size - off;
        SIZE_T extra = 0x80;
        if ((SIZE_T)off + want + extra > rd.size) extra = (SIZE_T)(rd.size - off - want);
        SIZE_T got = 0;
        if (!ReadProcessMemory(h, base + rd.va + off, buf, want + extra, &got) || got < 0x60) {
            off += (DWORD)want;
            continue;
        }
        for (SIZE_T i = 0; i < want && i + 0x60 <= got; i += 4) {
            if (*(DWORD*)(buf + i) != ANCHOR_META_FDID) continue;
            if (*(DWORD*)(buf + i + 0x54) != ANCHOR_META_HASH) continue;
            DWORD metaRva = rd.va + off + (DWORD)i - 8;
            ULONGLONG namePtr = 0;
            if (!ReadProcessMemory(h, base + metaRva, &namePtr, sizeof(namePtr), NULL) ||
                !IsUserPtr64Any(namePtr)) continue;
            char nm[8] = {0};
            if (!ReadProcessMemory(h, (BYTE*)(ULONG_PTR)namePtr, nm, 6, NULL)) continue;
            if (memcmp(nm, "Locale", 6) != 0) continue;
            if (count == 0) found = metaRva;
            count++;
        }
        if (got < want + extra) break;
        off += (DWORD)want;
    }
    free(buf);
    if (count == 1) *outRva = found;
    return count;
}

// 在模块 .data 里找值为 base+metaRva 的 qword；返回候选字段 RVA（可能有多个）。
static int FindLocaleAnchorRvas(HANDLE h, BYTE *base, DWORD metaRva, DWORD *out, int cap) {
    PeSection dt;
    if (!GetPeSection(h, base, ".data", &dt) || !dt.size) return 0;
    ULONGLONG target = (ULONGLONG)(ULONG_PTR)base + metaRva;
    BYTE *buf = (BYTE*)malloc(ANCHOR_IO_CHUNK + 8);
    if (!buf) return 0;
    int n = 0;
    for (DWORD off = 0; off < dt.size && n < cap; ) {
        SIZE_T want = ANCHOR_IO_CHUNK;
        if (dt.size - off < want) want = dt.size - off;
        SIZE_T extra = 8;
        if ((SIZE_T)off + want + extra > dt.size) extra = (SIZE_T)(dt.size - off - want);
        SIZE_T got = 0;
        if (!ReadProcessMemory(h, base + dt.va + off, buf, want + extra, &got)) {
            off += 0x1000;  // 极端情况下有不可读页，跳一页继续
            continue;
        }
        for (SIZE_T i = 0; i + 8 <= want && i + 8 <= got; i += 8) {
            ULONGLONG v = 0;
            memcpy(&v, buf + i, 8);
            if (v != target) continue;
            out[n++] = dt.va + off + (DWORD)i;
            if (n >= cap) break;
        }
        if (got < want + extra) break;
        off += (DWORD)want;
    }
    free(buf);
    return n;
}

// 首次/客户端更新后校准锚点：找 meta → 找字段 → 校验 → 写回 ini。
static BOOL AnchorLocaleCalibrate(DWORD pid, ULONGLONG startFt, int target) {
    HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_VM_WRITE |
                           PROCESS_VM_OPERATION | SYNCHRONIZE, FALSE, pid);
    if (!h) return FALSE;
    BYTE *base = FindWowModuleBaseFast(pid);
    if (!base) { CloseHandle(h); return FALSE; }
    // DB2 Locale 的 meta / 锚点字段由客户端启动时写入（实测快机器 ~0.6s，慢机器更晚）：
    // 不按固定毫秒等，轮询到就绪；进程退出或载入界面扫描窗口结束即放弃。
    ULONGLONG waitStart = GetTickCount64();
    DWORD metaRva = 0;
    int mc = 0;
    for (;;) {
        mc = FindDb2MetaLocaleRva(h, base, &metaRva);
        if (mc != 0) break;
        if (WaitForSingleObject(h, 0) == WAIT_OBJECT_0) break;
        if ((startFt ? ProcAgeMsFromFt(startFt) : GetTickCount64() - waitStart) >= LocaleScanWindowMs()) break;
        Sleep(20);
    }
    if (mc > 1) PinLog("anchor meta ambiguous n=%d", mc);
    if (mc != 1) {
        PinLog("anchor calib meta fail pid=%lu", (unsigned long)pid);
        CloseHandle(h);
        return FALSE;
    }
    DWORD cands[8];
    int nc = 0;
    for (;;) {
        nc = FindLocaleAnchorRvas(h, base, metaRva, cands, 8);
        if (nc > 0) break;
        if (WaitForSingleObject(h, 0) == WAIT_OBJECT_0) break;
        if ((startFt ? ProcAgeMsFromFt(startFt) : GetTickCount64() - waitStart) >= LocaleScanWindowMs()) break;
        Sleep(100);
    }
    DWORD anchor = 0;
    // 先保存候选字段（此时 DB2 Locale 的运行时映射可能还没建好，不能以一次
    // BFS 校验失败就否决锚点）；真正写入由运行时轮询到描述符出现后再做。
    if (nc > 0) anchor = cands[0];
    for (int i = 0; i < nc && i < 2; i++) {
        int w = 0, v = 0, f = 0, u = 0, reads = 0;
        BOOL okBfs = AnchorBfsAt(h, base, cands[i], target, TRUE, &w, &v, &f, &u, &reads);
        PinLog("anchor calib cand pid=%lu rva=0x%lX hit=%d w=%d v=%d f=%d u=%d reads=%d",
               (unsigned long)pid, (unsigned long)cands[i], (int)okBfs, w, v, f, u, reads);
        if (okBfs && (w || v)) { anchor = cands[i]; break; }
    }
    if (anchor) {
        IniSaveLock();
        g_offRetail.locale_db_rva = anchor;
        wchar_t path[1024];
        BOOL have = GetProcessPath(pid, path, 1024);
        BOOL saved = SaveOffsets(CK_RETAIL, &g_offRetail, have ? path : NULL);
        IniSaveUnlock();
        PinLog("anchor calib pid=%lu meta=0x%lX anchor=0x%lX saved=%d",
               (unsigned long)pid, (unsigned long)metaRva, (unsigned long)anchor, (int)saved);
    } else {
        PinLog("anchor calib fail pid=%lu meta=0x%lX cands=%d",
               (unsigned long)pid, (unsigned long)metaRva, nc);
    }
    CloseHandle(h);
    return anchor != 0;
}

// 已验证进程的只读锚点探测：一次 BFS 校验，命中就返回（写入由锚点线程负责）。
static BOOL AnchorLocaleProbe(DWORD pid, int target, int *outWritten, int *outVerified,
                              int *outFailed, int *outUnread, int *outReads) {
    if (!g_offRetail.locale_db_rva) return FALSE;
    HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_VM_WRITE |
                           PROCESS_VM_OPERATION | SYNCHRONIZE, FALSE, pid);
    if (!h) return FALSE;
    BYTE *base = FindWowModuleBaseFast(pid);
    if (!base) { CloseHandle(h); return FALSE; }
    int w = 0, v = 0, f = 0, u = 0, r = 0;
    BOOL found = AnchorBfsAt(h, base, g_offRetail.locale_db_rva, target, TRUE, &w, &v, &f, &u, &r);
    CloseHandle(h);
    *outWritten += w; *outVerified += v; *outFailed += f; *outUnread += u;
    if (outReads) *outReads = r;
    return found && (w || v || f || u);
}

// 与全堆扫描并行的锚点探测：命中就写、置 parsedDone 并取消全堆扫描。
static void AnchorProbeMarkDone(AnchorProbeArg *a) {
    EnterCriticalSection(&g_patchCS);
    for (int i = 0; i < g_targetCount; i++) {
        if (g_targets[i].pid == a->pid && g_targets[i].target == a->target &&
            g_targets[i].startTime == a->startFt) { g_targets[i].anchorRun = FALSE; break; }
    }
    LeaveCriticalSection(&g_patchCS);
}
static DWORD WINAPI AnchorProbeThread(LPVOID p) {
    AnchorProbeArg *a = (AnchorProbeArg*)p;
    if (!AnchorLocaleReady())
        AnchorLocaleCalibrate(a->pid, a->startFt, a->target);
    if (!AnchorLocaleReady()) { AnchorProbeMarkDone(a); free(a); return 0; }
    HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_VM_WRITE |
                           PROCESS_VM_OPERATION | SYNCHRONIZE, FALSE, a->pid);
    if (!h) { AnchorProbeMarkDone(a); free(a); return 0; }
    BYTE *base = FindWowModuleBaseFast(a->pid);
    if (!base) { CloseHandle(h); AnchorProbeMarkDone(a); free(a); return 0; }
    DWORD rva = g_offRetail.locale_db_rva;
    int totalReads = 0;
    while (g_thrRunning) {
        BOOL done = FALSE, slotFound = FALSE;
        EnterCriticalSection(&g_patchCS);
        for (int i = 0; i < g_targetCount; i++) {
            if (g_targets[i].pid == a->pid && g_targets[i].target == a->target &&
                g_targets[i].startTime == a->startFt) {
                slotFound = TRUE;
                // 只认锚点自己的命中（cancel）；全量/近窗扫描的 t3 命中写的可能是
                // 别的 common_data 表，不能因为它就把锚点停掉。
                if (g_targets[i].cancel) done = TRUE;
                break;
            }
        }
        LeaveCriticalSection(&g_patchCS);
        if (done || !slotFound) break;
        int w = 0, v = 0, f = 0, u = 0, r = 0;
        BOOL found = AnchorBfsAt(h, base, rva, a->target, FALSE, &w, &v, &f, &u, &r);
        totalReads += r;
        if (found && (w || v || f || u)) {
            int state = v > 0 ? 1 : (f > 0 ? 5 : (u > 0 ? 3 : 2));
            VerifySetLocale(a->pid, state);
            if (w > 0) {
                LogMsg(L"PID %lu: 已修改 %d 处 → 值 %d", (unsigned long)a->pid, w, a->target + 1);
                PinLog("locale patch pid=%lu count=%d target=%d (anchor)",
                       (unsigned long)a->pid, w, a->target);
            }
            PinLog("locale anchor pid=%lu reads=%d written=%d verified=%d unread=%d failed=%d",
                   (unsigned long)a->pid, totalReads, w, v, f, u);
            EnterCriticalSection(&g_patchCS);
            for (int i = 0; i < g_targetCount; i++) {
                if (g_targets[i].pid == a->pid && g_targets[i].target == a->target &&
                    g_targets[i].startTime == a->startFt) {
                    g_targets[i].parsedDone = TRUE;
                    InterlockedExchange(&g_targets[i].cancel, 1);
                    break;
                }
            }
            LeaveCriticalSection(&g_patchCS);
            break;
        }
        if (a->endTick && GetTickCount64() >= a->endTick) break;
        if (WaitForSingleObject(h, 0) == WAIT_OBJECT_0) break;
        Sleep(10);
    }
    CloseHandle(h);
    AnchorProbeMarkDone(a);
    free(a);
    return 0;
}

// ============================================================================
// [09] 反和谐运行时基础：写入、服务对象归一化与探测
// ============================================================================
// 12.1.7 的注册代码在启动 ~759ms 时按 region==5 把 CVar 默认值写成 1，
// StartupService 初始化立即读走并存入服务对象，之后再改 CVar 无效；
// 代码段受 Warden 保护不可写，只能在该窗口内盲写 .data 里的默认值字节。
// 正式服只做默认值字节锁定（v1.11 行为）：反汇编证实存 1（0x3138C9）与
// 读走（0x312F2C）之间只隔几条调用，且服务对象出生后客户端很快就把材质
// 状态烘焙进去（事后改值来不及，实测会缺件）。观察式轮询抢不进 1~2µs 的
// 存-读窗口，改为单线程持续盲写覆盖。不压 region。
#define PIN_WRITERS 4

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

typedef struct { DWORD pid; DWORD rva; BYTE *base; ULONGLONG endTick; ULONGLONG fullEndTick; ULONGLONG spinEndTick; } PinArg;

// 从客户端自己的 WTF/Config.wtf 里读指定 SET 项的值，找到返回 TRUE。
// 按行解析：只认行首 SET，最后一个同名项生效；最后一项写坏则作废。
static BOOL ReadWtfValue(const wchar_t *exePath, const char *key, wchar_t *out, int cap) {
    if (!out || cap <= 0 || !key || !key[0]) return FALSE;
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
    out[0] = 0;
    size_t keyLen = strlen(key);
    BOOL found = FALSE;
    size_t pos = 0;
    BOOL first = TRUE;
    while (pos < n) {
        size_t start = pos;
        while (pos < n && buf[pos] != '\n') pos++;
        size_t end = pos;
        if (pos < n) pos++;
        while (end > start && (buf[end - 1] == '\r' || buf[end - 1] == '\n')) end--;
        const char *p = buf + start;
        const char *lineEnd = buf + end;
        if (first) {
            first = FALSE;
            if (lineEnd - p >= 3 && (unsigned char)p[0] == 0xEF &&
                (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF) p += 3;
        }
        while (p < lineEnd && (*p == ' ' || *p == '\t')) p++;
        if (lineEnd - p < 3 || _strnicmp(p, "SET", 3) != 0) continue;
        p += 3;
        if (p >= lineEnd || (*p != ' ' && *p != '\t')) continue;
        while (p < lineEnd && (*p == ' ' || *p == '\t')) p++;
        if ((size_t)(lineEnd - p) < keyLen || _strnicmp(p, key, keyLen) != 0) continue;
        p += keyLen;
        if (p >= lineEnd || (*p != ' ' && *p != '\t')) continue;
        while (p < lineEnd && (*p == ' ' || *p == '\t')) p++;
        char val[128];
        size_t vlen = 0;
        BOOL valid = TRUE;
        if (p < lineEnd && *p == '"') {
            p++;
            while (p < lineEnd && *p != '"' && vlen + 1 < sizeof(val)) val[vlen++] = *p++;
            if (p >= lineEnd || *p != '"') valid = FALSE;
        } else {
            while (p < lineEnd && *p != ' ' && *p != '\t' && vlen + 1 < sizeof(val)) val[vlen++] = *p++;
        }
        val[vlen] = 0;
        if (valid && vlen > 0) {
            int k = 0;
            for (size_t z = 0; z < vlen && k < cap - 1; z++) out[k++] = (wchar_t)(unsigned char)val[z];
            out[k] = 0;
            found = TRUE;
        } else {
            // Fail-closed: 最后一次出现写坏时，前面的值不算数。
            out[0] = 0;
            found = FALSE;
        }
    }
    return found;
}
static BOOL ReadWtfPortal(const wchar_t *exePath, wchar_t *out, int cap) {
    return ReadWtfValue(exePath, "portal", out, cap);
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

static BOOL IsIdentByte(BYTE b) {
    return (b >= 'A' && b <= 'Z') || (b >= 'a' && b <= 'z') ||
           (b >= '0' && b <= '9') || b == '_';
}
// 读对象前缀；跨到未映射页时退到已提交区域末尾，避免 0x400 整段读失败。
static SIZE_T ReadObjPrefix(HANDLE h, ULONGLONG addr, BYTE *buf, SIZE_T cap) {
    SIZE_T got = 0;
    if (ReadProcessMemory(h, (BYTE*)(ULONG_PTR)addr, buf, cap, &got) && got > 0) return got;
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQueryEx(h, (BYTE*)(ULONG_PTR)addr, &mbi, sizeof(mbi))) return 0;
    if (mbi.State != MEM_COMMIT) return 0;
    ULONGLONG end = (ULONGLONG)(ULONG_PTR)mbi.BaseAddress + mbi.RegionSize;
    if (end <= addr) return 0;
    SIZE_T avail = (SIZE_T)(end - addr);
    if (avail > cap) avail = cap;
    if (avail < 0x20) return 0;
    got = 0;
    if (ReadProcessMemory(h, (BYTE*)(ULONG_PTR)addr, buf, avail, &got) && got > 0) return got;
    return 0;
}
// 在对象前 0x400 任意位置找 overrideArchive（带标识符边界），
// 并跟进前 0x200 的外链字符串指针。
static BOOL ObjHasName(HANDLE h, const BYTE *buf, SIZE_T got) {
    static const char name[] = "overrideArchive";
    const SIZE_T n = sizeof(name) - 1;
    for (SIZE_T i = 0; i + n <= got; i++) {
        if (buf[i] != 'o') continue;
        if (i > 0 && IsIdentByte(buf[i - 1])) continue;
        if (memcmp(buf + i, name, n) != 0) continue;
        if (i + n < got && buf[i + n] != 0) continue;
        return TRUE;
    }
    SIZE_T pe = got < 0x200 ? got : 0x200;
    pe &= ~(SIZE_T)7;
    for (SIZE_T off = 0; off + 8 <= pe; off += 8) {
        ULONGLONG p = 0;
        memcpy(&p, buf + off, 8);
        if (p < 0x10000ULL || p >= 0x0001000000000000ULL || (p & 7)) continue;
        BOOL dup = FALSE;
        for (SIZE_T prev = 0; prev < off; prev += 8) {
            ULONGLONG q = 0;
            memcpy(&q, buf + prev, 8);
            if (q == p) { dup = TRUE; break; }
        }
        if (dup) continue;
        char sb[16];
        if (ReadProcessMemory(h, (BYTE*)(ULONG_PTR)p, sb, sizeof(sb), NULL) &&
            memcmp(sb, "overrideArchive\0", 16) == 0) return TRUE;
    }
    return FALSE;
}
// 把 svc 对象的值表示整体归零，保持字符串/浮点/整数三套视图一致：
//   字符串槽（+0x08/+0x50/+0x118/+0x160，实测都指向共享 "1" 字面量）改指 "0"；
//   +0x10 浮点、+0x14/+0x18 整数、+voff 起默认值三处写 0。
// 只改服务对象里的指针，绝不改共享字面量内容（会连累其他 CVar）。
// 反和谐失败细分原因（2..8 已被窗口/区域等跳过原因占用）。
#define ANTI_DETAIL_NO_OBJECT 9
#define ANTI_DETAIL_NAME      10
#define ANTI_DETAIL_BOOL_PAIR 11
#define ANTI_DETAIL_TRIPLE    12
#define ANTI_DETAIL_READ      13
#define ANTI_DETAIL_DEFAULT   14
#define ANTI_DETAIL_CVAR      15

// 读服务对象指针，并在对象前 0x400 任意位置确认 overrideArchive 名称。
// why != NULL 时带回失败细分原因（未出现/名字不符/读取失败）。
static ULONGLONG RealSvcPtrEx(HANDLE h, BYTE *base, DWORD svcRva, int *why) {
    if (why) *why = ANTI_DETAIL_NO_OBJECT;
    if (!svcRva) return 0;
    ULONGLONG svc = 0;
    if (!ReadProcessMemory(h, base + svcRva, &svc, 8, NULL)) {
        if (why) *why = ANTI_DETAIL_READ;
        return 0;
    }
    if (!svc) return 0;
    BYTE obj[0x400];
    SIZE_T got = ReadObjPrefix(h, svc, obj, sizeof(obj));
    if (got < 0x18) {
        if (why) *why = ANTI_DETAIL_READ;
        return 0;
    }
    if (!ObjHasName(h, obj, got)) {
        if (why) *why = ANTI_DETAIL_NAME;
        return 0;
    }
    if (why) *why = 0;
    return svc;
}

static ULONGLONG RealSvcPtr(HANDLE h, BYTE *base, DWORD svcRva) {
    return RealSvcPtrEx(h, base, svcRva, NULL);
}

// svcObj 必须已经过 RealSvcPtr/RealSvcPtrEx 的名字与可读性验证；
// SvcProbeThread 只缓存首次通过验证的地址，之后不再每轮扫描 0x400 前缀。
// 返回 0 成功；否则返回 ANTI_DETAIL_*，供最终状态/日志说明失败在哪一步。
static int SvcNormalizeObject(HANDLE h, ULONGLONG svcObj, DWORD voff, ULONGLONG *zeroStr,
                              BOOL fullViews) {
    SIZE_T written = 0, got = 0;
    if (!svcObj) return ANTI_DETAIL_NO_OBJECT;
    // 偏移可能来自 ini（本次不扫描），写入线程会在服务对象就绪前启动。
    if (!voff) voff = DEFAULT_SVC_VALUE_OFF;
    // fullViews 下 voff 先过结构校验：旧 ini 里的假偏移回退默认 0x120，
    // 两处都不过则跳过三元组写入（主视图 +0x10/+0x14 归零不受影响）。
    BOOL voffOk = TRUE;
    if (fullViews) {
        voffOk = SvcValueOffUsable(h, (ULONG_PTR)svcObj, voff);
        if (!voffOk) {
            voff = DEFAULT_SVC_VALUE_OFF;
            voffOk = SvcValueOffUsable(h, (ULONG_PTR)svcObj, voff);
        }
    }
    // 12.x 的主判据是 +0x10/+0x14 的 bool 对（浮点视图/整数视图）；+voff
    // 三元组只在布局匹配时作为附加视图写入，布局不符也不会挡住 +0x14 的归零。
    DWORD pair[2] = { 0, 0 };
    SIZE_T pg = 0;
    BOOL havePair = ReadProcessMemory(h, (BYTE*)(ULONG_PTR)svcObj + 0x10, pair, sizeof(pair), &pg)
                    && pg == sizeof(pair);
    BOOL boolPair = havePair &&
        ((pair[0] == 0x3F800000 && pair[1] == 1) || (pair[0] == 0 && pair[1] == 0));
    BOOL tripleOk = FALSE;
    DWORD cur[3] = {0};
    BYTE *curPtr = (BYTE*)(ULONG_PTR)svcObj + voff;
    BOOL tripleRead = ReadProcessMemory(h, curPtr, cur, sizeof(cur), &got) && got == sizeof(cur);
    if (!tripleRead) {
        BYTE tmp[12];
        SIZE_T g2 = ReadObjPrefix(h, (ULONGLONG)(ULONG_PTR)curPtr, tmp, sizeof(tmp));
        if (g2 == sizeof(tmp)) { memcpy(cur, tmp, sizeof(cur)); tripleRead = TRUE; }
    }
    if (tripleRead) {
        BOOL atOne = (cur[0] == 0x3F800000 && cur[1] == 1 && cur[2] == 1);
        BOOL atZero = (cur[0] == 0 && cur[1] == 0 && cur[2] == 0);
        tripleOk = (atOne || atZero) && voffOk;
    }
    int detail = 0;
    if (fullViews) {
        if (!havePair) return ANTI_DETAIL_READ;
        if (!boolPair) return ANTI_DETAIL_BOOL_PAIR;
        // bool 对是 12.x 的主判据；三元组不匹配时仍归零主视图，只把细分原因带回。
        if (!tripleRead) detail = ANTI_DETAIL_READ;
        else if (!tripleOk) detail = ANTI_DETAIL_TRIPLE;
    } else {
        if (!tripleRead) return ANTI_DETAIL_READ;
        if (!tripleOk) return ANTI_DETAIL_TRIPLE;
    }
    ULONGLONG zero4 = 0;
    // 12.x 正式服/无限服的服务对象布局：0x08/0x50/0x118/0x160 是字符串视图，
    // 0x10/0x14/0x18 是浮点/整数视图。经典系（5.5/1.15 等）布局不同，这些
    // 偏移可能是指针；只写扫描验证过的数值三元组（voff），避免写坏指针。
    if (fullViews) {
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
    }
    if (tripleOk) {
        WriteProcessMemory(h, (BYTE*)(ULONG_PTR)svcObj + voff, &zero4, 4, &written);
        WriteProcessMemory(h, (BYTE*)(ULONG_PTR)svcObj + voff + 4, &zero4, 4, &written);
        WriteProcessMemory(h, (BYTE*)(ULONG_PTR)svcObj + voff + 8, &zero4, 4, &written);
    }
    return detail;
}

static int SvcNormalize(HANDLE h, BYTE *base, DWORD svcRva, DWORD voff, ULONGLONG *zeroStr, BOOL fullViews) {
    int why = 0;
    ULONGLONG svcObj = RealSvcPtrEx(h, base, svcRva, &why);
    if (!svcObj) return why;
    return SvcNormalizeObject(h, svcObj, voff, zeroStr, fullViews);
}

// 服务对象出生竞速：注册代码在 ~759ms 让 StartupService“以 1 出生”，客户端
// 随后很快烘焙模型/材质状态。主线程每 256 次默认值写入才归一化一次，慢机器
// 上可能晚于烘焙（缺胳膊/坐骑不恢复）。独立线程在对象出现前低频查，临近
// 命中窗口再紧凑轮询；对象一出现立刻归零，命中后再保持 500ms。
// “出生时已非 0”只按进程记录；是否提示注入还要看该进程写线程的最终回读，
// 单纯晚读但已归一化的快机器不再误报。
#define SVC_PROBE_SLEEP_MS 400
typedef struct { DWORD pid; BYTE *base; DWORD svcRva; DWORD svcValueOff; DWORD defaultRva; BOOL fullViews; ULONGLONG endTick; } SvcProbeArg;

static DWORD WINAPI SvcProbeThread(LPVOID param) {
    SvcProbeArg *a = (SvcProbeArg*)param;
    HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_VM_WRITE |
                           PROCESS_VM_OPERATION | SYNCHRONIZE, FALSE, a->pid);
    if (!h) {
        PinLog("svc probe open fail pid=%lu", (unsigned long)a->pid);
        free(a);
        return 0;
    }
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    ULONGLONG zeroStr = 0;
    ULONGLONG svcObj = 0;
    ULONGLONG start = GetTickCount64();
    ULONGLONG spinEnd = start + 1200;
    ULONGLONG quietUntil = start + SVC_PROBE_SLEEP_MS;
    ULONGLONG hitAt = 0;
    BOOL hit = FALSE;
    // 对象出现 / 进程退出 / 补丁窗口结束为界，不按固定秒数超时（慢机器对象出生更晚）。
    while (g_thrRunning) {
        // 第一次 RealSvcPtr 已经验证过名称；缓存后不再每轮重读 0x400 前缀。
        if (!svcObj) svcObj = RealSvcPtr(h, a->base, a->svcRva);
        if (svcObj) {
            // 诊断：对象首次可读时的旧值，以及当时默认值字节是多少。
            DWORD oldv[3] = { 0 };
            SIZE_T got = 0;
            DWORD voff = SvcEffectiveValueOff(h, svcObj, a->svcValueOff, a->fullViews);
            BOOL haveOld = FALSE;
            unsigned char db = 0;
            BOOL haveDb = FALSE;
            if (!hit) {
                haveOld = ReadProcessMemory(h, (BYTE*)(ULONG_PTR)svcObj + voff, oldv, sizeof(oldv), &got)
                          && got == sizeof(oldv);
                haveDb = a->defaultRva && ReadProcessMemory(h, a->base + a->defaultRva, &db, 1, NULL);
            }
            SvcNormalizeObject(h, svcObj, voff, &zeroStr, a->fullViews);
            ULONGLONG now = GetTickCount64();
            if (!hit) {
                hit = TRUE;
                hitAt = now;
                if (haveOld && !(oldv[0] == 0 && oldv[1] == 0 && oldv[2] == 0))
                    PinSetSvcBirthBad(a->pid);
                if (haveOld) {
                    int f = (oldv[0] == 0x3F800000) ? 1 : (oldv[0] == 0 ? 0 : -1);
                    PinLog("svc probe pid=%lu hit delta=%lldms old=%d/%lu/%lu db=%d",
                           (unsigned long)a->pid, (long long)(now - start),
                           f, (unsigned long)oldv[1], (unsigned long)oldv[2],
                           haveDb ? (int)db : -1);
                } else {
                    PinLog("svc probe pid=%lu hit delta=%lldms old=? db=%d",
                           (unsigned long)a->pid, (long long)(now - start),
                           haveDb ? (int)db : -1);
                }
            }
            if (now - hitAt >= 500) break;
        }
        if (WaitForSingleObject(h, 0) == WAIT_OBJECT_0) break;
        if (a->endTick && GetTickCount64() >= a->endTick) break;
        ULONGLONG tick = GetTickCount64();
        // 实测命中约在 start+560~670ms，早段低频即可；中段让出时间片。
        if (tick >= quietUntil && tick < spinEnd) SwitchToThread();
        else Sleep(1);
    }
    // 对象出生后再保持 500ms 的归一化，让游戏完成自己的默认值写回及随后那次读回；
    // 此时再回读 default + 服务三元组，只有当两者都已归零才允许写线程早停。
    // 不周期复核：反和谐值是启动期一次性决定，之后不会再变。
    if (hit && GetTickCount64() - hitAt >= 500) {
        int settledDefault = 3, settledCvar = 3;
        unsigned char settledDb = 0;
        DWORD settledVal[3] = { 0 };
        if (ReadProcessMemory(h, a->base + a->defaultRva, &settledDb, 1, NULL))
            settledDefault = (settledDb == 0) ? 1 : 2;
        ULONGLONG svcNow = RealSvcPtr(h, a->base, a->svcRva);
        if (svcNow) {
            DWORD voff = SvcEffectiveValueOff(h, svcNow, a->svcValueOff, a->fullViews);
            SIZE_T got = 0;
            if (ReadProcessMemory(h, (BYTE*)(ULONG_PTR)svcNow + voff, settledVal,
                                  sizeof(settledVal), &got) && got == sizeof(settledVal))
                settledCvar = (settledVal[0] == 0 && settledVal[1] == 0 &&
                               settledVal[2] == 0) ? 1 : 2;
        }
        PinLog("svc settled probe pid=%lu default=%d cvar=%d val=%lu/%lu/%lu",
               (unsigned long)a->pid, settledDefault, settledCvar,
               (unsigned long)settledVal[0], (unsigned long)settledVal[1],
               (unsigned long)settledVal[2]);
        if (settledDefault == 1 && settledCvar == 1) {
            PinSetAntiSettled(a->pid);
            PinLog("anti settled pid=%lu probe_ms=%lld",
                   (unsigned long)a->pid, (long long)(GetTickCount64() - start));
        }
    }
    if (!hit) PinLog("svc probe pid=%lu timeout", (unsigned long)a->pid);
    CloseHandle(h);
    free(a);
    return 0;
}

// ============================================================================
// [10] 进程内注入
// ============================================================================
static int InjectEmitJcc(unsigned char *code, int *pn, unsigned char cc) {
    code[(*pn)++] = 0x0F;
    code[(*pn)++] = (unsigned char)(0x80 | cc);
    int field = *pn;
    code[(*pn)++] = 0; code[(*pn)++] = 0; code[(*pn)++] = 0; code[(*pn)++] = 0;
    return field;
}
static int InjectEmitJmp(unsigned char *code, int *pn) {
    code[(*pn)++] = 0xE9;
    int field = *pn;
    code[(*pn)++] = 0; code[(*pn)++] = 0; code[(*pn)++] = 0; code[(*pn)++] = 0;
    return field;
}
static void InjectFixRel32(unsigned char *code, int field, int target) {
    int rel = target - (field + 4);
    memcpy(code + field, &rel, 4);
}

// 生成注入线程的 x64 stub。它只写两类数据：
//   1) 已知的默认值字节（任何候选对象出现之前就开始抢写，这是注入的本职）；
//   2) 仅当候选对象通过服务对象形态校验后才清零其视图。
// 形态校验对齐 SvcNormalize：名称必须匹配 overrideArchive；
// fullViews 以 bool 对（1.0f/1 或 0/0）为主判据，voff 三元组只是附加视图：
// 三元组不合法时仍写字符串槽和 bool 主视图，只跳过三元组。
static int BuildInjectStub(unsigned char *code, int cap,
                           ULONGLONG objAddr, ULONGLONG defAddr, ULONGLONG stopAddr,
                           ULONGLONG zeroStrAddr, DWORD voff, BOOL fullViews) {
    if (!voff) voff = DEFAULT_SVC_VALUE_OFF;
    int n = 0, fail[32], nfail = 0;
#define EB(x) do { if (n >= cap) return 0; code[n++] = (unsigned char)(x); } while (0)
#define EB32(v) do { unsigned int _v = (unsigned int)(v); \
    EB(_v & 0xFF); EB((_v >> 8) & 0xFF); EB((_v >> 16) & 0xFF); EB((_v >> 24) & 0xFF); } while (0)
#define EBQ(v) do { unsigned long long _v = (unsigned long long)(v); \
    for (int _i = 0; _i < 8; _i++) EB((_v >> (8 * _i)) & 0xFF); } while (0)
#define JCC_FAIL(cc) do { if (n + 6 > cap) return 0; \
    fail[nfail++] = InjectEmitJcc(code, &n, (cc)); } while (0)

    int loopStart = n;
    // rax = *objAddr
    EB(0x48); EB(0xB8); EBQ(objAddr);
    EB(0x48); EB(0x8B); EB(0x00);
    EB(0x48); EB(0x85); EB(0xC0);
    JCC_FAIL(0x84);                         // jz afterWrites

    if (fullViews) {
        // boolPair: (float 1.0f, int 1) 或 (0, 0)
        EB(0x81); EB(0xB8); EB32(0x10); EB32(0x3F800000);
        if (n + 6 > cap) return 0;
        int pairNotOne = InjectEmitJcc(code, &n, 0x85);
        EB(0x81); EB(0xB8); EB32(0x14); EB32(1);
        JCC_FAIL(0x85);
        if (n + 5 > cap) return 0;
        int pairDone = InjectEmitJmp(code, &n);
        InjectFixRel32(code, pairNotOne, n);
        EB(0x81); EB(0xB8); EB32(0x10); EB32(0);
        JCC_FAIL(0x85);
        EB(0x81); EB(0xB8); EB32(0x14); EB32(0);
        JCC_FAIL(0x85);
        InjectFixRel32(code, pairDone, n);
    }

    // 在对象前 0x400 查找内联的 "overrideArchive\0"（两个 qword 比较）。
    EB(0x49); EB(0x89); EB(0xC0);           // mov r8, rax
    EB(0xB9); EB32(0x3F1);                  // mov ecx, 0x3F1
    int scanStart = n;
    EB(0x48); EB(0xBA); EBQ(0x656469727265766FULL);
    EB(0x49); EB(0x39); EB(0x10);           // cmp qword [r8], rdx
    if (n + 6 > cap) return 0;
    int notFirst = InjectEmitJcc(code, &n, 0x85);
    EB(0x48); EB(0xBA); EBQ(0x0065766968637241ULL);
    EB(0x49); EB(0x39); EB(0x50); EB(0x08); // cmp qword [r8+8], rdx
    if (n + 6 > cap) return 0;
    int matched = InjectEmitJcc(code, &n, 0x84);
    InjectFixRel32(code, notFirst, n);
    EB(0x49); EB(0xFF); EB(0xC0);           // inc r8
    EB(0xFF); EB(0xC9);                     // dec ecx
    if (n + 6 > cap) return 0;
    int more = InjectEmitJcc(code, &n, 0x85);
    InjectFixRel32(code, more, scanStart);
    if (n + 5 > cap) return 0;
    fail[nfail++] = InjectEmitJmp(code, &n); // no name: skip object writes
    InjectFixRel32(code, matched, n);

    // fullViews：先写入 bool 主视图和字符串槽；三元组非法也不影响它们。
    if (fullViews) {
        EB(0x49); EB(0xBA); EBQ(zeroStrAddr);       // mov r10, zeroStrAddr
        const DWORD slots[4] = { 0x08, 0x50, 0x118, 0x160 };
        for (int i = 0; i < 4; i++) {
            EB(0x4C); EB(0x89); EB(0x90); EB32(slots[i]); // mov [rax+slot], r10
        }
        for (DWORD off = 0x10; off <= 0x18; off += 4) {
            EB(0xC7); EB(0x80); EB32(off); EB32(0);   // mov dword [rax+off], 0
        }

        // voff 三元组: (1.0f,1,1) 或 (0,0,0)。非法时只跳过三元组，仍保留主视图写入。
        EB(0x81); EB(0xB8); EB32(voff); EB32(0x3F800000);
        if (n + 6 > cap) return 0;
        int triNotOne = InjectEmitJcc(code, &n, 0x85);
        EB(0x81); EB(0xB8); EB32(voff + 4); EB32(1);
        JCC_FAIL(0x85);
        EB(0x81); EB(0xB8); EB32(voff + 8); EB32(1);
        JCC_FAIL(0x85);
        if (n + 5 > cap) return 0;
        int triDone = InjectEmitJmp(code, &n);
        InjectFixRel32(code, triNotOne, n);
        EB(0x81); EB(0xB8); EB32(voff); EB32(0);
        JCC_FAIL(0x85);
        EB(0x81); EB(0xB8); EB32(voff + 4); EB32(0);
        JCC_FAIL(0x85);
        EB(0x81); EB(0xB8); EB32(voff + 8); EB32(0);
        JCC_FAIL(0x85);
        InjectFixRel32(code, triDone, n);
        for (DWORD off = voff; off <= voff + 8; off += 4) {
            EB(0xC7); EB(0x80); EB32(off); EB32(0);   // mov dword [rax+off], 0
        }
    } else {
        // 经典系只有一个经过扫描验证的 voff 三元组；不匹配就不能写。
        EB(0x81); EB(0xB8); EB32(voff); EB32(0x3F800000);
        if (n + 6 > cap) return 0;
        int triNotOne = InjectEmitJcc(code, &n, 0x85);
        EB(0x81); EB(0xB8); EB32(voff + 4); EB32(1);
        JCC_FAIL(0x85);
        EB(0x81); EB(0xB8); EB32(voff + 8); EB32(1);
        JCC_FAIL(0x85);
        if (n + 5 > cap) return 0;
        int triDone = InjectEmitJmp(code, &n);
        InjectFixRel32(code, triNotOne, n);
        EB(0x81); EB(0xB8); EB32(voff); EB32(0);
        JCC_FAIL(0x85);
        EB(0x81); EB(0xB8); EB32(voff + 4); EB32(0);
        JCC_FAIL(0x85);
        EB(0x81); EB(0xB8); EB32(voff + 8); EB32(0);
        JCC_FAIL(0x85);
        InjectFixRel32(code, triDone, n);
        for (DWORD off = voff; off <= voff + 8; off += 4) {
            EB(0xC7); EB(0x80); EB32(off); EB32(0);   // mov dword [rax+off], 0
        }
    }

    int afterWrites = n;
    for (int i = 0; i < nfail; i++) InjectFixRel32(code, fail[i], afterWrites);

    // 默认值字节: 对象未出生/校验失败时也照常写，循环直到 stop 标志。
    EB(0x48); EB(0xB9); EBQ(defAddr);
    EB(0xC6); EB(0x01); EB(0x00);           // mov byte [rcx], 0
    EB(0x48); EB(0xBA); EBQ(stopAddr);
    EB(0x80); EB(0x3A); EB(0x00);           // cmp byte [rdx], 0
    EB(0x75); EB(0x07);                     // jne done (skip jmp+handle)
    if (n + 5 > cap) return 0;
    int back = InjectEmitJmp(code, &n);
    InjectFixRel32(code, back, loopStart);
    EB(0x31); EB(0xC0); EB(0xC3);           // xor eax,eax; ret
    return n;
#undef EB
#undef EB32
#undef EBQ
#undef JCC_FAIL
}

// 进程内注入：对象指针出现且通过服务对象形态校验后，才把各视图和默认值字节写 0，
// 保持 holdMs 后由 stop 标志退出。只在 sig 校验通过后对 12.x 客户端调用。
static BOOL InjectSvcWriter(DWORD pid, BYTE *base, DWORD svcRva, DWORD defaultRva,
                            DWORD voff, BOOL fullViews, DWORD holdMs) {
    HANDLE h = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
                           PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION,
                           FALSE, pid);
    if (!h) {
        PinLog("inject open fail pid=%lu", (unsigned long)pid);
        return FALSE;
    }
    BYTE *mem = (BYTE*)VirtualAllocEx(h, NULL, 0x2000, MEM_COMMIT | MEM_RESERVE,
                                      PAGE_EXECUTE_READWRITE);
    if (!mem) {
        PinLog("inject alloc fail pid=%lu", (unsigned long)pid);
        CloseHandle(h);
        return FALSE;
    }
    ULONGLONG objAddr = (ULONGLONG)(ULONG_PTR)(base + svcRva);
    ULONGLONG defAddr = (ULONGLONG)(ULONG_PTR)(base + defaultRva);
    ULONGLONG stopAddr = (ULONGLONG)(ULONG_PTR)(mem + 0x1000);
    // stub 会把服务对象的字符串槽指向这里的 "0"；这页必须保留到游戏进程退出，
    // 不能和临时代码页一起释放，否则槽里的指针悬空，进世界读 CVar 时崩溃。
    BYTE *zeroPage = NULL;
    ULONGLONG zeroStrAddr = 0;
    SIZE_T wrote = 0;
    unsigned char zero = 0;
    const char zeroStr[2] = { '0', 0 };
    if (fullViews) {
        zeroPage = (BYTE*)VirtualAllocEx(h, NULL, 0x1000, MEM_COMMIT | MEM_RESERVE,
                                         PAGE_READWRITE);
        if (zeroPage &&
            WriteProcessMemory(h, zeroPage, zeroStr, sizeof(zeroStr), &wrote) &&
            wrote == sizeof(zeroStr)) {
            zeroStrAddr = (ULONGLONG)(ULONG_PTR)zeroPage;
        } else {
            if (zeroPage) VirtualFreeEx(h, zeroPage, 0, MEM_RELEASE);
            zeroPage = NULL;
        }
    }
    unsigned char code[0x400];
    int n = (!fullViews || zeroPage)
                ? BuildInjectStub(code, (int)sizeof(code), objAddr, defAddr, stopAddr,
                                  zeroStrAddr, voff, fullViews)
                : 0;
    BOOL ok = FALSE;
    BOOL freeMem = TRUE;
    BOOL threadStarted = FALSE;
    if (n > 0 &&
        WriteProcessMemory(h, mem, code, (SIZE_T)n, &wrote) && wrote == (SIZE_T)n &&
        WriteProcessMemory(h, mem + 0x1000, &zero, 1, &wrote)) {
        DWORD tid = 0;
        HANDLE th = CreateRemoteThread(h, NULL, 0, (LPTHREAD_START_ROUTINE)mem, NULL, 0, &tid);
        if (th) {
            threadStarted = TRUE;
            SetThreadPriority(th, THREAD_PRIORITY_HIGHEST);
            Sleep(holdMs);
            unsigned char one = 1;
            BOOL stopped = WriteProcessMemory(h, mem + 0x1000, &one, 1, &wrote) != 0;
            DWORD wr = WaitForSingleObject(th, 3000);
            CloseHandle(th);
            if (!stopped || wr != WAIT_OBJECT_0) {
                // Shellcode may still be executing; never free its page in that case.
                freeMem = FALSE;
                PinLog("inject stuck pid=%lu stop=%d wr=%lu",
                       (unsigned long)pid, (int)stopped, (unsigned long)wr);
            }
            ok = TRUE;
            PinLog("inject pid=%lu hold=%lums code=%d validated=1",
                   (unsigned long)pid, (unsigned long)holdMs, n);
        } else {
            PinLog("inject thread fail pid=%lu err=%lu",
                   (unsigned long)pid, (unsigned long)GetLastError());
        }
    } else {
        PinLog("inject write fail pid=%lu err=%lu",
               (unsigned long)pid, (unsigned long)GetLastError());
    }
    // 远程线程没启动时游戏对象从未拿到 zeroPage 指针，可安全释放；
    // 一旦线程跑过，zeroPage 必须保留到进程退出（由系统回收）。
    if (!threadStarted && zeroPage) VirtualFreeEx(h, zeroPage, 0, MEM_RELEASE);
    if (freeMem) VirtualFreeEx(h, mem, 0, MEM_RELEASE);
    CloseHandle(h);
    return ok;
}

typedef struct { DWORD pid; BYTE *base; DWORD svcRva; DWORD defaultRva; DWORD voff; BOOL fullViews; } InjectArg;

static DWORD WINAPI InjectThread(LPVOID param) {
    InjectArg *a = (InjectArg*)param;
    InjectSvcWriter(a->pid, a->base, a->svcRva, a->defaultRva, a->voff, a->fullViews, 3500);
    free(a);
    return 0;
}

// ============================================================================
// [11] 主流程：PIN、写线程与进程监视（核心）
// ============================================================================
// 辅助写线程：启动 10 秒内满速写默认值字节（多线程提高抢中概率）。
// ABOVE_NORMAL：略高于游戏，但不抢系统线程。
static DWORD WINAPI UncensorWriter(LPVOID param) {
    PinArg *a = (PinArg*)param;
    HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_VM_WRITE |
                           PROCESS_VM_OPERATION | SYNCHRONIZE, FALSE, a->pid);
    if (h) {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
        unsigned char zero = 0;
        LONG fails = 0;
        LONG iters = 0;
        while (g_thrRunning && GetTickCount64() < a->endTick) {
            if ((iters & 0x3F) == 0 && PinGetAntiSettled(a->pid)) break;
            if (WriteFast(h, a->base + a->rva, &zero, 1)) {
                fails = 0;
                ULONGLONG now = GetTickCount64();
                if (now >= a->fullEndTick) {
                    if (WaitForSingleObject(h, 0) == WAIT_OBJECT_0) break;
                    Sleep(50);
                } else if (now >= a->spinEndTick) {
                    // 前 2 秒满速覆盖注册/对象创建；之后降频，只做兜底。
                    Sleep(2);
                }
            } else if (++fails > 64) {
                break;
            }
            if ((++iters & 0xFFF) == 0 && GetTickCount64() < a->fullEndTick &&
                WaitForSingleObject(h, 0) == WAIT_OBJECT_0) break;
        }
        CloseHandle(h);
    }
    free(a);
    return 0;
}

static void ShowIniSaveWarn(void);
static void PostToast(int id);
// 标记载入界面验证是否适用：只有正式服 + textLocale=zhCN 才适用；
// 反和谐被跳过时不能把零售 zhCN 的界面验证也标成“不适用”。
static void VerifyMarkLocale(DWORD pid, ClientKind kind, const wchar_t *path, BOOL havePath, BOOL expired) {
    if (kind != CK_RETAIL) {
        VerifySetLocale(pid, 4);
        return;
    }
    wchar_t tl[32] = L"";
    if (!havePath || !ReadWtfValue(path, "textLocale", tl, 32) || _wcsicmp(tl, L"zhCN") != 0) {
        VerifySetLocale(pid, 4);
        return;
    }
    if (expired) VerifySetLocale(pid, 3);
}

static DWORD WINAPI UncensorPinThreadBody(DWORD pid);

// 用受限句柄解析客户端类型：pin 线程拿不到全权限时，状态栏也能显示可读结果。
static ClientKind ResolvePinKind(DWORD pid, wchar_t *path, int cap, BOOL *havePath) {
    DWORD psz = (DWORD)cap;
    path[0] = 0;
    *havePath = FALSE;
    HANDLE hq = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (hq) {
        *havePath = QueryFullProcessImageNameW(hq, 0, path, &psz) != 0;
        CloseHandle(hq);
    }
    ClientKind kind = *havePath ? KindFromPath(path) : CK_RETAIL;
    if (!OffForKind(kind)) kind = CK_RETAIL;
    return kind;
}

// pin 线程在拿到进程句柄前失败（多见于游戏以管理员权限启动、本工具是普通权限）：
// 记录失败阶段和错误码，并让状态栏显示「反和谐无法访问（需管理员）」，
// 而不是停在「游戏运行中」让用户以为一切正常。
static void PinMarkAccessFail(DWORD pid, const char *stage, DWORD err) {
    wchar_t path[1024] = L"";
    BOOL havePath = FALSE;
    ClientKind kind = ResolvePinKind(pid, path, 1024, &havePath);
    // q=1 说明进程还在、受限查询能过，只是全权限句柄被拒（典型提权问题）
    PinLog("pin %s fail pid=%lu err=%lu q=%d", stage, (unsigned long)pid, (unsigned long)err, havePath ? 1 : 0);
    LogMsg(L"PID %lu: 无法访问游戏进程（错误 %lu），请完全退出游戏和本程序，再右键本程序选择「以管理员身份运行」",
           (unsigned long)pid, (unsigned long)err);
    if (err == ERROR_ACCESS_DENIED) {
        static LONG lastAdminPid = 0;
        LONG oldPid = InterlockedExchange(&lastAdminPid, (LONG)pid);
        if ((DWORD)oldPid != pid) PostToast(TOAST_ADMIN_REQUIRED);
    }
    VerifyUpdate(pid, (int)kind, 3, 7, 4, 4);
    VerifyMarkLocale(pid, kind, path, havePath, FALSE);
}

// 在 .text 里找一段现成的 mov al,1; ret（CVar 回调用）。
static DWORD FindReturnTrueGadgetRva(HANDLE h, BYTE *base) {
    PeSection text;
    if (!GetPeSection(h, base, ".text", &text)) return 0;
    BYTE *tx = ReadSection(h, base, &text);
    if (!tx) return 0;
    DWORD rva = 0;
    for (DWORD i = 0; i + 3 <= text.size; i++) {
        if (tx[i] == 0xB0 && tx[i + 1] == 0x01 && tx[i + 2] == 0xC3) {
            rva = text.va + i;
            break;
        }
    }
    free(tx);
    return rva;
}

// violenceLevel 的 CVar 对象在堆上，名字哈希是 FNV-1a64(小写)。进世界时注册的
// 回调会在 zhCN/koKR 把运行时档位全局钳回 1。这里定位对象，把回调列表里每一项
// 的 invoker（element+0x08）换成 .text 里现成的 mov al,1; ret：回调恒真返回、
// 不再钳回；manager/闭包原样保留，退出清理路径不受影响。
#define VIOLENCE_CVAR_HASH 0xb48b9da317a246f6ULL
#define VIOLENCE_CVAR_NAME "violenceLevel"
#define VIOLENCE_CVAR_NAME_LEN 13
#define VIOLENCE_CVAR_ELEM_SIZE 0x28
#define VIOLENCE_CVAR_MAX_ELEMS 1024

static BOOL ViolenceCvarRead(HANDLE h, ULONGLONG obj, DWORD *outSize, ULONGLONG *outVec,
                             ULONGLONG *outName) {
    if (obj < 0x10000) return FALSE;
    BYTE o[0xb0];
    SIZE_T got = 0;
    if (!ReadProcessMemory(h, (PVOID)(ULONG_PTR)obj, o, sizeof(o), &got) || got != sizeof(o))
        return FALSE;
    if (*(const ULONGLONG*)(o + 0x68) != VIOLENCE_CVAR_HASH) return FALSE;
    ULONGLONG namePtr = *(const ULONGLONG*)(o + 0x70);
    ULONGLONG nameLen = *(const ULONGLONG*)(o + 0x78);
    if (nameLen != VIOLENCE_CVAR_NAME_LEN || namePtr < 0x10000) return FALSE;
    char nm[VIOLENCE_CVAR_NAME_LEN + 1] = {0};
    if (!ReadProcessMemory(h, (PVOID)(ULONG_PTR)namePtr, nm, VIOLENCE_CVAR_NAME_LEN, &got) ||
        got != VIOLENCE_CVAR_NAME_LEN)
        return FALSE;
    if (_strnicmp(nm, VIOLENCE_CVAR_NAME, VIOLENCE_CVAR_NAME_LEN) != 0) return FALSE;
    DWORD sz = *(const DWORD*)(o + 0xa0);
    DWORD cap = *(const DWORD*)(o + 0xa8);
    ULONGLONG vec = *(const ULONGLONG*)(o + 0x98);
    if (sz > VIOLENCE_CVAR_MAX_ELEMS || cap > 4096 || sz > cap) return FALSE;
    if (sz && vec < 0x10000) return FALSE;
    if (outSize) *outSize = sz;
    if (outVec) *outVec = vec;
    if (outName) *outName = namePtr;
    return TRUE;
}

static ULONGLONG FindViolenceCvar(HANDLE h) {
    const SIZE_T CH = 1024 * 1024;
    BYTE *buf = (BYTE*)malloc(CH);
    if (!buf) return 0;
    ULONGLONG found = 0;
    ULONG_PTR addr = 0x10000;
    while (!found) {
        MEMORY_BASIC_INFORMATION m;
        if (!VirtualQueryEx(h, (BYTE*)addr, &m, sizeof(m))) break;
        ULONG_PTR base = (ULONG_PTR)m.BaseAddress;
        SIZE_T size = m.RegionSize;
        if (!size) break;
        ULONG_PTR next = base + size;
        if (next <= addr) break;
        addr = next;
        if (m.State != MEM_COMMIT || m.Type != MEM_PRIVATE) continue;
        if (m.Protect & (PAGE_GUARD | PAGE_NOACCESS)) continue;
        DWORD p = m.Protect & 0xFF;
        if (p != PAGE_READWRITE && p != PAGE_EXECUTE_READWRITE && p != PAGE_WRITECOPY &&
            p != PAGE_EXECUTE_WRITECOPY)
            continue;
        for (SIZE_T off = 0; off < size && !found; off += CH) {
            SIZE_T want = size - off;
            if (want > CH) want = CH;
            SIZE_T got = 0;
            if (!ReadProcessMemory(h, (BYTE*)(base + off), buf, want, &got) ||
                got < sizeof(ULONGLONG))
                continue;
            SIZE_T start = (SIZE_T)((0 - (base + off)) & 7);
            for (SIZE_T i = start; i + 8 <= got; i += 8) {
                if (*(const ULONGLONG*)(buf + i) != VIOLENCE_CVAR_HASH) continue;
                ULONGLONG cand = (ULONGLONG)(base + off + i) - 0x68;
                if (ViolenceCvarRead(h, cand, NULL, NULL, NULL)) {
                    found = cand;
                    break;
                }
            }
        }
        if (addr > 0x7fffffffffffULL) break;
    }
    free(buf);
    return found;
}

static int ViolenceCvarDisarm(HANDLE h, BYTE *base, ULONGLONG obj, DWORD gadgetRva,
                              DWORD *outSize) {
    DWORD sz = 0;
    ULONGLONG vec = 0, namePtr = 0;
    if (!ViolenceCvarRead(h, obj, &sz, &vec, &namePtr)) return -1;
    if (outSize) *outSize = sz;
    if (!sz) return 0;
    if (sz > VIOLENCE_CVAR_MAX_ELEMS) return -1;
    ULONGLONG want = (ULONGLONG)(ULONG_PTR)(base + gadgetRva);
    SIZE_T bytes = (SIZE_T)sz * VIOLENCE_CVAR_ELEM_SIZE;
    BYTE *els = (BYTE*)malloc(bytes);
    if (!els) return 0;
    SIZE_T got = 0;
    if (!ReadProcessMemory(h, (PVOID)(ULONG_PTR)vec, els, bytes, &got) || got != bytes) {
        free(els);
        return -1;
    }
    int wr = 0;
    for (DWORD i = 0; i < sz; i++) {
        BYTE *el = els + (SIZE_T)i * VIOLENCE_CVAR_ELEM_SIZE;
        if (*(const ULONGLONG*)el != namePtr) continue;
        ULONGLONG inv = *(const ULONGLONG*)(el + 0x08);
        ULONGLONG mgr = *(const ULONGLONG*)(el + 0x10);
        ULONGLONG fun = *(const ULONGLONG*)(el + 0x18);
        if (!fun) continue;
        if (inv == want) continue;
        if (inv < (ULONGLONG)(ULONG_PTR)base ||
            inv >= (ULONGLONG)(ULONG_PTR)base + 0x10000000ULL) continue;
        if (mgr < (ULONGLONG)(ULONG_PTR)base ||
            mgr >= (ULONGLONG)(ULONG_PTR)base + 0x10000000ULL) continue;
        ULONG_PTR at = (ULONG_PTR)(vec + (SIZE_T)i * VIOLENCE_CVAR_ELEM_SIZE + 0x08);
        if (!WriteProcessMemory(h, (PVOID)at, &want, 8, &got) || got != 8) continue;
        ULONGLONG back = 0;
        if (ReadProcessMemory(h, (PVOID)at, &back, 8, NULL) && back == want) wr++;
    }
    free(els);
    return wr;
}

typedef struct { DWORD pid; BYTE *base; DWORD rva; BOOL cvarDisarm; } ViolenceGuardArg;

// 暴力档位会被客户端在进世界/重载 CVar 时反复钳回 1；监视不受 20 秒窗口
// 与 2 分钟进程上限约束，一直持续到游戏进程退出。发现 CVar 回调注册后先把它
// disarm（invoker 换成恒真 gadget），之后重载 CVar 不会再钳回；全局仍然每次
// 只读 4 字节，不是 2 才补写。
static void ViolenceWatchLoop(HANDLE h, DWORD pid, BYTE *base, DWORD vRva, LONG *vWrites,
                              BOOL cvarDisarm) {
    LONG vMiss = 0;
    DWORD vVal = 2;
    ULONGLONG vCvar = 0;
    ULONGLONG vNextScan = 0;
    DWORD vScanWait = 1000;
    DWORD vGadget = 0;
    ULONGLONG vGadgetNext = 0;
    LONG vDisarms = 0;
    BOOL vCvarLogged = FALSE;
    BOOL vGadgetLogged = FALSE;
    BOOL vSawClamp = FALSE;    // 客户端真的钳回过档位后才找 CVar 回调（进世界/重载 CVar 前不存在）
    ULONGLONG vCvarCheckAt = 0;
    while (g_thrRunning) {
        DWORD w = WaitForSingleObject(h, 1000);
        if (w == WAIT_OBJECT_0) break;
        if (w == WAIT_FAILED && ++vMiss > 5) { VerifySetViolence(pid, 3); break; }
        if (!g_thrRunning) break;
        if (cvarDisarm && vSawClamp) {
            // 仅 12.x 正式服/无限服：定位 violenceLevel CVar，回调注册后 disarm。
            // 首次钳回前不扫堆；打掉后稳定无新动作降为 5 秒复查。
            ULONGLONG nowTick = GetTickCount64();
            if (nowTick >= vCvarCheckAt) {
                DWORD csz = 0;
                ULONGLONG vec = 0;
                int wr = 0;
                BOOL cvarOk = vCvar && ViolenceCvarRead(h, vCvar, &csz, &vec, NULL);
                if (vCvar && !cvarOk) vCvar = 0;
                if (!vCvar && nowTick >= vNextScan) {
                    vCvar = FindViolenceCvar(h);
                    if (vCvar) {
                        vScanWait = 1000;
                        cvarOk = ViolenceCvarRead(h, vCvar, &csz, &vec, NULL);
                        if (cvarOk && !vCvarLogged) {
                            PinLog("violence cvar pid=%lu obj=0x%llX callbacks=%lu",
                                   (unsigned long)pid, (unsigned long long)vCvar, (unsigned long)csz);
                            vCvarLogged = TRUE;
                        }
                        if (!cvarOk) vCvar = 0;
                    } else {
                        vNextScan = nowTick + vScanWait;
                        if (vScanWait < 30000) vScanWait *= 2;
                        if (vScanWait > 30000) vScanWait = 30000;
                    }
                }
                if (vCvar && csz > 0) {
                    if (!vGadget && nowTick >= vGadgetNext) {
                        vGadget = FindReturnTrueGadgetRva(h, base);
                        if (!vGadget) {
                            vGadgetNext = nowTick + 30000;
                            if (!vGadgetLogged) {
                                PinLog("violence cvar gadget not found pid=%lu", (unsigned long)pid);
                                vGadgetLogged = TRUE;
                            }
                        }
                    }
                    if (vGadget) {
                        DWORD csz2 = 0;
                        wr = ViolenceCvarDisarm(h, base, vCvar, vGadget, &csz2);
                        if (wr < 0) {
                            vCvar = 0;
                            vNextScan = nowTick + 1000;
                        } else if (wr > 0) {
                            vDisarms += wr;
                            PinLog("violence cvar disarm pid=%lu obj=0x%llX callbacks=%lu patched=%d total=%ld gadget=0x%lX",
                                   (unsigned long)pid, (unsigned long long)vCvar,
                                   (unsigned long)csz2, wr, (long)vDisarms, (unsigned long)vGadget);
                        }
                    }
                }
                vCvarCheckAt = nowTick + ((vDisarms > 0 && wr == 0) ? 5000 : 1000);
            }
        }
        DWORD vNow = 0;
        if (!ReadProcessMemory(h, base + vRva, &vNow, 4, NULL)) {
            if (++vMiss > 5) { VerifySetViolence(pid, 3); break; }
            continue;
        }
        vMiss = 0;
        if (vNow == 2) continue;
        vSawClamp = TRUE;
        DWORD vOld = vNow;
        if (!WriteFast(h, base + vRva, &vVal, sizeof(vVal))) {
            VerifySetViolence(pid, 3);
            continue;
        }
        if (vWrites) (*vWrites)++;
        BOOL vOk = ReadProcessMemory(h, base + vRva, &vNow, 4, NULL) != 0;
        VerifySetViolence(pid, vOk ? (vNow == 2 ? 1 : 2) : 3);
        LONG wc = vWrites ? *vWrites : 0;
        if (wc <= 3 || (wc % 10) == 0)
            PinLog("violence relock pid=%lu old=%lu now=%lu writes=%ld",
                   (unsigned long)pid, (unsigned long)vOld, (unsigned long)vNow, (long)wc);
    }
}

static DWORD WINAPI ViolenceGuardThread(LPVOID param) {
    ViolenceGuardArg *a = (ViolenceGuardArg*)param;
    if (!a) return 0;
    DWORD pid = a->pid; BYTE *base = a->base; DWORD vRva = a->rva;
    HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_VM_WRITE |
                           PROCESS_VM_OPERATION | SYNCHRONIZE, FALSE, pid);
    if (!h) {
        PinLog("violence guard open fail pid=%lu", (unsigned long)pid);
        VerifySetViolence(pid, 3);
        free(a);
        return 0;
    }
    if (RvaWritable(h, base, vRva, (DWORD)sizeof(DWORD)) == 0) {
        PinLog("violence guard fail pid=%lu rva=0x%lX", (unsigned long)pid, (unsigned long)vRva);
        VerifySetViolence(pid, 4);
        CloseHandle(h);
        free(a);
        return 0;
    }
    DWORD vCur = 0;
    BOOL vRd = ReadProcessMemory(h, base + vRva, &vCur, 4, NULL) != 0;
    if (!vRd || vCur > 2) {
        PinLog("violence stale pid=%lu rva=0x%lX cur=%lu", (unsigned long)pid,
               (unsigned long)vRva, (unsigned long)vCur);
        VerifySetViolence(pid, vRd ? 4 : 3);
        CloseHandle(h);
        free(a);
        return 0;
    }
    LONG vWrites = 0;
    DWORD vVal = 2;
    if (vCur != 2 && WriteFast(h, base + vRva, &vVal, sizeof(vVal))) vWrites++;
    DWORD vBack = 0;
    BOOL vRead = ReadProcessMemory(h, base + vRva, &vBack, 4, NULL) != 0;
    PinLog("violence pid=%lu rva=0x%lX writes=%ld cur=%lu read=%d",
           (unsigned long)pid, (unsigned long)vRva, (long)vWrites,
           (unsigned long)vBack, (int)vRead);
    if (vRead && vBack == 2) {
        LogMsg(L"暴力: 运行时档位已锁定为 2 (PID %lu)", (unsigned long)pid);
        VerifySetViolence(pid, 1);
    } else {
        LogMsg(L"暴力: 运行时档位回读未通过 (PID %lu)", (unsigned long)pid);
        VerifySetViolence(pid, vRead ? 2 : 3);
    }
    ViolenceWatchLoop(h, pid, base, vRva, &vWrites, a->cvarDisarm);
    PinLog("violence pid=%lu final writes=%ld", (unsigned long)pid, (long)vWrites);
    CloseHandle(h);
    free(a);
    return 0;
}

static void StartViolenceGuard(DWORD pid, BYTE *base, DWORD vRva, BOOL cvarDisarm) {
    if (!vRva || !base) { VerifySetViolence(pid, 4); return; }
    ViolenceGuardArg *a = (ViolenceGuardArg*)malloc(sizeof(*a));
    if (!a) { VerifySetViolence(pid, 3); return; }
    a->pid = pid; a->base = base; a->rva = vRva; a->cvarDisarm = cvarDisarm;
    HANDLE t = CreateThread(NULL, 0, ViolenceGuardThread, a, 0, NULL);
    if (t) CloseHandle(t);
    else { free(a); VerifySetViolence(pid, 3); }
}

// 线程统一出口：释放去重记录的 active 标志。线程失败退出时记录保留，
// 看门狗按 PIN_RETRY_MS 节流重试，而不是一次失败终身跳过。
static DWORD WINAPI UncensorPinThread(LPVOID param) {
    DWORD pid = (DWORD)(ULONG_PTR)param;
    PinLog("--- PID %lu ---", (unsigned long)pid);
    DWORD r = UncensorPinThreadBody(pid);
    EnterCriticalSection(&g_pinCS);
    for (int i = 0; i < g_pinN; i++) {
        if (g_pinPids[i].pid == pid) { g_pinPids[i].active = FALSE; break; }
    }
    LeaveCriticalSection(&g_pinCS);
    PinLog("--- END %lu ---", (unsigned long)pid);
    return r;
}

static DWORD WINAPI UncensorPinThreadBody(DWORD pid) {
    ULONGLONG ct = GetProcStartTime(pid);
    // 等主模块映射完成：模块出现 / 进程退出 / 补丁窗口结束为界，不按固定秒数卡点。
    BYTE *base = NULL;
    HANDLE hWait = OpenProcess(SYNCHRONIZE, FALSE, pid);
    while (!base) {
        base = FindWowModuleBase(pid);
        if (base) break;
        if (!hWait) break;  // 进程已退出或无权同步，交给失败分支
        if (WaitForSingleObject(hWait, 5) == WAIT_OBJECT_0) break;
        if (ct && ProcAgeMsFromFt(ct) >= PATCH_ACTIVE_MS) break;
    }
    if (hWait) CloseHandle(hWait);
    if (!base) {
        PinMarkAccessFail(pid, "base", GetLastError());
        return 0;
    }
    HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_VM_WRITE |
                           PROCESS_VM_OPERATION | SYNCHRONIZE, FALSE, pid);
    if (!h) {
        PinMarkAccessFail(pid, "open", GetLastError());
        return 0;
    }
    wchar_t path[1024] = L"";
    DWORD psz = 1024;
    BOOL havePath = QueryFullProcessImageNameW(h, 0, path, &psz);
    ClientKind kind = havePath ? KindFromPath(path) : CK_RETAIL;
    PinLogW(L"pin exe=%ls pid=%lu", havePath ? path : L"?", (unsigned long)pid);
    VerifyUpdate(pid, (int)kind, 0, 0, 0, 0);  // 先登记类型，校验期间界面按“待定”处理
    // 记录构建 vs 实际 exe 版本：不一致说明客户端更新或回退，偏移按未适配重扫。
    wchar_t curVer[64] = L"", recVer[64] = L"";
    BOOL buildChanged = FALSE;
    if (havePath) {
        GetExeVersion(path, curVer, 64);
        if (!curVer[0]) PinLog("build version unreadable pid=%lu", (unsigned long)pid);
        if (curVer[0] && ReadRecordedKey(kind, L"version", recVer, 64) &&
            !ClientVersionSame(recVer, curVer)) {
            buildChanged = TRUE;
            PinLog("build changed pid=%lu rec=%ls cur=%ls",
                   (unsigned long)pid, recVer, curVer);
        }
    }
    // 客户端版本变了：旧 inject 不再沿用，需用户在设置里重新开启。
    if (g_injectAllowed && buildChanged) {
        g_injectAllowed = FALSE;
        PinLog("inject reset build pid=%lu rec=%ls cur=%ls",
               (unsigned long)pid, recVer, curVer);
    }
    const ClientOffsets *off = OffForKind(kind);
    if (!off) {
        // 无法识别的安装目录（不在已知客户端列表里）：不处理，避免后续空指针。
        PinLog("skip unknown client pid=%lu", (unsigned long)pid);
        VerifyUpdate(pid, (int)kind, 3, 4, 4, 4);
        VerifyMarkLocale(pid, kind, path, havePath, FALSE);
        CloseHandle(h);
        return 0;
    }
    // 偏移为空：第一次运行，从正在运行的客户端里自动扫描，写入 ini。
    if (!OffReady(off)) {
        PinLog("scan begin kind=%d pid=%lu", (int)kind, (unsigned long)pid);
        // .text 启动早期是加密的，刚 pin 上时扫描会失败；ScanAndSaveOffsets 在补丁
        // 窗口内重试，直到 .text 解密、注册代码和 svc 对象就绪。
        BOOL saved = FALSE;
        BOOL scanOk = ScanAndSaveOffsets(h, base, kind, path, havePath, (ClientOffsets*)off, &saved, ct);
        if (!scanOk) {
            PinLog("scan failed kind=%d pid=%lu", (int)kind, (unsigned long)pid);
            LogMsg(L"偏移扫描失败，请确认游戏已到登录界面后重试");
            VerifyUpdate(pid, (int)kind, 3, 6, 4, 4);
            VerifyMarkLocale(pid, kind, path, havePath, FALSE);
            CloseHandle(h);
            return 0;
        }
        if (saved) {
            PinLog("scan saved kind=%d", (int)kind);
            LogMsg(L"已抓取客户端偏移，请正常退出游戏，再次进入即可生效");
            PostToast(TOAST_OFFSETS_CAPTURED);
            VerifyUpdate(pid, (int)kind, 3, 2, 4, 4);
            PinMarkRestart(pid);
            VerifyMarkLocale(pid, kind, path, havePath, FALSE);
            CloseHandle(h);
            return 0;
        }
        // 扫描成功但 ini 写不进去（目录只读/权限不足）：本次直接用新偏移继续
        PinLog("scan unsaved kind=%d pid=%lu", (int)kind, (unsigned long)pid);
        LogMsg(L"已抓取客户端偏移，但无法写入配置；本次直接使用新偏移");
        ShowIniSaveWarn();
    }
    DWORD rva = off->uncensor_rva;
    // 区域判断：读客户端 WTF 的 portal。只有明确 CN 才处理；非 CN 跳过；
    // 读不到/路径未知时 fail-closed，不写内存（之后窗口内还可重试读取）。
    {
        wchar_t portal[32] = L"";
        BOOL portalOk = havePath && ReadWtfPortal(path, portal, 32);
        if (!portalOk) {
            PinLog("skip region unknown pid=%lu havePath=%d", (unsigned long)pid, (int)havePath);
            LogMsg(L"PID %lu: 无法读取客户端区域（WTF portal），已跳过反和谐", (unsigned long)pid);
            VerifyUpdate(pid, (int)kind, 3, 8, 4, 4);
            VerifyMarkLocale(pid, kind, path, havePath, FALSE);
            CloseHandle(h);
            return 0;
        }
        if (_wcsicmp(portal, L"CN") != 0) {
            PinLogW(L"skip portal=%ls pid=%lu", portal, (unsigned long)pid);
            LogMsg(L"PID %lu: 客户端区域为 %ls（非国服），反和谐无需处理", (unsigned long)pid, portal);
            VerifyUpdate(pid, (int)kind, 2, 3, 4, 4);
            VerifyMarkLocale(pid, kind, path, havePath, FALSE);
            CloseHandle(h);
            return 0;
        }
    }
    // 版本保护：注册代码处应为 sete bl (0F 94 C3)，且存默认值指令的目标和 svc 槽
    // 都要与 ini 里的 uncensor_rva / svc_rva 配套（见 VerifyConfiguredOffsets）。
    // .text 在启动早期是加密的，解密完成时间随机型而异（实测 0.3~4.5s，期间还会短暂
    // 不可读）：不按固定秒数判过期，等到签名真正可读为止——可读且配套就直接用，
    // 可读但不配套才说明偏移失效去重扫；只在进程退出或补丁窗口结束时放弃。
    // exe 版本变了（更新或回退）直接重扫，不校验旧偏移。
    {
        DWORD sigRva = off->sig_rva;
        BOOL ok = FALSE, sigOk = FALSE;
        ULONGLONG waitStart = GetTickCount64();
        // 磁盘 exe 的 PE 解析结果只取一次，循环里与内存映射头比对（稳定字段/节表）。
        PeLayout diskPe;
        BOOL haveDiskPe = havePath && PeLoadFile(path, &diskPe);
        if (!buildChanged) {
            for (;;) {
                ok = VerifyConfiguredOffsets(h, base, sigRva, off->uncensor_rva, off->svc_rva, &sigOk,
                                             haveDiskPe ? &diskPe : NULL);
                if (ok || sigOk) break;
                if (WaitForSingleObject(h, 10) == WAIT_OBJECT_0) break;
                ULONGLONG age = ct ? ProcAgeMsFromFt(ct) : GetTickCount64() - waitStart;
                if (age >= PATCH_ACTIVE_MS) break;
            }
            if (ok) {
                ULONGLONG waited = GetTickCount64() - waitStart;
                if (waited >= 1000)
                    PinLog("verify wait pid=%lu ms=%llu", (unsigned long)pid, (unsigned long long)waited);
            }
        }
        if (!ok && !sigOk && WaitForSingleObject(h, 0) == WAIT_OBJECT_0) {
            PinLog("pin abort: process exited pid=%lu", (unsigned long)pid);
            CloseHandle(h);
            return 0;
        }
        if (sigOk && !ok)
            PinLog("config verify fail pid=%lu sig=0x%lX u=0x%lX svc=0x%lX",
                   (unsigned long)pid, (unsigned long)sigRva, (unsigned long)off->uncensor_rva,
                   (unsigned long)off->svc_rva);
        if (buildChanged || (sigOk && !ok)) {
            // 客户端版本变化或偏移确实失效：自动重扫新版本并写回 ini（自更新开着时会走到）。
            PinLog("rescan begin kind=%d pid=%lu%s", (int)kind, (unsigned long)pid,
                   buildChanged ? " (build changed)" : " (offset mismatch)");
            BOOL saved = FALSE;
            BOOL scanOk = ScanAndSaveOffsets(h, base, kind, path, havePath, (ClientOffsets*)off, &saved, ct);
            if (!scanOk) {
                if (WaitForSingleObject(h, 0) == WAIT_OBJECT_0) {
                    PinLog("pin abort: process exited pid=%lu", (unsigned long)pid);
                    CloseHandle(h);
                    return 0;
                }
                PinLog("skip unsupported build pid=%lu ver=%ls", (unsigned long)pid,
                       curVer[0] ? curVer : L"?");
                LogMsg(L"PID %lu: 未适配的客户端版本，已跳过反和谐", (unsigned long)pid);
                VerifyUpdate(pid, (int)kind, 3, 4, 4, 4);
                VerifyMarkLocale(pid, kind, path, havePath, FALSE);
                CloseHandle(h);
                return 0;
            } else if (saved) {
                PinLog("rescan saved kind=%d ver=%ls", (int)kind, curVer[0] ? curVer : L"?");
                LogMsg(L"客户端版本已变化，已重新抓取偏移：请正常退出游戏，再次进入即可生效");
                PostToast(TOAST_CLIENT_UPDATED);
                VerifyUpdate(pid, (int)kind, 3, 2, 4, 4);
                PinMarkRestart(pid);
                VerifyMarkLocale(pid, kind, path, havePath, FALSE);
                CloseHandle(h);
                return 0;
            } else {
                rva = off->uncensor_rva;  // 用刚扫到的偏移继续
                PinLog("rescan unsaved kind=%d pid=%lu", (int)kind, (unsigned long)pid);
                LogMsg(L"客户端版本已变化，已抓取新偏移但无法写入配置；本次直接使用新偏移");
                ShowIniSaveWarn();
            }
        } else if (!ok) {
            // 窗口内一直读不到配置的签名：可能是极慢的 .text 解密，也可能是同版本构建
            // 签名移位 / ini 过期。此时 .text 通常已就绪，做一次全量扫描自愈：扫到就
            // 按重扫流程提示重启（下次启动用新偏移）；扫不到就按“已过写入窗口”处理。
            PinLog("verify wait expired pid=%lu sig=0x%lX, single rescan", (unsigned long)pid, (unsigned long)sigRva);
            BOOL saved = FALSE;
            BOOL scanOk = ScanAndSaveOffsets(h, base, kind, path, havePath, (ClientOffsets*)off, &saved, ct);
            if (scanOk) {
                rva = off->uncensor_rva;
                if (saved) {
                    PinLog("rescan saved kind=%d ver=%ls", (int)kind, curVer[0] ? curVer : L"?");
                    LogMsg(L"已重新抓取客户端偏移：请正常退出游戏，再次进入即可生效");
                    PostToast(TOAST_CLIENT_UPDATED);
                    VerifyUpdate(pid, (int)kind, 3, 2, 4, 4);
                    PinMarkRestart(pid);
                    VerifyMarkLocale(pid, kind, path, havePath, FALSE);
                    CloseHandle(h);
                    return 0;
                }
                PinLog("rescan unsaved kind=%d pid=%lu", (int)kind, (unsigned long)pid);
                LogMsg(L"已抓取新偏移但无法写入配置；本次直接使用新偏移");
                ShowIniSaveWarn();
            } else if (WaitForSingleObject(h, 0) == WAIT_OBJECT_0) {
                PinLog("pin abort: process exited pid=%lu", (unsigned long)pid);
                CloseHandle(h);
                return 0;
            }
        }
        // sig 与 ini 一致：客户端就是该 ini 记录的构建，直接引用记录里的
        // version / sha256，不重算 Wow.exe 哈希（100+ MB，启动窗口里不合算）。
        if (ok && !buildChanged) {
            wchar_t bver[64] = L"?", bsha[80] = L"?";
            if (ReadRecordedBuild(kind, bver, 64, bsha, 80))
                PinLog("build pid=%lu version=%ls sha256=%ls (ini record)",
                        (unsigned long)pid, bver, bsha);
            else if (ReadRecordedKey(kind, L"version", bver, 64))
                PinLog("build pid=%lu version=%ls sha256=? (ini record sha256 missing; not computed)",
                       (unsigned long)pid, bver);
            else
                PinLog("build pid=%lu version=? (ini record missing; not computed)",
                       (unsigned long)pid);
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
    ULONGLONG pinEnd, fullEnd;
    {
        FILETIME nowft; GetSystemTimeAsFileTime(&nowft);
        ULONGLONG now = ((ULONGLONG)nowft.dwHighDateTime << 32) | nowft.dwLowDateTime;
        ULONGLONG ageMs = ct ? (now - ct) / 10000 : 0;
        PinLog("pin start pid=%lu rva=0x%lX delta=%lldms", (unsigned long)pid, (unsigned long)rva, ct ? (long long)ageMs : -1LL);
        // 20 秒后注册窗口结束，后续写入没有任何意义，直接放手
        if (ct && ageMs >= PATCH_ACTIVE_MS) {
            // 2 分钟硬上限：超过后不再读该进程（重启程序的一次性重探测走 FullScan 分支）。
            if (ageMs >= PROC_MAX_MS && !ProcExistedBeforeApp(ct)) {
                PinLog("probe skip beyond cap pid=%lu age=%lldms",
                       (unsigned long)pid, (long long)ageMs);
                VerifyUpdate(pid, (int)kind, 3, 5, 4, 4);
                StartViolenceGuard(pid, base, off->violence_rva, kind == CK_RETAIL || kind == CK_FOREVER);
                VerifyMarkLocale(pid, kind, path, havePath, FALSE);
                CloseHandle(h);
                return 0;
            }
            // 窗口已过不能再写，但可以读当前内存，判断反和谐是否已经生效
            DWORD voff = off->svc_value_off ? off->svc_value_off : DEFAULT_SVC_VALUE_OFF;
            int vDefault = 3, vCvar = 3;
            unsigned char db = 0;
            if (ReadProcessMemory(h, base + off->uncensor_rva, &db, 1, NULL))
                vDefault = (db == 0) ? 1 : 2;
            DWORD cur[3] = {0};
            ULONGLONG svcObj = RealSvcPtr(h, base, off->svc_rva);
            if (svcObj) {
                SIZE_T got = 0;
                voff = SvcEffectiveValueOff(h, svcObj, voff, kind == CK_RETAIL || kind == CK_FOREVER);
                if (ReadProcessMemory(h, (BYTE*)(ULONG_PTR)svcObj + voff, cur, sizeof(cur), &got) && got == sizeof(cur))
                    vCvar = (cur[0] == 0 && cur[1] == 0 && cur[2] == 0) ? 1 : 2;
            }
            PinLog("probe age=%lldms pid=%lu default=%d cvar=%d val=%lu/%lu/%lu",
                   (long long)ageMs, (unsigned long)pid, vDefault, vCvar, cur[0], cur[1], cur[2]);
            LogMsg(L"PID %lu: 已过写入窗口，当前反和谐状态 default=%d cvar=%d",
                   (unsigned long)pid, vDefault, vCvar);
            VerifyUpdate(pid, (int)kind, 1, 0, vDefault, vCvar);
            // 暴力档位不受窗口和 2 分钟上限约束：始终启动持续监视，发现被
            // 客户端钳回 1 就补写，直到游戏进程退出。
            StartViolenceGuard(pid, base, off->violence_rva, kind == CK_RETAIL || kind == CK_FOREVER);
            VerifyMarkLocale(pid, kind, path, havePath, FALSE);  // 等只读扫描出结果再定 1/2/3
            CloseHandle(h);
            return 0;
        }
        ULONGLONG tick = GetTickCount64();
        pinEnd = tick + (ct ? (PATCH_ACTIVE_MS - ageMs) : PATCH_ACTIVE_MS);
        ULONGLONG fullMs = (!ct || ageMs < PATCH_FULL_MS)
                               ? (ct ? PATCH_FULL_MS - ageMs : PATCH_FULL_MS) : 0;
        fullEnd = tick + fullMs;
    }
    // 写前地址守卫：默认值字节和服务对象指针槽必须落在可写 PE 节里。
    // PE 头读不到（-1）时放行，避免启动早期误判触发重扫。
    int uW = RvaWritable(h, base, off->uncensor_rva, 1);
    int sW = off->svc_rva ? RvaWritable(h, base, off->svc_rva, (DWORD)sizeof(ULONGLONG)) : 1;
    // 目标偏移本身还必须是 overrideArchive 的布尔默认值字节：旧值只可能是 0/1。
    // 若 ini 过期/指到了别处，先不要写；走下面的重扫，重扫后仍不对就放弃本进程。
    unsigned char oldDefaultByte = 0xFF;
    BOOL oldDefaultOk = ReadProcessMemory(h, base + off->uncensor_rva,
                                         &oldDefaultByte, 1, NULL) &&
                        (oldDefaultByte == 0 || oldDefaultByte == 1);
    if (uW < 0 || sW < 0)
        PinLog("guard unknown pid=%lu u=%d svc=%d", (unsigned long)pid, uW, sW);
    if (uW == 0 || sW == 0 || !oldDefaultOk) {
        PinLog("guard fail pid=%lu u=0x%lX svc=0x%lX default=0x%02X ok=%d",
               (unsigned long)pid, (unsigned long)off->uncensor_rva,
               (unsigned long)off->svc_rva, (unsigned)oldDefaultByte, (int)oldDefaultOk);
        BOOL saved = FALSE;
        BOOL scanOk = ScanAndSaveOffsets(h, base, kind, path, havePath, (ClientOffsets*)off, &saved, ct);
        if (!scanOk) {
            PinLog("guard rescan failed pid=%lu", (unsigned long)pid);
            LogMsg(L"偏移校验失败，请确认游戏已到登录界面后重试");
            VerifyUpdate(pid, (int)kind, 3, 4, 4, 4);
            VerifyMarkLocale(pid, kind, path, havePath, FALSE);
            CloseHandle(h);
            return 0;
        }
        if (saved) {
            LogMsg(L"已抓取客户端偏移，请正常退出游戏，再次进入即可生效");
            PostToast(TOAST_OFFSETS_CAPTURED);
            VerifyUpdate(pid, (int)kind, 3, 2, 4, 4);
            PinMarkRestart(pid);
            VerifyMarkLocale(pid, kind, path, havePath, FALSE);
            CloseHandle(h);
            return 0;
        }
        rva = off->uncensor_rva;  // 用刚扫到的偏移继续
        PinLog("guard rescan unsaved pid=%lu", (unsigned long)pid);
        LogMsg(L"偏移校验失败，已抓取新偏移但无法写入配置；本次直接使用新偏移");
        ShowIniSaveWarn();
    }
    // 若上面刚重扫过（或第一次写前被绕过），重扫结果也必须是 0/1 才写。
    oldDefaultByte = 0xFF;
    if (!ReadProcessMemory(h, base + rva, &oldDefaultByte, 1, NULL) ||
        (oldDefaultByte != 0 && oldDefaultByte != 1)) {
        PinLog("default guard fail pid=%lu rva=0x%lX value=0x%02X", (unsigned long)pid,
               (unsigned long)rva, (unsigned)oldDefaultByte);
        LogMsg(L"PID %lu: 反和谐默认值偏移校验失败，已跳过本进程", (unsigned long)pid);
        VerifyUpdate(pid, (int)kind, 3, 4, 4, 4);
        VerifyMarkLocale(pid, kind, path, havePath, FALSE);
        CloseHandle(h);
        return 0;
    }
    VerifyUpdate(pid, (int)kind, 1, 0, 0, 0);
    // 载入界面只在正式服 + textLocale=zhCN 时适用；其余客户端标记为不适用。
    VerifyMarkLocale(pid, kind, path, havePath, FALSE);
    // 进程内注入：默认关闭；在设置菜单或 [settings] 里 inject = 1 显式开启（并写入 inject_ver）。
    if (g_injectAllowed) {
        InjectArg *ia = (InjectArg*)malloc(sizeof(InjectArg));
        if (ia) {
            ia->pid = pid;
            ia->base = base;
            ia->svcRva = off->svc_rva;
            ia->defaultRva = off->uncensor_rva;
            ia->voff = off->svc_value_off;
            ia->fullViews = (kind == CK_RETAIL || kind == CK_FOREVER);
            HANDLE it = CreateThread(NULL, 0, InjectThread, ia, 0, NULL);
            if (it) CloseHandle(it); else free(ia);
        }
    }
    // 服务对象出生竞速：独立线程，不等主线程每 256 次写的归一化节奏。
    {
        SvcProbeArg *sp = (SvcProbeArg*)malloc(sizeof(SvcProbeArg));
        if (sp) {
            sp->pid = pid;
            sp->base = base;
            sp->svcRva = off->svc_rva;
            sp->svcValueOff = off->svc_value_off;
            sp->defaultRva = off->uncensor_rva;
            sp->fullViews = (kind == CK_RETAIL || kind == CK_FOREVER);
            sp->endTick = pinEnd;
            HANDLE t = CreateThread(NULL, 0, SvcProbeThread, sp, 0, NULL);
            if (t) CloseHandle(t); else free(sp);
        }
    }
    for (int i = 1; i < PIN_WRITERS; i++) {
        PinArg *a = (PinArg*)malloc(sizeof(PinArg));
        if (!a) break;
        a->pid = pid; a->rva = rva; a->base = base; a->endTick = pinEnd;
        a->fullEndTick = fullEnd;
        a->spinEndTick = GetTickCount64() + 2000;
        HANDLE t = CreateThread(NULL, 0, UncensorWriter, a, 0, NULL);
        if (t) CloseHandle(t); else free(a);
    }
    // 保持 HIGHEST：TIME_CRITICAL（优先级 15）会饿死系统服务线程（12-13），
    // 多开时整机假死；HIGHEST（10）已经高于游戏线程的普通优先级，足够抢到时间片。
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    unsigned char zero = 0;
    LONG writes = 0;
    LONG fails = 0;
    ULONGLONG zeroStr = 0;
    // 暴力：运行时 violenceLevel 全局。zhCN/koKR 下 CVar 回调会把它钳回 1
    // （绿血档）。和界面修复一样：写进去、回读确认后就不再重复写；只有回读
    // 发现被改回时才补一次。
    // 所有客户端都先跑一次运行时特征扫描：扫到就以扫描结果为准（客户端更新后
    // 偏移移动也能自动跟上），扫描失败才回退到 ini 里的值。
    DWORD vScanned = 0;
    while (!vScanned) {
        if (TryScanViolenceRva(h, base, &vScanned)) break;
        if (WaitForSingleObject(h, 0) == WAIT_OBJECT_0) break;
        if (GetTickCount64() >= pinEnd) break;
        Sleep(100);
    }
    if (vScanned) {
        DWORD vOld = off->violence_rva;
        if (vOld != vScanned) {
            IniSaveLock();
            ((ClientOffsets*)off)->violence_rva = vScanned;
            BOOL vsaved = SaveOffsets(kind, off, havePath ? path : NULL);
            IniSaveUnlock();
            PinLog("violence scan pid=%lu rva=0x%lX (ini was 0x%lX) saved=%d",
                   (unsigned long)pid, (unsigned long)vScanned, (unsigned long)vOld, (int)vsaved);
        } else {
            PinLog("violence scan pid=%lu rva=0x%lX confirmed",
                   (unsigned long)pid, (unsigned long)vScanned);
        }
    }
    DWORD vRva = vScanned ? vScanned : off->violence_rva;
    DWORD vVal = 2;
    LONG vWrites = 0;
    if (vRva && RvaWritable(h, base, vRva, (DWORD)sizeof(vVal)) == 0) {
        PinLog("violence guard fail pid=%lu rva=0x%lX", (unsigned long)pid, (unsigned long)vRva);
        vRva = 0;
    }
    // 档位只应有 0/1/2；读到别的值说明 ini 已过期，宁可不写。
    if (vRva) {
        DWORD vCur = 0;
        if (ReadProcessMemory(h, base + vRva, &vCur, 4, NULL) && vCur > 2) {
            PinLog("violence stale pid=%lu rva=0x%lX cur=%lu", (unsigned long)pid,
                   (unsigned long)vRva, (unsigned long)vCur);
            vRva = 0;
        }
    }
    // 先写一次，后面只在回读不是 2 时补写。
    if (vRva) {
        DWORD vCur = 0;
        if (!ReadProcessMemory(h, base + vRva, &vCur, 4, NULL) || vCur != 2) {
            if (WriteFast(h, base + vRva, &vVal, sizeof(vVal))) vWrites++;
        }
    }
    // 只有 12.x 正式服/无限服使用完整的服务对象视图；经典系只写扫描验证过的
    // 数值三元组，避免把不同布局里的指针写坏（5.5.4 实测崩溃）。
    BOOL fullViews = (kind == CK_RETAIL || kind == CK_FOREVER);
    // 主线程：前 10 秒满速盲写默认值字节（ntdll 直写，另一个写线程同时
    // 参与）；后 10 秒降到 50ms 低频补写。若 antiSettled 已置位则提前退出，
    // 不再兜底窗口剩余时间（依赖“settled 后不会再回写”的实测假设）。
    // 不压 region，游戏正常上报 CN。观察式实测抢不进 1~2µs 的存-读窗口，
    // 只能写覆盖。
    while (g_thrRunning && GetTickCount64() < pinEnd) {
        if ((writes & 0x3F) == 0 && PinGetAntiSettled(pid)) break;
        if (WriteFast(h, base + rva, &zero, 1)) {
            fails = 0;
            writes++;
            if (writes == 1) {
                ULONGLONG ct0 = GetProcStartTime(pid);
                FILETIME nft0; GetSystemTimeAsFileTime(&nft0);
                ULONGLONG now0 = ((ULONGLONG)nft0.dwHighDateTime << 32) | nft0.dwLowDateTime;
                PinLog("default first write pid=%lu age=%lldms",
                       (unsigned long)pid, ct0 ? (long long)((now0 - ct0) / 10000) : -1LL);
            }
            if (vRva && (writes & 0x3FFF) == 0) {
                DWORD vCur = 0;
                if (!ReadProcessMemory(h, base + vRva, &vCur, 4, NULL) || vCur != 2) {
                    if (WriteFast(h, base + vRva, &vVal, sizeof(vVal))) vWrites++;
                }
            }
            ULONGLONG now = GetTickCount64();
            if (now < fullEnd) {
                if ((writes & 0xFF) == 0)
                    SvcNormalize(h, base, off->svc_rva, off->svc_value_off, &zeroStr, fullViews);
                if ((writes & 0xFFF) == 0 && WaitForSingleObject(h, 0) == WAIT_OBJECT_0) break;
            } else {
                SvcNormalize(h, base, off->svc_rva, off->svc_value_off, &zeroStr, fullViews);
                if (WaitForSingleObject(h, 0) == WAIT_OBJECT_0) break;
                Sleep(50);
            }
        } else if (++fails > 64) {
            break;  // 目标已退出或不可访问，线程不再空转
        }
    }
    if (PinGetAntiSettled(pid))
        PinLog("anti early stop pid=%lu writes=%ld", (unsigned long)pid, (long)writes);
    int antiDetail = SvcNormalize(h, base, off->svc_rva, off->svc_value_off, &zeroStr, fullViews);
    // 写后回读：默认值字节 + 服务对象三元组，区分“没写进去/被改回来/读不到”。
    DWORD voff = off->svc_value_off ? off->svc_value_off : DEFAULT_SVC_VALUE_OFF;
    int vDefault = 3, vCvar = 3;
    unsigned char db = 0;
    if (ReadProcessMemory(h, base + rva, &db, 1, NULL))
        vDefault = (db == 0) ? 1 : 2;
    DWORD cur[3] = {0};
    ULONGLONG svcObj = RealSvcPtr(h, base, off->svc_rva);
    if (svcObj) {
        SIZE_T got = 0;
        voff = SvcEffectiveValueOff(h, svcObj, voff, fullViews);
        if (ReadProcessMemory(h, (BYTE*)(ULONG_PTR)svcObj + voff, cur, sizeof(cur), &got) && got == sizeof(cur))
            vCvar = (cur[0] == 0 && cur[1] == 0 && cur[2] == 0) ? 1 : 2;
    }
    int antiCode = 0;
    if (vDefault == 2) antiCode = ANTI_DETAIL_DEFAULT;
    else if (vCvar == 2) antiCode = antiDetail ? antiDetail : ANTI_DETAIL_CVAR;
    else if (vCvar == 3) antiCode = antiDetail ? antiDetail : ANTI_DETAIL_READ;
    else if (vDefault == 3) antiCode = ANTI_DETAIL_READ;
    PinLog("verify pid=%lu default=%d cvar=%d val=%lu/%lu/%lu detail=%d",
           (unsigned long)pid, vDefault, vCvar, cur[0], cur[1], cur[2], antiCode);
    // 只有“该进程对象出生时已非 0”且最终回读没通过（默认值字节/服务对象视图），
    // 才提示注入；只置推荐标志，不自动改设置，选择权留给用户。
    if (!g_injectAllowed && !g_injectManualOff && (vDefault != 1 || vCvar != 1) &&
        PinGetSvcBirthBad(pid) && InterlockedExchange(&g_injectHintShown, 1) == 0) {
        InterlockedExchange(&g_injectRecommended, 1);
        LogMsg(L"默认值未抢到启动窗口，建议到设置开启「注入模式」（下次启动游戏生效）");
        PostToast(TOAST_INJECT_HINT);
    }
    VerifyUpdate(pid, (int)kind, 1, antiCode, vDefault, vCvar);
    if (writes > 0) {
        if (vDefault == 1 && vCvar == 1)
            LogMsg(L"反和谐: overrideArchive 已验证 (PID %lu, %ld 次, rva 0x%lX)", (unsigned long)pid, writes, (unsigned long)rva);
        else
            LogMsg(L"反和谐: 已写入，回读未通过 (PID %lu, default=%d cvar=%d)", (unsigned long)pid, vDefault, vCvar);
    }
    // 没有 violence_rva 的客户端（无限服/经典系）：反和谐窗口结束后再扫。
    // 启动早期 .text 可能还有未解密页，扫早了会误报 not found；扫到、进程退出
    // 或到达 2 分钟读上限为止，不按固定次数卡点。
    if (!vRva) {
        while (!vRva) {
            DWORD vFound = 0;
            if (TryScanViolenceRva(h, base, &vFound)) {
                vRva = vFound;
                IniSaveLock();
                ((ClientOffsets*)off)->violence_rva = vRva;
                BOOL vsaved = SaveOffsets(kind, off, havePath ? path : NULL);
                IniSaveUnlock();
                PinLog("violence scan pid=%lu rva=0x%lX saved=%d",
                       (unsigned long)pid, (unsigned long)vRva, (int)vsaved);
                break;
            }
            if (WaitForSingleObject(h, 0) == WAIT_OBJECT_0) break;
            if (!ct || ProcAgeMsFromFt(ct) >= PROC_MAX_MS) break;
            Sleep(500);
        }
        if (!vRva) PinLog("violence scan pid=%lu not found", (unsigned long)pid);
        if (vRva && RvaWritable(h, base, vRva, (DWORD)sizeof(vVal)) == 0) {
            PinLog("violence guard fail pid=%lu rva=0x%lX",
                   (unsigned long)pid, (unsigned long)vRva);
            vRva = 0;
        }
    }
    if (vRva) {
        DWORD vCur = 0;
        BOOL vRead = ReadProcessMemory(h, base + vRva, &vCur, 4, NULL) != 0;
        if (!vRead || vCur != 2) {
            if (WriteFast(h, base + vRva, &vVal, sizeof(vVal))) vWrites++;
            vRead = ReadProcessMemory(h, base + vRva, &vCur, 4, NULL) != 0;
        }
        PinLog("violence pid=%lu rva=0x%lX writes=%ld cur=%lu read=%d",
               (unsigned long)pid, (unsigned long)vRva, (long)vWrites,
               (unsigned long)vCur, (int)vRead);
        if (vRead && vCur == 2) {
            LogMsg(L"暴力: 运行时档位已锁定为 2 (PID %lu)", (unsigned long)pid);
            VerifySetViolence(pid, 1);
        } else {
            LogMsg(L"暴力: 运行时档位回读未通过 (PID %lu)", (unsigned long)pid);
            VerifySetViolence(pid, vRead ? 2 : 3);
        }
        // 暴力档位单独设置：固定地址的一个 DWORD，不套 20 秒窗口 / 2 分钟上限。
        // 进世界或重载 CVar 时客户端会反复钳回 1（实测不止一次，也可能很晚）；
        // 监视线程会 disarm CVar 回调并持续到游戏进程退出，每次只读 4 字节。
        ViolenceWatchLoop(h, pid, base, vRva, &vWrites, fullViews);
        PinLog("violence pid=%lu final writes=%ld", (unsigned long)pid, (long)vWrites);
    } else {
        VerifySetViolence(pid, 4);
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
    FILETIME nft; GetSystemTimeAsFileTime(&nft);
    ULONGLONG nnow = ((ULONGLONG)nft.dwHighDateTime << 32) | nft.dwLowDateTime;
    BOOL inWindow = (nnow > st ? (nnow - st) / 10000 : 0) < PATCH_ACTIVE_MS;
    ULONGLONG now = GetTickCount64();
    EnterCriticalSection(&g_pinCS);
    int idx = -1;
    for (int i = 0; i < g_pinN; i++) {
        if (g_pinPids[i].pid == pid && g_pinPids[i].start == st) { idx = i; break; }
    }
    if (idx >= 0) {
        // 反和谐已确认成功：本窗口内不再重起 pin 线程（尤其是没有暴力监视、
        // 写线程提前退出后窗口尚未结束的客户端）。
        if (g_pinPids[idx].antiSettled) {
            LeaveCriticalSection(&g_pinCS);
            return FALSE;
        }
        // 已提示“已抓取/版本变化，重启游戏生效”：不重试本进程，等新进程。
        if (g_pinPids[idx].needRestart) {
            LeaveCriticalSection(&g_pinCS);
            return FALSE;
        }
        // 线程在跑、或失败退出后还没到重试间隔：不重起。
        if (g_pinPids[idx].active || now - g_pinPids[idx].lastTry < PIN_RETRY_MS) {
            LeaveCriticalSection(&g_pinCS);
            return FALSE;
        }
        // 进程已过写入窗口：最多补一次只读状态探测，供重开程序后状态栏显示；
        // 探测过就不再重起，避免每秒一条线程。
        if (!inWindow && g_pinPids[idx].probeDone) {
            LeaveCriticalSection(&g_pinCS);
            return FALSE;
        }
    } else {
        if (g_pinN >= MAX_PROC) {
            // 表满说明同时运行的客户端已达到跟踪上限；不能挤掉活进程的记录，
            // 否则被挤掉的进程会被看门狗重复 pin，线程无限叠加。
            LeaveCriticalSection(&g_pinCS);
            return FALSE;
        }
        // pid 被新进程复用时，旧记录可能还没被 PrunePinPids 清掉。
        for (int i = 0; i < g_pinN; i++) {
            if (g_pinPids[i].pid == pid) { g_pinPids[i] = g_pinPids[--g_pinN]; break; }
        }
        idx = g_pinN++;
        g_pinPids[idx].pid = pid;
        g_pinPids[idx].start = st;
        g_pinPids[idx].kind = -1;
        g_pinPids[idx].vLocale = 0;
        g_pinPids[idx].vDefault = 0;
        g_pinPids[idx].vCvar = 0;
        g_pinPids[idx].vViolence = 0;
        g_pinPids[idx].antiState = 0;
        g_pinPids[idx].antiCode = 0;
        g_pinPids[idx].probeDone = FALSE;
        g_pinPids[idx].svcBirthBad = FALSE;
        g_pinPids[idx].antiSettled = FALSE;
        g_pinPids[idx].needRestart = FALSE;
    }
    g_pinPids[idx].active = TRUE;
    g_pinPids[idx].lastTry = now;
    if (!inWindow) g_pinPids[idx].probeDone = TRUE;  // 窗口外的线程只做一次只读探测
    LeaveCriticalSection(&g_pinCS);
    HANDLE t = CreateThread(NULL, 0, UncensorPinThread, (LPVOID)(ULONG_PTR)pid, 0, NULL);
    if (t) { CloseHandle(t); return TRUE; }
    // 起线程失败：放开 active，下一轮按节流重试
    EnterCriticalSection(&g_pinCS);
    for (int i = 0; i < g_pinN; i++)
        if (g_pinPids[i].pid == pid && g_pinPids[i].start == st) { g_pinPids[i].active = FALSE; break; }
    LeaveCriticalSection(&g_pinCS);
    return FALSE;
}

static DWORD WINAPI UncensorWatchThread(LPVOID unused) {
    (void)unused;
    // HIGHEST 足够；监视线程不能和写线程一起用 TIME_CRITICAL，否则系统线程被饿死
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    while (g_thrRunning) {
        PrunePinPids();
        // 增量监视每轮只往前看新出现的进程（见 ProcIncrementalPoll）；旧系统/异常
        // 时 WowProcs 回退 FindProcesses 全量快照，检测延迟同为 25ms。
        if (ProcIncrementalReady()) ProcIncrementalPoll(IsWowName);
        DWORD pids[16];
        int n = WowProcs(pids, 16);
        for (int i = 0; i < n; i++) {
            PinOnce(pids[i]);
        }
        Sleep(25);  // 25ms 轮询：Wow 启动 ~759ms 就要注册默认值，需要尽快 pin
    }
    return 0;
}

// 初始化/重置一个扫描目标（新进程或 pid 复用）。
static void ResetTarget(int slot, DWORD pid, ULONGLONG st) {
    g_targets[slot].pid = pid;
    g_targets[slot].startTime = st;
    g_targets[slot].target = TargetForProcess(st);
    g_targets[slot].parsedDone = FALSE;
    g_targets[slot].t2Scan = FALSE;
    g_targets[slot].anchorRun = FALSE;
    g_targets[slot].cancel = 0;
}
static void PatchAll(void) {
    EnterCriticalSection(&g_patchCS);
    DWORD all[16];
    int na = WowProcs(all, 16);
    DWORD pids[16];
    int n = 0;
    // 界面修复只针对正式服（_retail_），且载入界面跟着语言走：textLocale=zhCN 才修。
    // 美服简体客户端同样是 7.0 载入图，也需要修复；非 zhCN 正式服只做反和谐。
    for (int i = 0; i < na; i++) {
        // 已处理过的进程不再读路径/WTF：只监视有没有新的客户端启动。
        BOOL known = FALSE;
        for (int j = 0; j < g_targetCount; j++) if (g_targets[j].pid == all[i]) { known = TRUE; break; }
        if (!known)
            for (int j = 0; j < g_doneN; j++) if (g_done[j] == all[i]) { known = TRUE; break; }
        if (known) {
            pids[n++] = all[i];
            continue;
        }
        wchar_t path[1024];
        BOOL have = GetProcessPath(all[i], path, 1024);
        ClientKind kind = have ? KindFromPath(path) : CK_RETAIL;
        if (kind != CK_RETAIL) continue;  // 经典系/无限服由 pin 线程单独处理
        if (have) {
            wchar_t tl[32] = L"";
            if (!ReadWtfValue(path, "textLocale", tl, 32) || _wcsicmp(tl, L"zhCN") != 0) {
                static ULONGLONG lastSkipLog = 0;
                ULONGLONG nowt = GetTickCount64();
                if (nowt - lastSkipLog > 10000) {
                    lastSkipLog = nowt;
                    PinLogW(L"locale skip textLocale=%ls pid=%lu", tl, (unsigned long)all[i]);
                }
                continue;
            }
        }
        pids[n++] = all[i];
    }
    if (n == 0) { g_gameRunning = (na > 0); g_targetCount = 0; g_doneN = 0; LeaveCriticalSection(&g_patchCS); return; }
    g_gameRunning = TRUE;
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
        // 超过补丁窗口的客户端：不再写，直接放手（注入模式下界面扫描窗口
        // 更宽，窗口内的进程仍留给下面的扫描轮转）。
        // （重启 patcher 时已在游戏中的进程就属于这一类。）
        if (st) {
            FILETIME nft; GetSystemTimeAsFileTime(&nft);
            ULONGLONG nnow = ((ULONGLONG)nft.dwHighDateTime << 32) | nft.dwLowDateTime;
            if ((nnow - st) / 10000 >= LocaleScanWindowMs()) {
                BOOL doneAlready = FALSE;
                for (int d = 0; d < g_doneN; d++) if (g_done[d] == pids[i]) { doneAlready = TRUE; break; }
                if (!doneAlready && g_doneN < MAX_PROC) {
                    BOOL probeStarted = FALSE;
                    if (InterlockedExchange(&g_fullScanBusy, 1) == 0) {
                        FullScanJob *job = (FullScanJob*)malloc(sizeof(FullScanJob));
                        if (job) {
                            job->pid = pids[i];
                            job->target = TargetForProcess(st);
                            job->kind = CK_RETAIL;
                            job->startFt = st;
                            job->verifyOnly = TRUE;
                            // 重启后的一次性状态重探测不受 2 分钟限制；其余按进程启动时刻封顶。
                            if (ProcExistedBeforeApp(st)) {
                                job->endTick = 0;
                            } else {
                                ULONGLONG ageMs = (nnow - st) / 10000;
                                job->endTick = GetTickCount64() + (ageMs < PROC_MAX_MS ? PROC_MAX_MS - ageMs : 0);
                            }
                            HANDLE t = CreateThread(NULL, 0, FullScanThread, job, 0, NULL);
                            if (t) { CloseHandle(t); probeStarted = TRUE; }
                            else { InterlockedExchange(&g_fullScanBusy, 0); free(job); }
                        } else {
                            InterlockedExchange(&g_fullScanBusy, 0);
                        }
                    }
                    if (probeStarted) {
                        g_done[g_doneN++] = pids[i];
                        PinLog("probe old process pid=%lu", (unsigned long)pids[i]);
                    } else {
                        // 全量扫描一次只能跑一个；槽位忙时保持“检测中”，下一轮再试，
                        // 不能直接标成“界面未读回”。
                        PinLog("probe defer pid=%lu", (unsigned long)pids[i]);
                    }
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
                LogMsg(L"检测到游戏进程 (PID %lu)", (unsigned long)pids[i]);
                ResetTarget(g_targetCount, pids[i], st);
                g_targetCount++;
                PinOnce(pids[i]);
            }
        } else if (g_targets[j].startTime != st) {
            ResetTarget(j, pids[i], st);
            PinOnce(pids[i]);
            for (int d = 0; d < g_doneN; d++) if (g_done[d] == pids[i]) { g_done[d] = g_done[--g_doneN]; break; }
        }
    }
    FILETIME nowft; GetSystemTimeAsFileTime(&nowft);
    ULONGLONG nowFile = ((ULONGLONG)nowft.dwHighDateTime << 32) | nowft.dwLowDateTime;
    BOOL canScan[MAX_PROC] = { FALSE };
    ULONGLONG scanWin = LocaleScanWindowMs();
    for (int i = 0; i < g_targetCount; i++) {
        ULONGLONG ageMs = g_targets[i].startTime ? (nowFile - g_targets[i].startTime) / 10000 : 0;
        // 窗口到点不再仅凭时间判“界面未读回”：交给上面的 verifyOnly 只读探测
        // 判定（槽位忙则 probe defer，下一轮再试）；探测完成前保持“检测中”。
        BOOL done = FALSE;
        for (int d = 0; d < g_doneN; d++) if (g_done[d] == g_targets[i].pid) { done = TRUE; break; }
        if (!done && ageMs < scanWin && !g_targets[i].parsedDone) {
            canScan[i] = TRUE;  // 还没写进运行时解析表：参与全量扫描轮转
        }
    }
    // 全量扫描慢（实测可达 25 秒），同一时间只跑一个；按 g_scanTurn 轮转，
    // 多开时每个客户端在启动窗口内都能轮到，避免第一个进程一直占着扫描槽。
    if (!g_fullScanBusy) {
        for (int k = 0; k < g_targetCount; k++) {
            int idx = (g_scanTurn + k) % g_targetCount;
            if (!canScan[idx]) continue;
            FullScanJob *job = (FullScanJob*)malloc(sizeof(FullScanJob));
            if (!job) break;
            job->pid = g_targets[idx].pid;
            job->target = g_targets[idx].target;
            job->kind = CK_RETAIL;
            job->startFt = g_targets[idx].startTime;
            job->verifyOnly = FALSE;
            {
                ULONGLONG ageMs = nowFile > g_targets[idx].startTime
                                      ? (nowFile - g_targets[idx].startTime) / 10000 : 0;
                job->endTick = GetTickCount64() + (ageMs < PROC_MAX_MS ? PROC_MAX_MS - ageMs : 0);
            }
            if (InterlockedExchange(&g_fullScanBusy, 1) == 0) {
                HANDLE t = CreateThread(NULL, 0, FullScanThread, job, 0, NULL);
                if (t) CloseHandle(t);
                else { InterlockedExchange(&g_fullScanBusy, 0); free(job); }
                g_scanTurn = (idx + 1) % g_targetCount;
            } else {
                free(job);
            }
            break;
        }
    }
    LeaveCriticalSection(&g_patchCS);
}

// ============================================================================
// [12] 托盘、状态显示与窗口（GUI）
// ============================================================================
static BOOL g_inTray = FALSE;
static void TrayShow(void) { if (Shell_NotifyIconW(NIM_ADD, &g_nid)) g_inTray = TRUE; }
static void TrayHide(void) { if (Shell_NotifyIconW(NIM_DELETE, &g_nid)) g_inTray = FALSE; }
// 从托盘或二次启动唤出主窗口：显示、恢复、置前并移除托盘图标。
static void RevealMainWindow(HWND hwnd) {
    ShowWindow(hwnd, SW_SHOW);
    ShowWindow(hwnd, SW_RESTORE);
    SetForegroundWindow(hwnd);
    TrayHide();
}
// 托盘悬停提示带上当前状态，窗口在托盘时也能看到进展。
static void TrayUpdateTip(const wchar_t *status) {
    wchar_t tip[ARRAYSIZE(g_nid.szTip)];
    _snwprintf(tip, ARRAYSIZE(tip) - 1, L"CN-WoW Patcher " APP_VER L" - %ls", status ? status : L"");
    tip[ARRAYSIZE(tip) - 1] = 0;
    if (wcscmp(tip, g_nid.szTip) == 0) return;
    wcscpy(g_nid.szTip, tip);
    if (g_inTray) Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

static LRESULT WINAPI OnCtlColor(HWND hwnd, HDC hdc, HWND child, int unused) {
    (void)unused;
    int id = GetDlgCtrlID(child);
    SetBkMode(hdc, TRANSPARENT);
    if (id == IDC_STATUS_LBL || id == IDC_TOP_LBL) {
        if (id == IDC_TOP_LBL) SetTextColor(hdc, COL_MUTED);
        else SetTextColor(hdc, COL_TEXT);
        return (LRESULT)g_brBG;
    }
    if (id == IDC_CHAOS) {
        SetTextColor(hdc, COL_TEXT);
        return (LRESULT)g_brBG;
    }
    return DefWindowProcW(hwnd, WM_CTLCOLORBTN, (WPARAM)hdc, (LPARAM)child);
}
static COLORREF g_statusColor = COL_GRAY;
static BOOL g_btnHover = FALSE;
static int g_slidePos = 0;
static BOOL g_slideDragging = FALSE;
static BOOL g_slideAnimating = FALSE;
static int g_slideAnimFrom = 0;
static int g_slideGrabDx = 0;
static ULONGLONG g_slideAnimStart = 0;
static ULONGLONG g_closeAt = 0;
static int g_closeShown = 0;
static BOOL g_closeWait = FALSE;
static BOOL g_runOk = FALSE;
static BOOL g_clientSettled = FALSE;
static HWND g_toast;
static int g_toastX, g_toastStartY, g_toastTargetY;
static ULONGLONG g_toastStartTick;
static const wchar_t *g_toastTitle = L"";
static const wchar_t *g_toastBody = L"";
static ULONGLONG g_breathStart = 0;
static BOOL g_breathLit = FALSE;
static BOOL g_hintShown = FALSE;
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
// 后台轮询线程：每 500ms 执行一次 PatchAll()；补丁窗口、重试间隔等时限
// 由 PatchAll 内部各扫描逻辑自行判断。
static DWORD WINAPI PollThread(LPVOID unused) {
    (void)unused;
    while (g_thrRunning) {
        PatchAll();
        Sleep(500);
    }
    return 0;
}
static const wchar_t *VerifySkipText(int code) {
    if (code == 2) return L"已抓取，重启游戏";
    if (code == 3) return L"非国服";
    if (code == 4) return L"未适配";
    if (code == 5) return L"窗口已过";
    if (code == 6) return L"抓取失败";
    if (code == 7) return L"无法访问（需管理员）";
    if (code == 8) return L"区域未知";
    if (code == 9) return L"对象未出现";
    if (code == 10) return L"对象名不符";
    if (code == 11) return L" bool 对不符";
    if (code == 12) return L"三元组不符";
    if (code == 13) return L"对象读取失败";
    if (code == 14) return L"默认字节未归零";
    if (code == 15) return L" CVar 值未归零";
    return L"未配置";
}
// 单开时显示那一行；多开时按启动时间轮播，每个客户端显示 5 秒并带 pid。
// 记录是否仍对应同一个进程：pid 相同且创建时间一致。抓不到创建时间时保守算存活。
// 只看 pid 会把「旧进程退出、新进程复用同一 pid」误判成多开，使单客户端也显示 PID。
static BOOL LiveRecMatches(const PinRec *r, const DWORD *livePids, int liveN) {
    for (int k = 0; k < liveN; k++) {
        if (livePids[k] != r->pid) continue;
        ULONGLONG st = GetProcStartTime(livePids[k]);
        if (!st || st == r->start) return TRUE;
    }
    return FALSE;
}
static const wchar_t kWaitText[] = L"等待游戏启动…";

static void BuildLatestClientStatus(wchar_t *out, int cap, COLORREF *outColor, BOOL *outSettled) {
    PinRec recs[MAX_PROC];
    int nrec = 0;
    DWORD tPid[MAX_PROC];
    int tVal[MAX_PROC];
    int ntgt = 0;
    EnterCriticalSection(&g_patchCS);
    for (int i = 0; i < g_targetCount && ntgt < MAX_PROC; i++) {
        tPid[ntgt] = g_targets[i].pid;
        tVal[ntgt] = g_targets[i].target;
        ntgt++;
    }
    EnterCriticalSection(&g_pinCS);
    for (int i = 0; i < g_pinN && nrec < MAX_PROC; i++) recs[nrec++] = g_pinPids[i];
    LeaveCriticalSection(&g_pinCS);
    LeaveCriticalSection(&g_patchCS);

    // 只统计仍在运行的客户端，避免已退出进程的旧记录让单人客户端被当成多开。
    DWORD livePids[MAX_PROC];
    int liveN = WowProcs(livePids, MAX_PROC);
    if (liveN == 0) {
        // 游戏进程全部退出：状态回到等待，不再保留上一局的和谐状态。
        g_gameRunning = FALSE;
        wcscpy(out, kWaitText);
        *outColor = COL_GRAY;
        *outSettled = FALSE;
        return;
    }
    int validIdx[MAX_PROC];
    int valid = 0;
    for (int i = 0; i < nrec; i++) {
        if (recs[i].kind < 0 || valid >= MAX_PROC) continue;
        if (!LiveRecMatches(&recs[i], livePids, liveN)) continue;
        // 同一进程只算一次：万一有重复记录，不能让单客户端被当成多开。
        BOOL dup = FALSE;
        for (int k = 0; k < valid; k++) {
            if (recs[validIdx[k]].pid == recs[i].pid && recs[validIdx[k]].start == recs[i].start) { dup = TRUE; break; }
        }
        if (!dup) validIdx[valid++] = i;
    }
    if (valid == 0) {
        wcscpy(out, L"游戏运行中");
        *outColor = COL_GRAY;
        *outSettled = FALSE;
        return;
    }
    // 新的在前，多开时按这个顺序轮播
    for (int a = 1; a < valid; a++) {
        int key = validIdx[a];
        int b = a - 1;
        while (b >= 0 && recs[validIdx[b]].start < recs[key].start) {
            validIdx[b + 1] = validIdx[b];
            b--;
        }
        validIdx[b + 1] = key;
    }
    BOOL multi = valid > 1;
    static int cycleIdx = 0;
    static ULONGLONG cycleAt = 0;
    static ULONGLONG lastSig = 0;
    static int lastValid = 0;
    ULONGLONG nowTick = GetTickCount64();
    // 有客户端加入或退出时立刻重置轮播，新 PID 立即进入，退出后只轮剩下的。
    ULONGLONG sig = 1469598103934665603ULL;
    for (int i = 0; i < valid; i++) {
        sig ^= (ULONGLONG)recs[validIdx[i]].pid;
        sig *= 1099511628211ULL;
        sig ^= recs[validIdx[i]].start;
        sig *= 1099511628211ULL;
    }
    if (sig != lastSig || valid != lastValid) {
        lastSig = sig;
        lastValid = valid;
        cycleIdx = 0;
        cycleAt = nowTick;
    }
    if (!multi) {
        cycleIdx = 0;
        cycleAt = 0;
    } else if (nowTick - cycleAt >= 5000) {
        cycleAt = nowTick;
        cycleIdx++;
    }
    cycleIdx %= valid;
    PinRec *r = &recs[validIdx[multi ? cycleIdx : 0]];
    const ClientMeta *cm = MetaForKind((ClientKind)r->kind);
    const wchar_t *label = cm ? cm->label : L"客户端";
    wchar_t who[96];
    if (multi) swprintf(who, 96, L"%ls（PID %lu）", label, (unsigned long)r->pid);
    else { wcsncpy(who, label, 95); who[95] = 0; }

    wchar_t loc[40] = L"";
    int applicable = 0, ok = 0, bad = 0, unread = 0, pending = 0;
    if (r->kind == CK_RETAIL && r->vLocale != 4) {
        applicable++;
        if (r->vLocale == 1) {
            ok++;
            int tv = -1;
            for (int k = 0; k < ntgt; k++) if (tPid[k] == r->pid) { tv = tVal[k]; break; }
            if (tv >= 0) swprintf(loc, 40, L"界面√ %d.0", tv + 1);
            else wcscpy(loc, L"界面√");
        } else if (r->vLocale == 2 || r->vLocale == 5) { bad++; wcscpy(loc, L"界面×"); }
        else if (r->vLocale == 3) { unread++; wcscpy(loc, L"界面×"); }
        else { pending++; wcscpy(loc, L"界面…"); }
    }

    wchar_t anti[64] = L"";
    if (r->antiState == 0) {
        applicable += 2;
        pending += 2;
        wcscpy(anti, L"反和谐…");
    } else if (r->antiState == 2) {
        wcscpy(anti, L"非国服");
    } else if (r->antiState == 3) {
        applicable += 2;
        bad += 2;
        swprintf(anti, 64, L"反和谐%ls", VerifySkipText(r->antiCode));
    } else {
        applicable += 2;
        int v[2] = { r->vDefault, r->vCvar };
        for (int k = 0; k < 2; k++) {
            if (v[k] == 1) ok++;
            else if (v[k] == 2) bad++;
            else if (v[k] == 3) unread++;
            else pending++;
        }
        int a = v[0], b = v[1];
        if (a == 1 && b == 1) wcscpy(anti, L"反和谐√");
        else if ((a && b) || a == 2 || b == 2 || a == 3 || b == 3) wcscpy(anti, L"反和谐×");
        if (!anti[0]) wcscpy(anti, L"反和谐…");
    }

    wchar_t violence[40] = L"";
    if (r->antiState == 1) {
        if (r->vViolence == 1) { applicable++; ok++; wcscpy(violence, L"暴力√（退出后失效）"); }
        else if (r->vViolence == 2) { applicable++; bad++; wcscpy(violence, L"暴力×"); }
        else if (r->vViolence == 3) { applicable++; unread++; wcscpy(violence, L"暴力×"); }
        else if (r->vViolence == 0) { applicable++; pending++; wcscpy(violence, L"暴力…"); }
    }

    wchar_t line[256];
    wcsncpy(line, who, 255); line[255] = 0;
    if (loc[0]) { wcscat(line, L" · "); wcscat(line, loc); }
    if (anti[0]) { wcscat(line, L" · "); wcscat(line, anti); }
    if (violence[0]) { wcscat(line, L"\n"); wcscat(line, violence); }
    wcsncpy(out, line, cap - 1); out[cap - 1] = 0;

    if (applicable == 0) *outColor = COL_GRAY;
    else if (pending > 0) *outColor = COL_GRAY;
    else if (ok == applicable) *outColor = COL_GREEN;
    else if (ok > 0 || bad > 0) *outColor = COL_ORANGE;
    else *outColor = COL_GRAY;
    *outSettled = (pending == 0 && bad == 0 && unread == 0);
}
static void UpdateUI(void) {
    if (!g_hwnd) return;
    static BOOL prevGameRunning = FALSE;
    // 新一局游戏开始：上一局留下的自动退出倒计时作废，等本局验证通过后重新计时。
    if (g_gameRunning && !prevGameRunning && g_exitAt) {
        g_exitAt = 0;
        KillTimer(g_hwnd, TIMER_EXIT);
    }
    prevGameRunning = g_gameRunning;
    wchar_t statusBuf[256];
    if (g_gameRunning) {
        COLORREF dot = COL_GRAY;
        BOOL settled = FALSE;
        BuildLatestClientStatus(statusBuf, 256, &dot, &settled);
        if (settled) g_runOk = TRUE;
        g_clientSettled = settled;
        SetTextIfChanged(g_lblStatus, statusBuf);
        SetDot(g_dotStatus, &g_statusColor, dot);
    } else {
        g_clientSettled = FALSE;
        wcscpy(statusBuf, kWaitText);
        SetTextIfChanged(g_lblStatus, statusBuf);
        SetDot(g_dotStatus, &g_statusColor, COL_GRAY);
    }
    TrayUpdateTip(statusBuf);
    if (g_closeWait && g_runOk && (!g_gameRunning || g_clientSettled)) {
        g_closeWait = FALSE;
        g_closeAt = GetTickCount64() + (ULONGLONG)CLOSE_SECONDS * 1000;
        g_closeShown = CLOSE_SECONDS;
        SetTimer(g_hwnd, TIMER_CLOSE, 200, NULL);
        InvalidateRect(g_btnStart, NULL, FALSE);
    }
    // 自动退出：从本局“游戏功能已验证”开始计时，给多开留固定窗口；到点直接退出。
    if (g_exitAfterGame && g_gameRunning && g_clientSettled && !g_exitAt) {
        g_exitAt = GetTickCount64() + (ULONGLONG)EXIT_AFTER_GAME_SECS * 1000;
        SetTimer(g_hwnd, TIMER_EXIT, 1000, NULL);
        PinLog("auto exit scheduled %ds after game ok", EXIT_AFTER_GAME_SECS);
    }
}

static void OpenLogWindow(void);
// 追加一个按键并维护序列前缀；凑满目标序列返回 TRUE（ci = 不区分大小写）。
static BOOL FeedKey(wchar_t *buf, int *len, const wchar_t *want, wchar_t ch, BOOL ci) {
    int n = (int)wcslen(want);
    buf[(*len)++] = ch;
    if (*len > n) { memmove(buf, buf + 1, (size_t)n * sizeof(wchar_t)); *len = n; }
    int match = ci ? _wcsnicmp(buf, want, *len) : wcsncmp(buf, want, *len);
    if (match != 0) *len = 0;
    if (*len == n && (ci ? _wcsicmp(buf, want) : wcscmp(buf, want)) == 0) { *len = 0; return TRUE; }
    return FALSE;
}
static void HandleKey(const wchar_t *k) {
    if (g_logOpen) return;
    static const wchar_t *KEY_WANT = L"uuddlrlrba";
    static const wchar_t *WORD_WANT = L"whosyourdaddy";
    BOOL isDir = (_wcsicmp(k, L"up") == 0 || _wcsicmp(k, L"down") == 0 ||
                  _wcsicmp(k, L"left") == 0 || _wcsicmp(k, L"right") == 0);
    if (isDir) {
        BOOL ok = FeedKey(g_keyBuf, &g_keyBufLen, KEY_WANT, k[0], FALSE);
        g_wordBufLen = 0;
        if (ok) OpenLogWindow();
        return;
    }
    if (k[0] == L'b' || k[0] == L'a') {
        if (FeedKey(g_keyBuf, &g_keyBufLen, KEY_WANT, k[0], FALSE)) {
            g_wordBufLen = 0;
            OpenLogWindow();
            return;
        }
    } else {
        g_keyBufLen = 0;
    }
    if (FeedKey(g_wordBuf, &g_wordBufLen, WORD_WANT, k[0], TRUE)) {
        g_keyBufLen = 0;
        OpenLogWindow();
    }
}

static HWND g_logEdit, g_logCopy;
static wchar_t *BuildLogText(void) {
    wchar_t *all = malloc(ARRAYSIZE(g_logBuf) * (ARRAYSIZE(g_logBuf[0]) + 2) * sizeof(*all));
    EnterCriticalSection(&g_logCS);
    g_logPending = FALSE;
    if (all) {
        wchar_t *dst = all;
        for (int i = 0; i < g_logCount; i++) {
            const wchar_t *src = g_logBuf[(g_logStart + i) % ARRAYSIZE(g_logBuf)];
            size_t len = wcslen(src);
            wmemcpy(dst, src, len);
            dst += len;
            *dst++ = L'\r';
            *dst++ = L'\n';
        }
        *dst = 0;
    }
    LeaveCriticalSection(&g_logCS);
    return all;
}
// 深色标题栏 + 圆角（Win10 1809+ 的 DWMWA_USE_IMMERSIVE_DARK_MODE）。
static void EnableDarkMode(void) {
    HMODULE ux = LoadLibraryW(L"uxtheme.dll");
    if (!ux) return;
    typedef int (WINAPI *SPAM)(int);
    SPAM sp = (SPAM)(void*)GetProcAddress(ux, MAKEINTRESOURCEA(135));
    if (sp) sp(2);  // ForceDark：强制深色模式
}
static void SetDarkTitle(HWND hwnd) {
    HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    if (!dwm) return;
    HRESULT (WINAPI *dwa)(HWND, DWORD, const void*, DWORD) =
        (HRESULT(WINAPI*)(HWND,DWORD,const void*,DWORD))(void*)GetProcAddress(dwm, "DwmSetWindowAttribute");
    if (dwa) {
        int dark = 1;
        if (FAILED(dwa(hwnd, 20, &dark, sizeof(dark))))
            dwa(hwnd, 19, &dark, sizeof(dark));  // 旧版 Win10
        int corner = 2;  // DWMWCP_ROUND：圆角
        dwa(hwnd, 33, &corner, sizeof(corner));
    }
    FreeLibrary(dwm);
}
static void LayoutLogWindow(HWND hwnd) {
    RECT cr;
    GetClientRect(hwnd, &cr);
    int margin = Dpi(8), bh = Dpi(32);
    int editH = cr.bottom - bh - margin * 2;
    if (editH < Dpi(40)) editH = cr.bottom;  // 极矮窗口别把 EDIT 挤没
    if (g_logEdit) MoveWindow(g_logEdit, 0, 0, cr.right, editH, TRUE);
    if (g_logCopy) {
        int bw = Dpi(158);
        int bx = cr.right - bw - margin;
        if (bx < 0) bx = 0;
        MoveWindow(g_logCopy, bx, editH + margin, bw, bh, TRUE);
    }
}
static void OpenLogWindow(void) {
    if (g_logOpen) return;
    g_hwndLog = CreateWindowExW(0, L"CNWoWPatcherLog", L"CN-WoW Patcher · Log",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MAXIMIZEBOX | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, Dpi(675), Dpi(525), NULL, NULL, GetModuleHandleW(NULL), NULL);
    if (!g_hwndLog) return;
    SetDarkTitle(g_hwndLog);
    RECT cr; GetClientRect(g_hwndLog, &cr);
    g_logEdit = CreateWindowExW(0, L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_READONLY | WS_VSCROLL,
        0, 0, cr.right, cr.bottom, g_hwndLog, NULL, GetModuleHandleW(NULL), NULL);
    if (!g_logEdit) {
        DestroyWindow(g_hwndLog);
        return;
    }
    SendMessageW(g_logEdit, WM_SETFONT, (WPARAM)g_fontMono, TRUE);
    g_logCopy = CreateWindowExW(0, L"BUTTON", L"复制诊断信息",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 0, 0, 0, 0, g_hwndLog,
        (HMENU)(INT_PTR)IDC_LOG_COPY, GetModuleHandleW(NULL), NULL);
    if (g_logCopy) SendMessageW(g_logCopy, WM_SETFONT, (WPARAM)g_fontUI, TRUE);
    {
        HMODULE ux = GetModuleHandleW(L"uxtheme.dll");
        if (ux) {
            typedef BOOL (WINAPI *ADMW)(HWND, BOOL);
            ADMW ad = (ADMW)(void*)GetProcAddress(ux, MAKEINTRESOURCEA(133));
            if (ad) ad(g_logEdit, TRUE);
            typedef HRESULT (WINAPI *SWT)(HWND, LPCWSTR, LPCWSTR);
            SWT swt = (SWT)(void*)GetProcAddress(ux, "SetWindowTheme");
            if (swt) swt(g_logEdit, L"DarkMode_Explorer", NULL);
        }
    }
    LayoutLogWindow(g_hwndLog);

    RECT r; GetWindowRect(g_hwnd, &r);
    SetWindowPos(g_hwndLog, NULL, r.right + 8, r.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    ShowWindow(g_hwndLog, SW_SHOW);
    EnterCriticalSection(&g_logCS);
    g_logOpen = TRUE;
    LeaveCriticalSection(&g_logCS);
    LogMsg(L"秘籍生效！Log 模式开启");
}

static void RefreshLog(void) {
    wchar_t *all = BuildLogText();
    if (all) { SetWindowTextW(g_logEdit, all); free(all); }
    int end = GetWindowTextLengthW(g_logEdit);
    SendMessageW(g_logEdit, EM_SETSEL, end, end);
    SendMessageW(g_logEdit, EM_SCROLLCARET, 0, 0);
}

static void ShowChaosMenu(void);
static void ShowFeedbackMenu(void);
static void SlideHandleRect(HWND h, RECT *handle) {
    RECT rc;
    GetClientRect(h, &rc);
    int margin = Dpi(SLIDE_MARGIN);
    int hw = Dpi(SLIDE_HANDLE_W), hh = Dpi(SLIDE_HANDLE_H);
    int span = rc.right - margin - margin - hw;
    if (span < 1) span = 1;
    int x = margin + (int)((long long)g_slidePos * span / SLIDE_MAX);
    handle->left = x;
    handle->right = x + hw;
    handle->top = (rc.bottom - hh) / 2;
    handle->bottom = handle->top + hh;
}
static void SlideTick(void) {
    if (!g_slideAnimating) return;
    int elapsed = (int)(GetTickCount64() - g_slideAnimStart);
    if (elapsed >= 220) {
        g_slidePos = 0;
        g_slideAnimating = FALSE;
        KillTimer(g_hwnd, TIMER_SLIDE);
    } else {
        double u = 1.0 - (double)elapsed / 220.0;
        g_slidePos = (int)(g_slideAnimFrom * u * u * u);
    }
    if (g_btnStart) InvalidateRect(g_btnStart, NULL, FALSE);
}
static COLORREF BlendColor(COLORREF bg, COLORREF fg, double t) {
    int r = (int)(GetRValue(bg) + (GetRValue(fg) - GetRValue(bg)) * t + 0.5);
    int g = (int)(GetGValue(bg) + (GetGValue(fg) - GetGValue(bg)) * t + 0.5);
    int b = (int)(GetBValue(bg) + (GetBValue(fg) - GetBValue(bg)) * t + 0.5);
    return RGB(r, g, b);
}
static void ShowChaosTip(void);
static void HideChaosTip(void);
static void ShowHintTip(void);
static void HideHintTip(void);

static LRESULT CALLBACK FwdProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    WNDPROC old = (WNDPROC)GetPropW(h, L"OLDPROC");
    if (h == g_chkChaos && (m == WM_RBUTTONUP || m == WM_CONTEXTMENU)) {
        ShowChaosMenu();
        return 0;
    }
    if (h == g_lblHint) {
        if (m == WM_LBUTTONUP) {
            HideHintTip();
            ShowFeedbackMenu();
            return 0;
        }
        if (m == WM_MOUSEMOVE) {
            TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, h, 0 };
            TrackMouseEvent(&tme);
            ShowHintTip();
        } else if (m == WM_MOUSELEAVE) {
            HideHintTip();
        }
    }
    if (h == g_chkChaos) {
        if (m == WM_MOUSEMOVE) {
            TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, h, 0 };
            TrackMouseEvent(&tme);
            ShowChaosTip();
        } else if (m == WM_MOUSELEAVE) {
            HideChaosTip();
        }
    }
    if (h == g_btnStart) {
        int mx = (short)LOWORD(l), my = (short)HIWORD(l);
        if (m == WM_LBUTTONDOWN) {
            RECT handle;
            SlideHandleRect(h, &handle);
            InflateRect(&handle, Dpi(4), Dpi(4));
            POINT pt = { mx, my };
            if (PtInRect(&handle, pt)) {
                if (g_slideAnimating) {
                    g_slideAnimating = FALSE;
                    KillTimer(g_hwnd, TIMER_SLIDE);
                }
                g_closeAt = 0;
                g_closeWait = FALSE;
                KillTimer(g_hwnd, TIMER_CLOSE);
                SlideHandleRect(h, &handle);
                g_slideGrabDx = mx - handle.left;
                g_slideDragging = TRUE;
                SetCapture(h);
                return 0;
            }
        } else if (m == WM_MOUSEMOVE) {
            if (!g_btnHover) {
                g_btnHover = TRUE;
                TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, h, 0 };
                TrackMouseEvent(&tme);
                InvalidateRect(h, NULL, FALSE);
            }
            if (g_slideDragging) {
                RECT rc;
                GetClientRect(h, &rc);
                int span = rc.right - 2 * Dpi(SLIDE_MARGIN) - Dpi(SLIDE_HANDLE_W);
                if (span < 1) span = 1;
                int pos = (mx - g_slideGrabDx - Dpi(SLIDE_MARGIN)) * SLIDE_MAX / span;
                if (pos < 0) pos = 0;
                if (pos > SLIDE_MAX) pos = SLIDE_MAX;
                g_slidePos = pos;
                InvalidateRect(h, NULL, FALSE);
                return 0;
            }
        } else if (m == WM_LBUTTONUP) {
            if (g_slideDragging) {
                g_slideDragging = FALSE;
                if (GetCapture() == h) ReleaseCapture();
                if (g_slidePos >= SLIDE_EXIT) {
                    g_slidePos = SLIDE_MAX;
                    if (g_runOk && (!g_gameRunning || g_clientSettled)) {
                        g_closeAt = GetTickCount64() + (ULONGLONG)CLOSE_SECONDS * 1000;
                        g_closeShown = CLOSE_SECONDS;
                        SetTimer(g_hwnd, TIMER_CLOSE, 200, NULL);
                    } else {
                        g_closeWait = TRUE;
                    }
                    InvalidateRect(h, NULL, FALSE);
                    return 0;
                }
                g_slideAnimFrom = g_slidePos;
                g_slideAnimStart = GetTickCount64();
                g_slideAnimating = TRUE;
                SetTimer(g_hwnd, TIMER_SLIDE, 15, NULL);
                return 0;
            }
        } else if (m == WM_CAPTURECHANGED) {
            if (g_slideDragging) {
                g_slideDragging = FALSE;
                if (g_slidePos > 0) {
                    g_slideAnimFrom = g_slidePos;
                    g_slideAnimStart = GetTickCount64();
                    g_slideAnimating = TRUE;
                    SetTimer(g_hwnd, TIMER_SLIDE, 15, NULL);
                }
            }
        } else if (m == WM_MOUSELEAVE) {
            if (g_btnHover) {
                g_btnHover = FALSE;
                InvalidateRect(h, NULL, FALSE);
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

static const wchar_t kOpenBnetText[] = L"▶  打开战网";
static const wchar_t kChaosText[] = L"混乱模式";
static const wchar_t kChaosTipOn[] = L"仅正式服";
static const wchar_t kChaosTipOff[] = L"已关闭 · 仅正式服";
static const wchar_t kChaosTipMenu[] = L"右键选版本";
static const wchar_t kHintTip[] = L"设置/反馈";
static const wchar_t kWotlkWarn[] = L"3.0 界面存在已知问题";

static BOOL ChaosWarn(void) {
    return ChaosChecked() && g_chaosFixed == 3;
}

// 关闭状态下按初始状态显示「混乱模式」，不把上次固定选择的资料片带出来。
static void ChaosName(wchar_t *out, int cap) {
    if (ChaosChecked() && g_chaosFixed >= 1 && g_chaosFixed <= EXPANSION_COUNT)
        swprintf(out, cap, L"%ls（%d.0）", kExpansionNames[g_chaosFixed - 1], g_chaosFixed);
    else
        wcscpy(out, kChaosText);
}

static void RoundWindowCorners(HWND hwnd) {
    HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    if (!dwm) return;
    HRESULT (WINAPI *setCorner)(HWND, DWORD, LPCVOID, DWORD) =
        (HRESULT (WINAPI *)(HWND, DWORD, LPCVOID, DWORD))(void*)GetProcAddress(dwm, "DwmSetWindowAttribute");
    DWORD corner = 2;  // DWMWCP_ROUND
    if (setCorner) setCorner(hwnd, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner, sizeof(corner));
    FreeLibrary(dwm);
}

static LRESULT CALLBACK ChaosTipProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    (void)wp; (void)lp;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        FillRect(hdc, &rc, g_brPanel);
        HBRUSH border = CreateSolidBrush(RGB(0x3A, 0x3E, 0x48));
        FrameRect(hdc, &rc, border);
        DeleteObject(border);
        SetBkMode(hdc, TRANSPARENT);
        HGDIOBJ old = SelectObject(hdc, g_fontSmall);
        wchar_t name[32];
        ChaosName(name, 32);
        const wchar_t *state = ChaosChecked() ? kChaosTipOn : kChaosTipOff;
        const wchar_t *line2 = ChaosWarn() ? kWotlkWarn : kChaosTipMenu;
        SIZE a, c;
        GetTextExtentPoint32W(hdc, name, (int)wcslen(name), &a);
        GetTextExtentPoint32W(hdc, line2, (int)wcslen(line2), &c);
        int x = Dpi(12);
        int total = a.cy + Dpi(4) + c.cy;
        int y = (rc.bottom - total) / 2;
        SetTextColor(hdc, COL_TEXT);
        TextOutW(hdc, x, y, name, (int)wcslen(name));
        SetTextColor(hdc, COL_MUTED);
        TextOutW(hdc, x + a.cx + Dpi(8), y, state, (int)wcslen(state));
        SetTextColor(hdc, ChaosWarn() ? COL_ORANGE : COL_MUTED);
        TextOutW(hdc, x, y + a.cy + Dpi(4), line2, (int)wcslen(line2));
        SelectObject(hdc, old);
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_ERASEBKGND) return 1;
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void LayoutChaosTip(void) {
    if (!g_tipChaos) return;
    HDC hdc = GetDC(g_tipChaos);
    HGDIOBJ old = SelectObject(hdc, g_fontSmall);
    wchar_t name[32];
    ChaosName(name, 32);
    const wchar_t *state = ChaosChecked() ? kChaosTipOn : kChaosTipOff;
    const wchar_t *line2 = ChaosWarn() ? kWotlkWarn : kChaosTipMenu;
    SIZE a, b, c;
    GetTextExtentPoint32W(hdc, name, (int)wcslen(name), &a);
    GetTextExtentPoint32W(hdc, state, (int)wcslen(state), &b);
    GetTextExtentPoint32W(hdc, line2, (int)wcslen(line2), &c);
    SelectObject(hdc, old);
    ReleaseDC(g_tipChaos, hdc);
    int w1 = a.cx + Dpi(8) + b.cx;
    int w = Dpi(12) * 2 + (w1 > c.cx ? w1 : c.cx);
    int h = a.cy + Dpi(4) + c.cy + Dpi(12);
    SetWindowPos(g_tipChaos, NULL, 0, 0, w, h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

static void ShowChaosTip(void) {
    if (!g_tipChaos || !g_chkChaos) return;
    RECT r;
    if (!GetWindowRect(g_chkChaos, &r)) return;
    RECT tr;
    GetWindowRect(g_tipChaos, &tr);
    int w = tr.right - tr.left;
    int h = tr.bottom - tr.top;
    int x = (r.left + r.right - w) / 2;
    int y = r.top - h - Dpi(6);
    MONITORINFO mi = { 0 };
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTONEAREST), &mi)) {
        if (x < mi.rcWork.left) x = mi.rcWork.left;
        if (x + w > mi.rcWork.right) x = mi.rcWork.right - w;
        if (y < mi.rcWork.top) y = r.bottom + Dpi(6);
    }
    SetWindowPos(g_tipChaos, HWND_TOPMOST, x, y, 0, 0,
        SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

static void HideChaosTip(void) {
    if (g_tipChaos && IsWindowVisible(g_tipChaos)) ShowWindow(g_tipChaos, SW_HIDE);
}

static LRESULT CALLBACK HintTipProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    (void)wp; (void)lp;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        FillRect(hdc, &rc, g_brPanel);
        HBRUSH border = CreateSolidBrush(RGB(0x3A, 0x3E, 0x48));
        FrameRect(hdc, &rc, border);
        DeleteObject(border);
        SetBkMode(hdc, TRANSPARENT);
        HGDIOBJ old = SelectObject(hdc, g_fontSmall);
        SIZE a;
        GetTextExtentPoint32W(hdc, kHintTip, (int)wcslen(kHintTip), &a);
        SetTextColor(hdc, COL_TEXT);
        TextOutW(hdc, Dpi(12), (rc.bottom - a.cy) / 2, kHintTip, (int)wcslen(kHintTip));
        SelectObject(hdc, old);
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_ERASEBKGND) return 1;
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void LayoutHintTip(void) {
    if (!g_tipHint) return;
    HDC hdc = GetDC(g_tipHint);
    HGDIOBJ old = SelectObject(hdc, g_fontSmall);
    SIZE a;
    GetTextExtentPoint32W(hdc, kHintTip, (int)wcslen(kHintTip), &a);
    SelectObject(hdc, old);
    ReleaseDC(g_tipHint, hdc);
    int w = Dpi(12) * 2 + a.cx;
    int h = a.cy + Dpi(12);
    SetWindowPos(g_tipHint, NULL, 0, 0, w, h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

static void ShowHintTip(void) {
    if (!g_tipHint || !g_lblHint) return;
    RECT r;
    if (!GetWindowRect(g_lblHint, &r)) return;
    RECT tr;
    GetWindowRect(g_tipHint, &tr);
    int w = tr.right - tr.left;
    int h = tr.bottom - tr.top;
    // 提示中心对准图标中心（图标贴控件左缘，宽度为 Dpi(20)）。
    int x = r.left + Dpi(10) - w / 2;
    int y = r.top - h - Dpi(6);
    MONITORINFO mi = { 0 };
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTONEAREST), &mi)) {
        if (x < mi.rcWork.left) x = mi.rcWork.left;
        if (x + w > mi.rcWork.right) x = mi.rcWork.right - w;
        if (y < mi.rcWork.top) y = r.bottom + Dpi(6);
    }
    SetWindowPos(g_tipHint, HWND_TOPMOST, x, y, 0, 0,
        SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

static void HideHintTip(void) {
    if (g_tipHint && IsWindowVisible(g_tipHint)) ShowWindow(g_tipHint, SW_HIDE);
}

static void UpdateChaosLabel(void) {
    if (g_tipChaos) {
        LayoutChaosTip();
        InvalidateRect(g_tipChaos, NULL, TRUE);
    }
    InvalidateRect(g_chkChaos, NULL, FALSE);
}
static void ApplyChaosSelection(int id) {
    if (id == IDM_CHAOS_RANDOM) {
        g_chaosFixed = 0;
    } else if (id > IDM_CHAOS_RANDOM && id <= IDM_CHAOS_RANDOM + EXPANSION_COUNT) {
        g_chaosFixed = id - IDM_CHAOS_RANDOM;
    } else {
        return;
    }
    g_chaosOn = TRUE;
    UpdateChaosLabel();
    RecordMode();
}
// 在鼠标位置弹出菜单并由本函数负责销毁；flags 带 TPM_RETURNCMD 时返回所选命令。
static int PopupMenuAtCursor(HMENU menu, HWND owner, UINT flags) {
    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(owner);
    int cmd = TrackPopupMenu(menu, flags, pt.x, pt.y, 0, owner, NULL);
    DestroyMenu(menu);
    return cmd;
}
static void ShowChaosMenu(void) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    UINT flags = MF_STRING | (g_chaosFixed == 0 ? MF_CHECKED : 0);
    AppendMenuW(menu, flags, IDM_CHAOS_RANDOM, L"混乱模式（随机）");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    for (int n = 1; n <= EXPANSION_COUNT; n++) {
        wchar_t label[64];
        swprintf(label, 64, L"%ls（%d.0）", kExpansionNames[n - 1], n);
        UINT f = MF_STRING | (g_chaosFixed == n ? MF_CHECKED : 0);
        AppendMenuW(menu, f, IDM_CHAOS_RANDOM + n, label);
    }
    PopupMenuAtCursor(menu, g_hwnd, TPM_RIGHTBUTTON);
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
static BOOL BattleNetProtocolRegistered(void) {
    HKEY k = NULL;
    if (RegOpenKeyExW(HKEY_CLASSES_ROOT, L"battlenet\\shell\\open\\command", 0, KEY_READ, &k) != ERROR_SUCCESS)
        return FALSE;
    RegCloseKey(k);
    return TRUE;
}
// 打开战网启动器；游戏始终从战网启动。
// 找不到 exe 或启动失败时退回安装器注册的 battlenet:// 协议，不再弹提示卡。
static void OpenBattleNet(void) {
    wchar_t bn[1024];
    if (FindBattleNetPath(bn, 1024) &&
        (INT_PTR)ShellExecuteW(g_hwnd, L"open", bn, NULL, NULL, SW_SHOWNORMAL) > 32) {
        LogMsg(L"已打开战网");
        return;
    }
    if (BattleNetProtocolRegistered() &&
        (INT_PTR)ShellExecuteW(g_hwnd, L"open", L"battlenet://", NULL, NULL, SW_SHOWNORMAL) > 32) {
        LogMsg(L"已通过 battlenet:// 打开战网");
        return;
    }
    LogMsg(L"未找到战网，请从开始菜单手动启动");
}

// ---- 右下角通知卡（所有提示统一走这里） ----
static void ToastHide(void) {
    if (!g_toast) return;
    KillTimer(g_toast, TIMER_TOAST_SLIDE);
    KillTimer(g_toast, TIMER_TOAST_HIDE);
    ShowWindow(g_toast, SW_HIDE);
}

static LRESULT CALLBACK ToastProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(h, &ps);
        RECT rc; GetClientRect(h, &rc);
        HDC mem = CreateCompatibleDC(hdc);
        HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
        HGDIOBJ oldBmp = SelectObject(mem, bmp);
        HBRUSH bg = CreateSolidBrush(COL_PANEL);
        FillRect(mem, &rc, bg);
        DeleteObject(bg);
        HPEN border = CreatePen(PS_SOLID, 1, RGB(0x33, 0x37, 0x40));
        HGDIOBJ oldPen = SelectObject(mem, border);
        HGDIOBJ oldBrush = SelectObject(mem, GetStockObject(NULL_BRUSH));
        RoundRect(mem, 0, 0, rc.right, rc.bottom, Dpi(12), Dpi(12));
        SetBkMode(mem, TRANSPARENT);
        HBRUSH badge = CreateSolidBrush(COL_ORANGE);
        SelectObject(mem, badge);
        SelectObject(mem, GetStockObject(NULL_PEN));
        Ellipse(mem, Dpi(22), Dpi(20), Dpi(48), Dpi(46));
        SelectObject(mem, g_fontTitle);
        SetTextColor(mem, COL_BG);
        RECT ir = { Dpi(22), Dpi(20), Dpi(48), Dpi(46) };
        DrawTextW(mem, L"!", -1, &ir, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SetTextColor(mem, COL_MUTED);
        RECT xr = { rc.right - Dpi(38), Dpi(6), rc.right - Dpi(10), Dpi(34) };
        DrawTextW(mem, L"×", -1, &xr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SetTextColor(mem, COL_TEXT);
        RECT tr = { Dpi(60), Dpi(12), rc.right - Dpi(44), Dpi(40) };
        DrawTextW(mem, g_toastTitle, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        SelectObject(mem, g_fontSmall);
        SetTextColor(mem, COL_MUTED);
        RECT br = { Dpi(60), Dpi(44), rc.right - Dpi(18), Dpi(96) };
        DrawTextW(mem, g_toastBody, -1, &br, DT_LEFT | DT_TOP | DT_WORDBREAK);
        SelectObject(mem, oldBrush);
        SelectObject(mem, oldPen);
        DeleteObject(border);
        DeleteObject(badge);
        BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, oldBmp);
        DeleteObject(bmp);
        DeleteDC(mem);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_LBUTTONUP:
        ToastHide();
        return 0;
    case WM_TIMER:
        if (w == TIMER_TOAST_SLIDE) {
            int elapsed = (int)(GetTickCount64() - g_toastStartTick);
            if (elapsed >= 200) {
                KillTimer(h, TIMER_TOAST_SLIDE);
                SetWindowPos(h, NULL, g_toastX, g_toastTargetY, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            } else {
                double u = (double)elapsed / 200.0;
                int y = g_toastTargetY + (int)((g_toastStartY - g_toastTargetY) * (1.0 - u) * (1.0 - u));
                SetWindowPos(h, NULL, g_toastX, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            }
            return 0;
        }
        if (w == TIMER_TOAST_HIDE) {
            ToastHide();
            return 0;
        }
        break;
    }
    return DefWindowProcW(h, m, w, l);
}

static void ShowToastId(int id) {
    switch (id) {
    case TOAST_INI_WARN:
        g_toastTitle = L"无法保存 ini 配置";
        g_toastBody = L"无法写入配置（%LOCALAPPDATA%\\CN-WoW Patcher）。本次仍会生效，下次启动会重新识别。";
        break;
    case TOAST_OFFSETS_CAPTURED:
        g_toastTitle = L"已抓取客户端偏移";
        g_toastBody = L"请正常退出游戏，再次进入即可生效。";
        break;
    case TOAST_CLIENT_UPDATED:
        g_toastTitle = L"客户端版本已变化";
        g_toastBody = L"已重新抓取偏移，请正常退出游戏，再次进入即可生效。";
        break;
    case TOAST_QQ_FAILED:
        g_toastTitle = L"复制失败";
        g_toastBody = L"请在 QQ 中手动搜索群号 339651215。";
        break;
    case TOAST_QQ_COPIED:
        g_toastTitle = L"QQ 群";
        g_toastBody = L"群号已复制：339651215。请在 QQ 中搜索加群。";
        break;
    case TOAST_ADMIN_REQUIRED:
        g_toastTitle = L"需要管理员权限";
        g_toastBody = L"请完全退出游戏和本程序，再右键本程序选择「以管理员身份运行」；游戏和战网若已提权，本程序也必须提权。";
        break;
    case TOAST_INJECT_HINT:
        g_toastTitle = L"建议开启注入模式";
        g_toastBody = L"默认值未抢到启动窗口。请到设置（齿轮）开启「注入模式」，下次启动游戏生效。注入可能需给杀软加白名单。";
        break;
    case TOAST_INJECT_ON:
        g_toastTitle = L"已开启注入模式";
        g_toastBody = L"下次启动游戏生效。注入可能需给杀软加白名单。";
        break;
    case TOAST_INJECT_OFF:
        g_toastTitle = L"已关闭注入模式";
        g_toastBody = L"下次启动游戏生效。";
        break;
    case TOAST_EXIT_ON:
        g_toastTitle = L"已开启自动退出";
        g_toastBody = L"游戏正常运行 2 分钟后本程序自动退出，退出后暴力档位不再维持。多开时请谨慎开启。";
        break;
    case TOAST_EXIT_OFF:
        g_toastTitle = L"已关闭自动退出";
        g_toastBody = L"本程序会继续在后台运行。";
        break;
    case TOAST_SETTINGS_WARN:
        g_toastTitle = L"无法保存设置";
        g_toastBody = L"无法写入配置（%LOCALAPPDATA%\\CN-WoW Patcher）。本次仍会生效，下次启动不会保留。";
        break;
    case TOAST_INI_UNWRITABLE:
        g_toastTitle = L"配置文件不可写";
        g_toastBody = L"无法创建或写入配置（%LOCALAPPDATA%\\CN-WoW Patcher）。请检查权限或杀软拦截，否则抓到的偏移无法保存。";
        break;
    case TOAST_INI_UNREADABLE:
        g_toastTitle = L"无法读取配置";
        g_toastBody = L"本次不会保存任何更改。请解除文件占用或恢复权限后，从托盘菜单彻底退出并重新启动本程序。";
        break;
    }
    if (!g_toast) {
        g_toast = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
                                  L"CNWoWToast", L"", WS_POPUP,
                                  0, 0, Dpi(TOAST_W), Dpi(TOAST_H), NULL, NULL, GetModuleHandleW(NULL), NULL);
        if (!g_toast) return;
        HRGN rgn = CreateRoundRectRgn(0, 0, Dpi(TOAST_W) + 1, Dpi(TOAST_H) + 1, Dpi(12), Dpi(12));
        if (rgn) SetWindowRgn(g_toast, rgn, TRUE);
    }
    // 跟随主窗口所在显示器，而不是固定主屏。
    RECT wa = { 0, 0, 1024, 768 };
    MONITORINFO mi = { 0 };
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTONEAREST), &mi))
        wa = mi.rcWork;
    else
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    g_toastX = wa.right - Dpi(TOAST_W) - Dpi(24);
    g_toastTargetY = wa.bottom - Dpi(TOAST_H) - Dpi(24);
    g_toastStartY = g_toastTargetY + Dpi(32);
    g_toastStartTick = GetTickCount64();
    SetWindowPos(g_toast, HWND_TOPMOST, g_toastX, g_toastStartY, Dpi(TOAST_W), Dpi(TOAST_H),
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(g_toast, NULL, FALSE);
    SetTimer(g_toast, TIMER_TOAST_SLIDE, 15, NULL);
    SetTimer(g_toast, TIMER_TOAST_HIDE, 15000, NULL);
}
static void PostToast(int id) {
    if (g_hwnd) PostMessageW(g_hwnd, WM_SHOW_TOAST, (WPARAM)id, 0);
}

// ini 保存失败时交给主线程弹右下角通知卡，不阻塞写入窗口。
static void ShowIniSaveWarn(void) {
    PostToast(TOAST_INI_WARN);
}

static BOOL CopyTextToClipboard(const wchar_t *s) {
    size_t n = (wcslen(s) + 1) * sizeof(wchar_t);
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, n);
    if (!h) return FALSE;
    void *p = GlobalLock(h);
    if (!p) {
        GlobalFree(h);
        return FALSE;
    }
    memcpy(p, s, n);
    GlobalUnlock(h);
    BOOL copied = FALSE;
    if (OpenClipboard(g_hwnd)) {
        copied = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, h);
        CloseClipboard();
    }
    if (!copied) GlobalFree(h);
    return copied;
}

static void DiagAppend(wchar_t *buf, size_t cap, size_t *len, const wchar_t *fmt, ...) {
    if (!buf || !len || *len >= cap) return;
    va_list ap;
    va_start(ap, fmt);
    int n = _vsnwprintf(buf + *len, cap - *len - 1, fmt, ap);
    va_end(ap);
    if (n < 0) {
        buf[cap - 1] = 0;
        *len = cap - 1;
    } else {
        *len += (size_t)n;
        if (*len >= cap) *len = cap - 1;
        buf[*len] = 0;
    }
}

static wchar_t *BuildDiagnosticText(void) {
    size_t cap = 32768, len = 0;
    wchar_t *out = (wchar_t*)malloc(cap * sizeof(wchar_t));
    if (!out) return NULL;
    out[0] = 0;
    SYSTEMTIME st;
    GetLocalTime(&st);
    DiagAppend(out, cap, &len, L"CN-WoW Patcher %ls diagnostic\r\n", APP_VER);
    DiagAppend(out, cap, &len, L"time=%04u-%02u-%02u %02u:%02u:%02u patcher_pid=%lu\r\n",
               (unsigned)st.wYear, (unsigned)st.wMonth, (unsigned)st.wDay,
               (unsigned)st.wHour, (unsigned)st.wMinute, (unsigned)st.wSecond,
               (unsigned long)GetCurrentProcessId());
    DiagAppend(out, cap, &len,
               L"settings: inject=%d exit_after_game=%d chaos=%d fixed=%d game_running=%d\r\n",
               (int)g_injectAllowed, (int)g_exitAfterGame, (int)g_chaosOn,
               (int)g_chaosFixed, (int)g_gameRunning);

    PinRec recs[MAX_PROC];
    int nrec = 0;
    EnterCriticalSection(&g_pinCS);
    nrec = g_pinN;
    if (nrec > MAX_PROC) nrec = MAX_PROC;
    if (nrec > 0) memcpy(recs, g_pinPids, sizeof(PinRec) * (size_t)nrec);
    LeaveCriticalSection(&g_pinCS);
    DiagAppend(out, cap, &len, L"pins (%d):\r\n", nrec);
    for (int i = 0; i < nrec; i++) {
        PinRec *r = &recs[i];
        DiagAppend(out, cap, &len,
                   L"  pid=%lu start=%llu kind=%d active=%d vLocale=%d antiState=%d antiCode=%d "
                   L"vDefault=%d vCvar=%d vViolence=%d svcBirthBad=%d\r\n",
                   (unsigned long)r->pid, (unsigned long long)r->start, r->kind,
                   (int)r->active, r->vLocale, r->antiState, r->antiCode,
                   r->vDefault, r->vCvar, r->vViolence, (int)r->svcBirthBad);
    }
    DiagAppend(out, cap, &len, L"offsets:\r\n");
    for (int i = 0; i < INI_SECTION_COUNT; i++) {
        const ClientOffsets *o = g_iniSections[i].off;
        DiagAppend(out, cap, &len,
                   L"  [%ls] uncensor=0x%lX sig=0x%lX svc=0x%lX region=0x%lX locale_db=0x%lX violence=0x%lX svc_value_off=0x%lX\r\n",
                   g_iniSections[i].sec, (unsigned long)o->uncensor_rva,
                   (unsigned long)o->sig_rva, (unsigned long)o->svc_rva,
                   (unsigned long)o->region_rva, (unsigned long)o->locale_db_rva,
                   (unsigned long)o->violence_rva, (unsigned long)o->svc_value_off);
    }
    DiagAppend(out, cap, &len, L"--- recent log ---\r\n");
    wchar_t *log = BuildLogText();
    if (log) {
        DiagAppend(out, cap, &len, L"%ls", log);
        free(log);
    }
    return out;
}

// 手动切换设置后统一写回 ini、记日志，并按保存结果弹提示。
static void CommitSettingToggle(const char *tag, BOOL on, const wchar_t *logOn, const wchar_t *logOff,
                                int toastOn, int toastOff) {
    const wchar_t *ini = g_iniCachePath;
    BOOL saved = IniWriteSettings(ini);
    PinLog("%s manual on=%d saved=%d ini=%ls", tag, (int)on, (int)saved,
           (ini && ini[0]) ? ini : L"?");
    LogMsg(on ? logOn : logOff);
    if (!saved) ShowToastId(TOAST_SETTINGS_WARN);
    else ShowToastId(on ? toastOn : toastOff);
}

static void ToggleInjectMode(void) {
    BOOL on = g_injectAllowed ? FALSE : TRUE;
    g_injectAllowed = on;
    g_injectManualOff = on ? FALSE : TRUE;
    InterlockedExchange(&g_injectRecommended, 0);  // 用户已手动选择，清掉推荐标记
    CommitSettingToggle("inject", on, L"注入模式已手动开启", L"注入模式已手动关闭",
                        TOAST_INJECT_ON, TOAST_INJECT_OFF);
}

static void ToggleExitAfterGame(void) {
    BOOL on = g_exitAfterGame ? FALSE : TRUE;
    g_exitAfterGame = on;
    if (!on) {
        g_exitAt = 0;
        KillTimer(g_hwnd, TIMER_EXIT);
    }
    CommitSettingToggle("exit_after_game", on, L"自动退出已开启", L"自动退出已关闭",
                        TOAST_EXIT_ON, TOAST_EXIT_OFF);
}

static void ShowFeedbackMenu(void) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING | (g_exitAfterGame ? MF_CHECKED : 0),
                IDM_EXIT_AFTER_GAME, L"游戏正常运行 2 分钟后退出（退出后暴力失效）");
    const wchar_t *injLabel = (!g_injectAllowed && g_injectRecommended)
                                  ? L"注入模式（建议开启）" : L"注入模式";
    AppendMenuW(menu, MF_STRING | (g_injectAllowed ? MF_CHECKED : 0),
                IDM_INJECT_TOGGLE, injLabel);
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING, IDM_FEEDBACK_GITHUB, L"新建 GitHub Issue");
    AppendMenuW(menu, MF_STRING, IDM_FEEDBACK_QQ, L"QQ 群 339651215（复制群号）");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING, IDM_FEEDBACK_LOG, L"打开日志目录");
    int cmd = PopupMenuAtCursor(menu, g_hwnd, TPM_RETURNCMD | TPM_RIGHTBUTTON);
    if (cmd == IDM_FEEDBACK_GITHUB) {
        ShellExecuteW(g_hwnd, L"open", L"https://github.com/adavak/CNWoW_Patcher/issues/new", NULL, NULL, SW_SHOWNORMAL);
    } else if (cmd == IDM_FEEDBACK_QQ) {
        ShowToastId(CopyTextToClipboard(L"339651215") ? TOAST_QQ_COPIED : TOAST_QQ_FAILED);
    } else if (cmd == IDM_FEEDBACK_LOG) {
        if (g_pinLogDir[0]) {
            ShellExecuteW(g_hwnd, L"open", g_pinLogDir, NULL, NULL, SW_SHOWNORMAL);
        } else {
            wchar_t dir[MAX_PATH] = L"";
            DWORD n = GetTempPathW(MAX_PATH, dir);
            if (n) ShellExecuteW(g_hwnd, L"open", dir, NULL, NULL, SW_SHOWNORMAL);
        }
    } else if (cmd == IDM_INJECT_TOGGLE) {
        ToggleInjectMode();
    } else if (cmd == IDM_EXIT_AFTER_GAME) {
        ToggleExitAfterGame();
    }
}

// 混乱模式图标：两条交叉箭头，代表随机/打乱。
static void DrawChaosIcon(HDC hdc, int x, int y, int s, COLORREF color) {
    int penW = Dpi(2);
    int y1 = y + s * 3 / 10;
    int y2 = y + s * 7 / 10;
    int xa = x + s * 3 / 8;
    int xb = x + s * 11 / 16;
    int xe = x + s - s / 4;

    HPEN pen = CreatePen(PS_SOLID, penW, color);
    HGDIOBJ oldPen = SelectObject(hdc, pen);
    HGDIOBJ oldBrush = SelectObject(hdc, GetStockObject(NULL_BRUSH));
    POINT p1[4] = { {x, y1}, {xa, y1}, {xb, y2}, {xe, y2} };
    POINT p2[4] = { {x, y2}, {xa, y2}, {xb, y1}, {xe, y1} };
    Polyline(hdc, p1, 4);
    Polyline(hdc, p2, 4);
    SelectObject(hdc, oldPen);
    SelectObject(hdc, oldBrush);
    DeleteObject(pen);

    HBRUSH fill = CreateSolidBrush(color);
    HGDIOBJ ob = SelectObject(hdc, fill);
    HGDIOBJ op = SelectObject(hdc, GetStockObject(NULL_PEN));
    int ah = s / 4, aw = s / 7;
    POINT a1[3] = { {x + s, y1}, {x + s - ah, y1 - aw}, {x + s - ah, y1 + aw} };
    POINT a2[3] = { {x + s, y2}, {x + s - ah, y2 - aw}, {x + s - ah, y2 + aw} };
    Polygon(hdc, a1, 3);
    Polygon(hdc, a2, 3);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(fill);
}

// 设置图标：8 齿齿轮，中心孔和内环镂空。坐标/笔宽与 DrawChaosIcon 一致，
// 调用方负责超采样缩放。
static void DrawGearIcon(HDC hdc, int x, int y, int s, COLORREF color) {
    const double PI = 3.14159265358979323846;
    const int teeth = 8;
    int penW = Dpi(2);
    int cx = x + s / 2, cy = y + s / 2;
    double R = s / 2.0;
    double rRoot = R * 0.73;
    double rHole = R * 0.30;
    POINT pts[teeth * 4];
    for (int i = 0; i < teeth; i++) {
        double a = (double)i * 2.0 * PI / teeth;
        double top = 9.0 * PI / 180.0;
        double root = 22.0 * PI / 180.0;
        double ang[4] = { a - root, a - top, a + top, a + root };
        double rad[4] = { rRoot, R, R, rRoot };
        for (int k = 0; k < 4; k++) {
            pts[i * 4 + k].x = cx + (LONG)(rad[k] * cos(ang[k]) + 0.5);
            pts[i * 4 + k].y = cy - (LONG)(rad[k] * sin(ang[k]) + 0.5);
        }
    }
    HBRUSH body = CreateSolidBrush(color);
    HPEN edge = CreatePen(PS_SOLID, penW, color);
    HGDIOBJ ob = SelectObject(hdc, body);
    HGDIOBJ op = SelectObject(hdc, edge);
    Polygon(hdc, pts, teeth * 4);

    HBRUSH hole = CreateSolidBrush(COL_BG);
    HPEN np = CreatePen(PS_NULL, 0, 0);
    SelectObject(hdc, hole);
    SelectObject(hdc, np);
    int rh = (int)(rHole + 0.5);
    Ellipse(hdc, cx - rh, cy - rh, cx + rh, cy + rh);

    // 齿根内侧的细环，缩到小尺寸后仍有层次。
    HPEN ring = CreatePen(PS_SOLID, penW, COL_BG);
    SelectObject(hdc, GetStockObject(NULL_BRUSH));
    SelectObject(hdc, ring);
    int rr = (int)(R * 0.50 + 0.5);
    Ellipse(hdc, cx - rr, cy - rr, cx + rr, cy + rr);

    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(body);
    DeleteObject(edge);
    DeleteObject(hole);
    DeleteObject(np);
    DeleteObject(ring);
}

static void DrawChaosSwitch(HDC hdc, const RECT *r) {
    int tw = Dpi(36), th = Dpi(20);
    int tx = r->left, ty = r->top + (r->bottom - r->top - th) / 2;
    HBRUSH track = CreateSolidBrush(g_chaosOn ? COL_ACCENT : RGB(0x3A, 0x40, 0x4D));
    HPEN np = CreatePen(PS_NULL, 0, 0);
    HGDIOBJ ob = SelectObject(hdc, track);
    HGDIOBJ op = SelectObject(hdc, np);
    RoundRect(hdc, tx, ty, tx + tw, ty + th, th, th);
    int kd = Dpi(16);
    int kx = g_chaosOn ? tx + tw - kd - Dpi(2) : tx + Dpi(2);
    int ky = ty + (th - kd) / 2;
    HBRUSH knob = CreateSolidBrush(RGB(0xF2, 0xF4, 0xF8));
    SelectObject(hdc, knob);
    Ellipse(hdc, kx, ky, kx + kd, ky + kd);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(track);
    DeleteObject(knob);
    DeleteObject(np);
    int is = Dpi(20);
    int ix = tx + tw + Dpi(10);
    int iy = r->top + (r->bottom - r->top - is) / 2;
    COLORREF ic = (ChaosChecked() && g_chaosFixed >= 1 && g_chaosFixed <= EXPANSION_COUNT) ? COL_GOLD : COL_TEXT;
    DrawChaosIcon(hdc, ix, iy, is, ic);
}

// 只画滑动按钮上的呼吸手柄（4x 超采样）：超采样缓冲复用，不重建整块按钮离屏位图。
static void DrawBreathHandle(HDC hdc, HWND btn, COLORREF bg, double breath) {
    if (breath <= 0.001) return;
    RECT handle;
    SlideHandleRect(btn, &handle);
    COLORREF base = BlendColor(bg, RGB(255, 255, 255), 0.62);
    COLORREF hc = BlendColor(bg, base, breath);
    int hw = handle.right - handle.left, hh = handle.bottom - handle.top;
    const int SS = 4;
    static HDC hmem = NULL;
    static HBITMAP hbmp = NULL;
    static int cw = 0, ch = 0;
    if (hmem && (cw != hw || ch != hh)) {
        DeleteDC(hmem);
        DeleteObject(hbmp);
        hmem = NULL;
        hbmp = NULL;
    }
    if (!hmem) {
        hmem = CreateCompatibleDC(hdc);
        hbmp = hmem ? CreateCompatibleBitmap(hdc, hw * SS, hh * SS) : NULL;
        if (!hmem || !hbmp) {
            if (hbmp) DeleteObject(hbmp);
            if (hmem) DeleteDC(hmem);
            hmem = NULL;
            hbmp = NULL;
        } else {
            cw = hw;
            ch = hh;
        }
    }
    if (hmem && hbmp) {
        HGDIOBJ oldHB = SelectObject(hmem, hbmp);
        RECT hr = { 0, 0, hw * SS, hh * SS };
        HBRUSH hbg = CreateSolidBrush(bg);
        FillRect(hmem, &hr, hbg);
        DeleteObject(hbg);
        HBRUSH handleBr = CreateSolidBrush(hc);
        HGDIOBJ oldBrush = SelectObject(hmem, handleBr);
        HGDIOBJ oldPen = SelectObject(hmem, GetStockObject(NULL_PEN));
        RoundRect(hmem, 0, 0, hw * SS, hh * SS, Dpi(8) * SS, Dpi(8) * SS);
        SelectObject(hmem, oldBrush);
        SelectObject(hmem, oldPen);
        DeleteObject(handleBr);
        int oldMode = SetStretchBltMode(hdc, HALFTONE);
        SetBrushOrgEx(hdc, 0, 0, NULL);
        StretchBlt(hdc, handle.left, handle.top, hw, hh, hmem, 0, 0, hw * SS, hh * SS, SRCCOPY);
        if (oldMode) SetStretchBltMode(hdc, oldMode);
        SelectObject(hmem, oldHB);
    } else {
        HBRUSH handleBr = CreateSolidBrush(hc);
        HGDIOBJ oldBrush = SelectObject(hdc, handleBr);
        HGDIOBJ oldPen = SelectObject(hdc, GetStockObject(NULL_PEN));
        RoundRect(hdc, handle.left, handle.top, handle.right, handle.bottom, Dpi(8), Dpi(8));
        SelectObject(hdc, oldBrush);
        SelectObject(hdc, oldPen);
        DeleteObject(handleBr);
    }
}

static LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        g_hwnd = hwnd;
        g_brBG = CreateSolidBrush(COL_BG);
        g_brPanel = CreateSolidBrush(COL_PANEL);
        g_fontUI = CreateFontW(-Dpi(21), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_fontTitle = CreateFontW(-Dpi(24), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_fontSmall = CreateFontW(-Dpi(18), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_fontMono = CreateFontW(-Dpi(20), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");

        RECT cr;
        GetClientRect(hwnd, &cr);
        int W = cr.right;
        int bx = (W - Dpi(600)) / 2;
        if (bx < Dpi(10)) bx = Dpi(10);

        CreateWindowExW(0, L"STATIC", L"从战网启动游戏，此程序保持后台运行",
            WS_CHILD | WS_VISIBLE | SS_CENTER, 0, Dpi(21), W, Dpi(30), hwnd, (HMENU)IDC_TOP_LBL, NULL, NULL);
        HWND topLbl = GetDlgItem(hwnd, IDC_TOP_LBL);
        SendMessageW(topLbl, WM_SETFONT, (WPARAM)g_fontSmall, TRUE);

        g_btnStart = CreateWindowExW(0, L"BUTTON", kOpenBnetText,
            WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, bx, Dpi(114), Dpi(600), Dpi(69), hwnd, (HMENU)IDC_START_BTN, NULL, NULL);
        SendMessageW(g_btnStart, WM_SETFONT, (WPARAM)g_fontTitle, TRUE);
        SetClassLongPtrW(g_btnStart, GCLP_HCURSOR, (LONG_PTR)LoadCursorW(NULL, IDC_HAND));

        g_dotStatus = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_OWNERDRAW,
            bx, Dpi(207), Dpi(18), Dpi(18), hwnd, (HMENU)IDC_STATUS_DOT, NULL, NULL);
        // 高度留两行：多开/长状态折行时第二行不会被裁掉。
        g_lblStatus = CreateWindowExW(0, L"STATIC", kWaitText, WS_CHILD | WS_VISIBLE,
            bx + Dpi(30), Dpi(201), Dpi(600), Dpi(64), hwnd, (HMENU)IDC_STATUS_LBL, NULL, NULL);
        SendMessageW(g_lblStatus, WM_SETFONT, (WPARAM)g_fontUI, TRUE);

        int cw = Dpi(36) + Dpi(10) + Dpi(20);
        g_chkChaos = CreateWindowExW(0, L"BUTTON", L"",
            WS_CHILD | BS_OWNERDRAW, bx + Dpi(600) - cw, Dpi(292), cw, Dpi(33), hwnd, (HMENU)IDC_CHAOS, NULL, NULL);

        SendMessageW(g_chkChaos, WM_SETFONT, (WPARAM)g_fontUI, TRUE);
        Subclass(g_chkChaos);
        Subclass(g_btnStart);

        g_tipChaos = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
            L"CNWoWChaosTip", NULL, WS_POPUP, 0, 0, 0, 0,
            hwnd, NULL, GetModuleHandleW(NULL), NULL);
        if (g_tipChaos) {
            LayoutChaosTip();
            RoundWindowCorners(g_tipChaos);
        }

        g_lblHint = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | SS_OWNERDRAW | SS_NOTIFY,
            bx, Dpi(292), Dpi(33), Dpi(33), hwnd, (HMENU)IDC_HINT_LBL, NULL, NULL);
        SendMessageW(g_lblHint, WM_SETFONT, (WPARAM)g_fontUI, TRUE);
        Subclass(g_lblHint);

        g_tipHint = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
            L"CNWoWHintTip", NULL, WS_POPUP, 0, 0, 0, 0,
            hwnd, NULL, GetModuleHandleW(NULL), NULL);
        if (g_tipHint) {
            LayoutHintTip();
            RoundWindowCorners(g_tipHint);
        }

        memset(&g_nid, 0, sizeof(g_nid));
        g_nid.cbSize = sizeof(g_nid);
        g_nid.hWnd = hwnd;
        g_nid.uID = 1;
        g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
        g_nid.uCallbackMessage = WM_TRAYICON;
        g_nid.hIcon = LoadIconW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(1));
        _snwprintf(g_nid.szTip, ARRAYSIZE(g_nid.szTip) - 1, L"CN-WoW Patcher " APP_VER L" - %ls", kWaitText);
        g_nid.szTip[ARRAYSIZE(g_nid.szTip) - 1] = 0;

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
        g_breathStart = GetTickCount64();
        SetTimer(hwnd, TIMER_BREATH, 50, NULL);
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
            int bw = r.right - r.left, bh = r.bottom - r.top;
            BOOL disabled = (di->itemState & ODS_DISABLED) != 0;
            BOOL down = !disabled && (di->itemState & ODS_SELECTED) != 0;
            COLORREF bg = disabled ? COL_PANEL : (down ? COL_ACCENT_H : (g_btnHover ? COL_ACCENT_HV : COL_ACCENT));

            // 呼吸手柄每周期最后 2 秒出现；悬停/拖动/关闭状态下常亮。
            double breath = 1.0;
            if (g_slidePos == 0 && !g_slideDragging && !g_closeWait && !g_closeAt && !g_btnHover) {
                ULONGLONG cyc = (GetTickCount64() - g_breathStart) % BREATH_CYCLE_MS;
                if (cyc < BREATH_LIT_MS) breath = 0.0;
                else {
                    double t = (double)(cyc - BREATH_LIT_MS) / (double)(BREATH_CYCLE_MS - BREATH_LIT_MS);
                    breath = sin(t * 3.14159265358979323846);
                }
            }
            // 呼吸帧只触发手柄小区域重绘：直接填该区域背景并画手柄，跳过整块按钮的离屏合成。
            if (!disabled && !down && g_slidePos == 0 && !g_slideDragging &&
                !g_closeWait && !g_closeAt && !g_btnHover) {
                RECT hr;
                SlideHandleRect(di->hwndItem, &hr);
                InflateRect(&hr, Dpi(2), Dpi(2));
                RECT clip;
                if (GetClipBox(hdc, &clip) > 0 &&
                    clip.left >= hr.left && clip.top >= hr.top &&
                    clip.right <= hr.right && clip.bottom <= hr.bottom) {
                    HBRUSH fastBg = CreateSolidBrush(bg);
                    FillRect(hdc, &clip, fastBg);
                    DeleteObject(fastBg);
                    DrawBreathHandle(hdc, di->hwndItem, bg, breath);
                    return TRUE;
                }
            }

            HDC mem = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, bw, bh);
            HGDIOBJ oldBmp = SelectObject(mem, bmp);
            HGDIOBJ oldFont = SelectObject(mem, g_fontTitle);
            SetWindowOrgEx(mem, r.left, r.top, NULL);

            HBRUSH br = CreateSolidBrush(bg);
            FillRect(mem, &r, br);
            DeleteObject(br);
            SetBkMode(mem, TRANSPARENT);

            wchar_t closeLabel[32];
            int pos = g_slidePos, mid = SLIDE_MAX / 2, shift = 0;
            const wchar_t *label = kOpenBnetText;
            COLORREF txt = RGB(255, 255, 255);
            if (g_closeAt) {
                swprintf(closeLabel, 32, L"%d 秒后退出", g_closeShown);
                label = closeLabel;
                txt = COL_GOLD;
            } else if (g_closeWait) {
                label = L"游戏正常运行后退出…";
                txt = COL_GOLD;
            } else if (pos >= mid) {
                label = L"彻底退出";
                int k = mid + SLIDE_FADE - pos;
                if (k <= 0) {
                    txt = COL_GOLD;
                } else {
                    txt = BlendColor(bg, COL_GOLD, 1.0 - (double)k / SLIDE_FADE);
                    shift = -(k * Dpi(SLIDE_DRIFT) / SLIDE_FADE);
                }
            } else {
                int k = pos - (mid - SLIDE_FADE);
                if (k > 0) {
                    txt = BlendColor(bg, RGB(255, 255, 255), 1.0 - (double)k / SLIDE_FADE);
                    shift = k * Dpi(SLIDE_DRIFT) / SLIDE_FADE;
                }
            }
            if (disabled) txt = COL_MUTED;
            RECT tr = r;
            OffsetRect(&tr, shift, 0);
            SetTextColor(mem, txt);
            DrawTextW(mem, label, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

            BitBlt(hdc, r.left, r.top, bw, bh, mem, r.left, r.top, SRCCOPY);
            DrawBreathHandle(hdc, di->hwndItem, bg, breath);
            SelectObject(mem, oldFont);
            SelectObject(mem, oldBmp);
            DeleteObject(bmp);
            DeleteDC(mem);
            return TRUE;
        }
        if (di->CtlType == ODT_BUTTON && di->CtlID == IDC_CHAOS) {
            HDC hdc = di->hDC;
            RECT r = di->rcItem;
            int bw = r.right - r.left, bh = r.bottom - r.top;
            if (bw < 1 || bh < 1) return TRUE;

            // 4x 超采样后缩回：GDI 本身不抗锯齿，圆角和斜线直接画会有锯齿。
            const int SS = 4;
            HDC mem = CreateCompatibleDC(hdc);
            HBITMAP bmp = mem ? CreateCompatibleBitmap(hdc, bw * SS, bh * SS) : NULL;
            if (mem && bmp) {
                HGDIOBJ oldBmp = SelectObject(mem, bmp);
                SetMapMode(mem, MM_ANISOTROPIC);
                SetWindowExtEx(mem, bw, bh, NULL);
                SetViewportExtEx(mem, bw * SS, bh * SS, NULL);
                SetWindowOrgEx(mem, r.left, r.top, NULL);
                SetViewportOrgEx(mem, 0, 0, NULL);
                SetBkMode(mem, TRANSPARENT);
                HBRUSH bg = CreateSolidBrush(COL_BG);
                FillRect(mem, &r, bg);
                DeleteObject(bg);
                DrawChaosSwitch(mem, &r);
                int oldMode = SetStretchBltMode(hdc, HALFTONE);
                SetBrushOrgEx(hdc, 0, 0, NULL);
                StretchBlt(hdc, r.left, r.top, bw, bh, mem, r.left, r.top, bw, bh, SRCCOPY);
                if (oldMode) SetStretchBltMode(hdc, oldMode);
                SelectObject(mem, oldBmp);
            } else {
                HBRUSH bg = CreateSolidBrush(COL_BG);
                FillRect(hdc, &r, bg);
                DeleteObject(bg);
                SetBkMode(hdc, TRANSPARENT);
                DrawChaosSwitch(hdc, &r);
            }
            if (bmp) DeleteObject(bmp);
            if (mem) DeleteDC(mem);
            return TRUE;
        }
        if (di->CtlType == ODT_STATIC && di->CtlID == IDC_HINT_LBL) {
            HDC hdc = di->hDC;
            RECT r = di->rcItem;
            int bw = r.right - r.left, bh = r.bottom - r.top;
            if (bw < 1 || bh < 1) return TRUE;
            const int SS = 4;
            // 与混乱图标一致：默认白色，任一项设置偏离默认才显示金色。
            COLORREF gc = (g_injectAllowed || g_exitAfterGame) ? COL_GOLD : COL_TEXT;
            HDC mem = CreateCompatibleDC(hdc);
            HBITMAP bmp = mem ? CreateCompatibleBitmap(hdc, bw * SS, bh * SS) : NULL;
            if (mem && bmp) {
                HGDIOBJ oldBmp = SelectObject(mem, bmp);
                SetMapMode(mem, MM_ANISOTROPIC);
                SetWindowExtEx(mem, bw, bh, NULL);
                SetViewportExtEx(mem, bw * SS, bh * SS, NULL);
                SetWindowOrgEx(mem, r.left, r.top, NULL);
                SetViewportOrgEx(mem, 0, 0, NULL);
                SetBkMode(mem, TRANSPARENT);
                HBRUSH bg = CreateSolidBrush(COL_BG);
                FillRect(mem, &r, bg);
                DeleteObject(bg);
                int gs = Dpi(20);  // 与 DrawChaosSwitch 的混乱图标同尺寸
                DrawGearIcon(mem, r.left, r.top + (bh - gs) / 2, gs, gc);
                int oldMode = SetStretchBltMode(hdc, HALFTONE);
                SetBrushOrgEx(hdc, 0, 0, NULL);
                StretchBlt(hdc, r.left, r.top, bw, bh, mem, r.left, r.top, bw, bh, SRCCOPY);
                if (oldMode) SetStretchBltMode(hdc, oldMode);
                SelectObject(mem, oldBmp);
            } else {
                HBRUSH bg = CreateSolidBrush(COL_BG);
                FillRect(hdc, &r, bg);
                DeleteObject(bg);
                SetBkMode(hdc, TRANSPARENT);
                int gs = Dpi(20);  // 与 DrawChaosSwitch 的混乱图标同尺寸
                DrawGearIcon(hdc, r.left, r.top + (bh - gs) / 2, gs, gc);
            }
            if (bmp) DeleteObject(bmp);
            if (mem) DeleteDC(mem);
            return TRUE;
        }
        if (di->CtlType == ODT_STATIC && di->CtlID == IDC_STATUS_DOT) {
            HDC hdc = di->hDC;
            RECT r = di->rcItem;
            int bw = r.right - r.left, bh = r.bottom - r.top;
            if (bw < 1 || bh < 1) return TRUE;
            COLORREF c = g_statusColor;
            const int SS = 4;
            HDC mem = CreateCompatibleDC(hdc);
            HBITMAP bmp = mem ? CreateCompatibleBitmap(hdc, bw * SS, bh * SS) : NULL;
            if (mem && bmp) {
                HGDIOBJ oldBmp = SelectObject(mem, bmp);
                RECT mr = { 0, 0, bw * SS, bh * SS };
                HBRUSH bg = CreateSolidBrush(COL_BG);
                FillRect(mem, &mr, bg);
                DeleteObject(bg);
                HBRUSH br = CreateSolidBrush(c);
                HPEN pen = CreatePen(PS_NULL, 0, 0);
                HGDIOBJ ob = SelectObject(mem, br);
                HGDIOBJ op = SelectObject(mem, pen);
                Ellipse(mem, 0, 0, bw * SS, bh * SS);
                SelectObject(mem, ob);
                SelectObject(mem, op);
                DeleteObject(br);
                DeleteObject(pen);
                int oldMode = SetStretchBltMode(hdc, HALFTONE);
                SetBrushOrgEx(hdc, 0, 0, NULL);
                StretchBlt(hdc, r.left, r.top, bw, bh, mem, 0, 0, bw * SS, bh * SS, SRCCOPY);
                if (oldMode) SetStretchBltMode(hdc, oldMode);
                SelectObject(mem, oldBmp);
            } else {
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
            }
            if (bmp) DeleteObject(bmp);
            if (mem) DeleteDC(mem);
            return TRUE;
        }
        break;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
        return (LRESULT)OnCtlColor(hwnd, (HDC)wp, (HWND)lp, msg);
    case WM_TIMER:
        if (wp == TIMER_SLIDE) {
            SlideTick();
            return 0;
        }
        if (wp == TIMER_CLOSE) {
            if (!g_closeAt) {
                KillTimer(g_hwnd, TIMER_CLOSE);
                return 0;
            }
            ULONGLONG now = GetTickCount64();
            if (now >= g_closeAt) {
                DestroyWindow(g_hwnd);
                return 0;
            }
            int rem = (int)((g_closeAt - now + 999) / 1000);
            if (rem != g_closeShown) {
                g_closeShown = rem;
                InvalidateRect(g_btnStart, NULL, FALSE);
            }
            return 0;
        }
        if (wp == TIMER_EXIT) {
            if (!g_exitAfterGame || !g_exitAt) {
                g_exitAt = 0;
                KillTimer(g_hwnd, TIMER_EXIT);
                return 0;
            }
            if (GetTickCount64() >= g_exitAt) {
                LogMsg(L"游戏正常运行满 2 分钟，自动退出");
                DestroyWindow(g_hwnd);
            }
            return 0;
        }
        if (wp == TIMER_BREATH) {
            if (g_lblHint) {
                POINT pt;
                RECT cr;
                GetCursorPos(&pt);
                ScreenToClient(g_hwnd, &pt);
                GetClientRect(g_hwnd, &cr);
                BOOL over = PtInRect(&cr, pt);
                if (over != g_hintShown) {
                    g_hintShown = over;
                    ShowWindow(g_lblHint, over ? SW_SHOW : SW_HIDE);
                    // 混乱模式控件（滑块+图标）与齿轮一样：鼠标不在窗口内时隐藏。
                    if (g_chkChaos) ShowWindow(g_chkChaos, over ? SW_SHOW : SW_HIDE);
                }
            }
            if (g_btnStart && g_slidePos == 0 && !g_slideDragging &&
                !g_closeWait && !g_closeAt && !g_btnHover) {
                // 手柄呼吸只在每周期最后 2 秒出现：只失效手柄所在小块区域，
                // 熄灭时补一帧擦除；空转时不再重画整块按钮。
                ULONGLONG cyc = (GetTickCount64() - g_breathStart) % BREATH_CYCLE_MS;
                BOOL lit = (cyc >= BREATH_LIT_MS);
                if (lit || g_breathLit) {
                    RECT hr;
                    SlideHandleRect(g_btnStart, &hr);
                    InflateRect(&hr, Dpi(2), Dpi(2));
                    InvalidateRect(g_btnStart, &hr, FALSE);
                }
                g_breathLit = lit;
            }
            return 0;
        }
        UpdateUI();
        return 0;
    case WM_COMMAND:
        if (LOWORD(wp) == IDC_START_BTN) {
            if (g_closeAt || g_closeWait) {
                g_closeAt = 0;
                g_closeWait = FALSE;
                KillTimer(g_hwnd, TIMER_CLOSE);
                g_slideAnimFrom = g_slidePos;
                g_slideAnimStart = GetTickCount64();
                g_slideAnimating = TRUE;
                SetTimer(g_hwnd, TIMER_SLIDE, 15, NULL);
            } else {
                OpenBattleNet();
            }
            return 0;
        }
        if (LOWORD(wp) == IDC_CHAOS) {
            g_chaosOn = !g_chaosOn;
            UpdateChaosLabel();
            RecordMode();
            return 0;
        }
        if (LOWORD(wp) >= IDM_CHAOS_RANDOM && LOWORD(wp) <= IDM_CHAOS_RANDOM + EXPANSION_COUNT) {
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
            int r = PopupMenuAtCursor(menu, hwnd, TPM_RETURNCMD | TPM_RIGHTBUTTON);
            if (r == 1) RevealMainWindow(hwnd);
            else if (r == 2) DestroyWindow(hwnd);
        } else if (LOWORD(lp) == WM_LBUTTONDBLCLK) {
            RevealMainWindow(hwnd);
        }
        return 0;
    case WM_SHOW_EXISTING:
        RevealMainWindow(hwnd);
        return 0;
    case WM_SHOW_TOAST:
        ShowToastId((int)wp);
        return 0;
    case WM_CLOSE:
        ShowWindow(hwnd, SW_HIDE);
        TrayShow();
        return 0;
    case WM_DESTROY:
        g_thrRunning = FALSE;
        TrayHide();
        // g_logCS is intentionally not deleted: worker threads may still log.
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
    case WM_COMMAND:
        if (LOWORD(wp) == IDC_LOG_COPY && HIWORD(wp) == BN_CLICKED) {
            wchar_t *diag = BuildDiagnosticText();
            BOOL copied = diag && CopyTextToClipboard(diag);
            free(diag);
            LogMsg(copied ? L"诊断信息已复制到剪贴板"
                          : L"诊断信息复制失败（剪贴板不可用）");
            return 0;
        }
        break;
    case WM_SIZE:
        LayoutLogWindow(hwnd);
        return 0;
    case WM_DESTROY:
        EnterCriticalSection(&g_logCS);
        g_logOpen = g_logPending = FALSE;
        g_hwndLog = g_logEdit = g_logCopy = NULL;
        LeaveCriticalSection(&g_logCS);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ============================================================================
// [13] 程序入口
// ============================================================================
int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE hPrevInst, LPWSTR lpCmdLine, int nCmdShow) {
    (void)hPrevInst;
    (void)lpCmdLine;
    (void)nCmdShow;
    GetSystemTimeAsFileTime(&g_appStartFt);
    // 单实例：第二次启动只把已有窗口叫出来，避免多个实例同时写游戏内存。
    HANDLE instMutex = CreateMutexW(NULL, TRUE, L"Local\\CNWoWPatcher_SingleInstance");
    if (instMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = NULL;
        for (int i = 0; i < 20 && !existing; i++) {
            existing = FindWindowW(L"CNWoWPatcherMain", NULL);
            if (!existing) Sleep(50);
        }
        if (existing) {
            ShowWindow(existing, SW_SHOW);
            ShowWindow(existing, SW_RESTORE);
            SetForegroundWindow(existing);
            PostMessageW(existing, WM_SHOW_EXISTING, 0, 0);
        }
        CloseHandle(instMutex);
        return 0;
    }
    {
        wchar_t self[1200] = L"?";
        GetModuleFileNameW(NULL, self, 1200);
        PinLogW(L"session start pid=%lu ver=%ls module=%ls",
                (unsigned long)GetCurrentProcessId(), APP_VER, self);
    }

    HMODULE u32 = GetModuleHandleW(L"user32.dll");
    if (u32) {
        BOOL (WINAPI *sda)(void*) = (BOOL(WINAPI*)(void*))(void*)GetProcAddress(u32, "SetProcessDpiAwarenessContext");
        if (sda) sda((void*)-4);
    }
    // 固定 100% 布局：窗口保持 720×400，不随系统 DPI 放大。
    // 进程仍是 per-monitor DPI aware，文字不会被系统位图拉伸。
    g_dpi = 96;
    EnableDarkMode();
    InterlockedExchange(&g_expansionRng, (LONG)((GetTickCount64() ^ GetCurrentProcessId()) & 0xFFFFFFFF));
    int iniState = LoadOffsets();
    LoadExpanPairs();
    BOOL iniWritable = IniWriteProbe();
    PinLog("ini write probe ok=%d state=%d path=%ls", (int)iniWritable, iniState,
           g_iniCachePath[0] ? g_iniCachePath : L"?");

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

    WNDCLASSW wc3 = {0};
    wc3.lpfnWndProc = ToastProc;
    wc3.hInstance = hInst;
    wc3.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc3.lpszClassName = L"CNWoWToast";
    RegisterClassW(&wc3);

    WNDCLASSW wc4 = {0};
    wc4.style = CS_DROPSHADOW;
    wc4.lpfnWndProc = ChaosTipProc;
    wc4.hInstance = hInst;
    wc4.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc4.lpszClassName = L"CNWoWChaosTip";
    RegisterClassW(&wc4);

    WNDCLASSW wc5 = {0};
    wc5.style = CS_DROPSHADOW;
    wc5.lpfnWndProc = HintTipProc;
    wc5.hInstance = hInst;
    wc5.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc5.lpszClassName = L"CNWoWHintTip";
    RegisterClassW(&wc5);

    HWND hwnd = CreateWindowExW(0, L"CNWoWPatcherMain", L"CN-WoW Patcher - Adavak " APP_VER,
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, Dpi(720), Dpi(400), NULL, NULL, hInst, NULL);
    if (!hwnd) return 0;
    SetDarkTitle(hwnd);
    ShowWindow(hwnd, SW_SHOW);
    if (iniState == INI_STATE_UNREADABLE) {
        LogMsg(L"无法读取配置 %ls，本次不会保存更改；解除占用或恢复权限后请重启本程序",
               g_iniCachePath[0] ? g_iniCachePath : L"%LOCALAPPDATA%\\CN-WoW Patcher");
        PostToast(TOAST_INI_UNREADABLE);
    } else if (!iniWritable || iniState == INI_STATE_RETRY) {
        LogMsg(L"配置不可写：无法创建或写入 %ls",
               g_iniCachePath[0] ? g_iniCachePath : L"%LOCALAPPDATA%\\CN-WoW Patcher");
        PostToast(TOAST_INI_UNWRITABLE);
    }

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
