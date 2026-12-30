
// CN-WoW Patcher CLI - Adavak
// Source: https://github.com/adavak/CNWoW_Patcher
// 再分发请保留本人信息和来源。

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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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

#define APP_VER  L"v1.47.0"
#define CFG_NAME L"数据库"
#define LogMsg(...) ((void)0)
#define PinLog(...) ((void)0)

static volatile BOOL g_thrRunning = TRUE;
static CRITICAL_SECTION g_patchCS;
static CRITICAL_SECTION g_pinCS;

static int TargetForProcess(ULONGLONG startTime) {
    (void)startTime;
    return 11;
}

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
// 单个客户端进程的硬上限：启动 2 分钟后不再读写它的内存。
// 唯一例外：patcher 启动时已在运行的进程，允许做一次只读状态重探测。
#define PROC_MAX_MS 120000
// 暴力档位单独设置：固定地址的一个 DWORD，不套 2 分钟进程上限。
// 初始写入后继续等进世界那次钳回；钳回后补写成功，30 秒后再确认，
// 仍为 2 就收手；期间再被钳回就再补写、再等 30 秒。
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
// 附近的假三元组扫成 voff=0x230 写进数据库）。
#define SVC_VOFF_MIN 0x98
#define SVC_VOFF_MAX 0x154
static struct { DWORD pid; ULONGLONG startTime; int target; BOOL parsedDone; BOOL t2Scan; BOOL anchorRun; BOOL anchorHit; } g_targets[MAX_PROC];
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
    int antiState;  // 0 处理中，1 适用，2 非国服，3 跳过/失败
    int antiCode;   // 2已抓取 3非国服 4未适配 5窗口已过 6抓取失败 7无法访问 8区域未知；
                    // antiState=1 失败时：9对象未出现 10名字不符 11bool对不符 12三元组不符 13读取失败 14默认字节未归零 15CVar值未归零
    BOOL antiSettled; // 反和谐已回读确认成功；主/辅写线程可提前退出
    BOOL needRestart; // 已抓取偏移/客户端更新，提示重启游戏：看门狗不再重试本进程
} PinRec;
static PinRec g_pinPids[MAX_PROC];
static int g_pinN = 0;
static int g_doneN = 0;

// 进程名比较热路径（主循环每轮遍历全部进程）：ASCII 忽略大小写手写比较，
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
// 快速进程枚举：K32EnumProcesses 只取 PID 列表（单次系统调用约 20µs），
// 而 NtQuerySystemInformation(SystemProcessInformation) 会为每个进程附带
// 全部线程信息（本机 300+ 进程 / 7000+ 线程时单次约 5ms）。CLI 主循环每
// 100ms 轮询两次，空转就会占掉约 0.1 个核。这里按 PID 快照维护「PID ->
// 映像名」缓存：每轮只比对新出现的 PID，只对新 PID 查一次映像名，空闲时
// 几乎不消耗 CPU；稳态下与新进程的检测延迟不变（仍是本轮可见）。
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

static ULONGLONG ProcAgeMsFromFt(ULONGLONG startFt);

// ---- 增量进程监视（NtGetNextProcess） ----
// K32EnumProcesses 每次调用都要内核复制全系统进程/线程快照（本机实测 1~2ms），
// 看门狗空闲时也要占掉约 5% 单核。NtGetNextProcess 可从上次返回的进程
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
// 每轮循环调一次：从游标往后把新出现的进程过一遍，并清理已退出项。
static void ProcIncrementalPoll(BOOL (*match)(const wchar_t*)) {
    if (!ProcIncrementalReady()) return;
    InitOnceExecuteOnce(&g_incOnce, IncCsInit, NULL, NULL);
    EnterCriticalSection(&g_incCS);
    if (match != g_incMatch) {
        IncClearLocked();
        g_incMatch = match;
    }
    IncPruneLocked();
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
                IncDropLocked(&g_incCursor);
                if (++g_incErrors >= 3) IncDisableIncremental();
            } else {
                g_incErrors = 0;
            }
            break;
        }
        IncDropLocked(&g_incCursor);
        g_incCursor = next;
        if (WaitForSingleObject(next, 0) == WAIT_OBJECT_0) continue;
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
// 但 StartupService 已按 1 出生、材质状态已烘焙，会产生缺件。
static void PinMarkRestart(DWORD pid) {
    EnterCriticalSection(&g_pinCS);
    for (int i = 0; i < g_pinN; i++) {
        if (g_pinPids[i].pid == pid) { g_pinPids[i].needRestart = TRUE; break; }
    }
    LeaveCriticalSection(&g_pinCS);
}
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
// 来自数据库记录的 expan_pairs；缺失/非法时退回单字节扫描。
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
    // byteMode：保留单字节预筛，作为前缀失效时的兜底。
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
                 int byteMode; BOOL verifyOnly; ULONGLONG endTick; SIZE_T t2rec[4]; int t2n; } ScanJob;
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
                    int byteMode, BOOL verifyOnly, ULONGLONG endTick) {
    *outParsedWritten = 0;
    *outParsedVerified = 0;
    *outParsedWriteFailed = 0;
    *outParsedUnread = 0;
    *outT2N = 0;
    if (endTick && GetTickCount64() >= endTick) return 0;
    HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION | SYNCHRONIZE, FALSE, pid);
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
    HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION | SYNCHRONIZE, FALSE, j->pid);
    BOOL done = FALSE;
    if (h) {
        unsigned char *buf = malloc(4 * 1024 * 1024 + 0x220);
        if (buf) {
            while (g_thrRunning && GetTickCount64() < j->endTick) {
                // 锚点路径已命中本目标：不再补扫。
                BOOL resolved = FALSE;
                EnterCriticalSection(&g_patchCS);
                for (int i = 0; i < g_targetCount; i++) {
                    if (g_targets[i].pid == j->pid && g_targets[i].target == j->target &&
                        g_targets[i].anchorHit) { resolved = TRUE; break; }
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
static void StartAnchorProbe(DWORD pid, int target, ULONGLONG startFt);
typedef struct { DWORD pid; int target; BOOL verifyOnly; ULONGLONG endTick; } FullScanJob;
static volatile LONG g_fullScanBusy = 0;
static int g_scanTurn = 0;
static DWORD WINAPI FullScanThread(LPVOID p) {
    FullScanJob *j = (FullScanJob*)p;
    // 正式服载入界面：锚点探测与全堆扫描并行；命中后由探测线程记 parsedDone。
    if (!j->verifyOnly) {
        ULONGLONG st = 0;
        EnterCriticalSection(&g_patchCS);
        for (int i = 0; i < g_targetCount; i++)
            if (g_targets[i].pid == j->pid && g_targets[i].target == j->target) { st = g_targets[i].startTime; break; }
        LeaveCriticalSection(&g_patchCS);
        if (st) StartAnchorProbe(j->pid, j->target, st);
    }
    int parsedWritten = 0, parsedVerified = 0, parsedWriteFailed = 0, parsedUnread = 0;
    SIZE_T t2[4]; int t2n = 0;
    ULONGLONG t0 = GetTickCount64();
    int c = PatchPid(j->pid, j->target, &parsedWritten, &parsedVerified, &parsedWriteFailed,
                     &parsedUnread, t2, &t2n, 0, j->verifyOnly, j->endTick);
    // 两字节前缀一个候选都没有：可能是客户端格式变了，用单字节预筛重扫一次。
    // 前缀配置缺失时 ScanRegion 本身已经走单字节路径，不要再重复扫一遍。
    if (g_expanPairsValid &&
        parsedWritten == 0 && parsedVerified == 0 && parsedWriteFailed == 0 &&
        parsedUnread == 0 && t2n == 0) {
        PinLog("scan pair miss pid=%lu, byte fallback", (unsigned long)j->pid);
        c = PatchPid(j->pid, j->target, &parsedWritten, &parsedVerified, &parsedWriteFailed,
                     &parsedUnread, t2, &t2n, 1, j->verifyOnly, j->endTick);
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
                if (age < PATCH_ACTIVE_MS && !(j->endTick && GetTickCount64() >= j->endTick)) {
                    T2ScanJob *tj = (T2ScanJob*)malloc(sizeof(T2ScanJob));
                    if (tj) {
                        tj->pid = j->pid; tj->target = j->target; tj->n = t2n;
                        for (int k = 0; k < t2n; k++) tj->center[k] = t2[k];
                        // 跟随到 t3 回读成功 / 进程退出 / 扫描窗口结束，不另设固定时长。
                        ULONGLONG span = PATCH_ACTIVE_MS - age;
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
                LogMsg(L"pid %lu: 已修改 %d 处 → 值 %d", (unsigned long)j->pid, c, j->target);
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

// ---- 客户端偏移与模块基址 ----
// 版本相关偏移：内置数据库不包含任何客户端偏移（仅客户端名占位）：
// 第一次运行或客户端更新后，从正在运行的客户端里自动扫描并写回
// %LOCALAPPDATA%\CN-WoW Patcher\CN-WoW Patcher CLI.db（唯一配置文件；
// exe 同目录的 db 不读取也不写入）。
typedef struct {
    DWORD uncensor_rva, svc_rva, region_rva, sig_rva, svc_value_off, locale_db_rva, violence_rva;
} ClientOffsets;
static ClientOffsets g_offRetail  = { 0 };
static ClientOffsets g_offForever = { 0 };
// 其他国服客户端同样是空配置，扫描后写入数据库；全 0 表示未适配（跳过）
static ClientOffsets g_offClassicEra   = { 0 };  // _classic_era_  永久 60
static ClientOffsets g_offAnniversary  = { 0 };  // _anniversary_  周年服（TBC）
static ClientOffsets g_offClassicTitan = { 0 };  // _classic_titan_ 时光服
static ClientOffsets g_offClassic      = { 0 };  // _classic_      熊猫人怀旧
// 客户端类型 -> 数据库记录名 / 偏移槽（顺序与 ClientKind 枚举一致）。
typedef struct { const char *dbName; ClientOffsets *off; } ClientEntry;
static const ClientEntry g_clients[] = {
    { "retail",        &g_offRetail },
    { "forever",       &g_offForever },
    { "classic_era",   &g_offClassicEra },
    { "anniversary",   &g_offAnniversary },
    { "classic_titan", &g_offClassicTitan },
    { "classic",       &g_offClassic },
};
#define CLIENT_COUNT ((int)(sizeof(g_clients) / sizeof(g_clients[0])))
static const char *DbNameForKind(ClientKind k) {
    return (unsigned)k < (unsigned)CLIENT_COUNT ? g_clients[k].dbName : NULL;
}
static ClientKind DbKindForName(const char *name) {
    for (int i = 0; name && i < CLIENT_COUNT; i++)
        if (strcmp(name, g_clients[i].dbName) == 0) return (ClientKind)i;
    return CK_NONE;
}
static ClientOffsets *OffForKind(ClientKind k) {
    return (unsigned)k < (unsigned)CLIENT_COUNT ? g_clients[k].off : NULL;
}
static BOOL OffReady(const ClientOffsets *o) {
    // region_rva 只用于日志探测，不参与写入；缺它不应阻止已有偏移生效。
    return o && o->uncensor_rva && o->svc_rva && o->sig_rva && o->svc_value_off;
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

// ---- 偏移数据库（CN-WoW Patcher CLI.db） ----
// 8 字节 magic + 24 字节头 + 定长 192 字节记录 + 全表 CRC32。
// 布局与 tools/cnwow_db.py 保持一致；小端，零第三方依赖。
#define DB_MAGIC      "CNWOWDB1"
#define DB_VERSION    1u
#define DB_REC_SIZE   192u
#define DB_MAX_REC    16

#pragma pack(push, 1)
typedef struct {
    char  magic[8];
    DWORD version;
    DWORD recSize;
    DWORD recCount;
    DWORD recCrc;       // 记录区 CRC32（IEEE）
} DbHeader;
typedef struct {
    char  name[16];         // retail / forever / ...
    DWORD uncensor_rva;
    DWORD svc_rva;
    DWORD region_rva;
    DWORD sig_rva;
    DWORD svc_value_off;
    WORD  expan_pairs[2];   // t2 / 描述符两字节前缀
    WORD  flags;            // bit0: expan_pairs 有效
    WORD  reserved0;
    char  version[32];
    char  sha256[64];
    DWORD violence_rva;     // violenceLevel 运行时全局（旧记录为 0，运行时扫描补齐）
    DWORD locale_db_rva;    // 正式服载入界面锚点（旧记录保留区为 0，运行时校准）
    BYTE  reserved1[44];
} DbRecord;
#pragma pack(pop)
typedef char DbRecordSizeCheck[(sizeof(DbRecord) == DB_REC_SIZE) ? 1 : -1];

static DWORD DbCrc32(const void *data, size_t len) {
    const BYTE *p = (const BYTE*)data;
    DWORD c = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}
static BOOL DbParse(const BYTE *data, SIZE_T size, DbRecord *recs, int *count) {
    *count = 0;
    if (!data || size < sizeof(DbHeader)) return FALSE;
    DbHeader h;
    memcpy(&h, data, sizeof(h));
    BOOL ok = memcmp(h.magic, DB_MAGIC, 8) == 0 &&
              h.version == DB_VERSION && h.recSize == DB_REC_SIZE && h.recCount <= DB_MAX_REC &&
              size >= sizeof(DbHeader) + (SIZE_T)h.recCount * DB_REC_SIZE;
    if (ok && h.recCount) {
        memcpy(recs, data + sizeof(DbHeader), (size_t)h.recCount * DB_REC_SIZE);
        ok = DbCrc32(recs, (size_t)h.recCount * DB_REC_SIZE) == h.recCrc;
    }
    if (!ok) return FALSE;
    for (DWORD i = 0; i < h.recCount; i++) recs[i].name[sizeof(recs[i].name) - 1] = 0;
    *count = (int)h.recCount;
    return TRUE;
}
// db 写入锁：pin 线程的首次/更新扫描与界面锚点校准线程会同时写缓存 db，
// 同进程内两条线程共用同一个 .PID.tmp 临时文件，必须串行化（临界区可重入）。
static CRITICAL_SECTION g_dbSaveCS;
static INIT_ONCE g_dbSaveOnce = INIT_ONCE_STATIC_INIT;
static BOOL CALLBACK DbSaveCsInit(PINIT_ONCE once, PVOID param, PVOID *ctx) {
    (void)once; (void)param; (void)ctx;
    InitializeCriticalSection(&g_dbSaveCS);
    return TRUE;
}
static void DbSaveLock(void) {
    InitOnceExecuteOnce(&g_dbSaveOnce, DbSaveCsInit, NULL, NULL);
    EnterCriticalSection(&g_dbSaveCS);
}
static void DbSaveUnlock(void) { LeaveCriticalSection(&g_dbSaveCS); }

static BOOL DbRead(const wchar_t *path, DbRecord *recs, int *count) {
    *count = 0;
    FILE *f = _wfopen(path, L"rb");
    if (!f) return FALSE;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < (long)sizeof(DbHeader)) { fclose(f); return FALSE; }
    BYTE *buf = (BYTE*)malloc((size_t)sz);
    if (!buf) { fclose(f); return FALSE; }
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    BOOL ok = got == (size_t)sz && DbParse(buf, got, recs, count);
    free(buf);
    return ok;
}
static BOOL DbWrite(const wchar_t *path, const DbRecord *recs, int count) {
    DbHeader h;
    memcpy(h.magic, DB_MAGIC, 8);
    h.version = DB_VERSION;
    h.recSize = DB_REC_SIZE;
    h.recCount = (DWORD)count;
    h.recCrc = DbCrc32(recs, (size_t)count * DB_REC_SIZE);
    wchar_t tmp[1280];
    // Include the PID so multiple instances never race on the same temp file.
    _snwprintf(tmp, 1280, L"%ls.%lu.tmp", path, (unsigned long)GetCurrentProcessId());
    FILE *f = _wfopen(tmp, L"wb");
    if (!f) { PinLog("db save open failed path=%ls", tmp); return FALSE; }
    BOOL ok = fwrite(&h, sizeof(h), 1, f) == 1;
    if (ok && count) ok = fwrite(recs, DB_REC_SIZE, (size_t)count, f) == (size_t)count;
    if (fclose(f) != 0) ok = FALSE;
    if (ok && !MoveFileExW(tmp, path, MOVEFILE_REPLACE_EXISTING)) ok = FALSE;
    if (!ok) { DeleteFileW(tmp); PinLog("db save write failed path=%ls", path); }
    return ok;
}
static void DbInitEmpty(DbRecord *recs, int *count) {
    static const ClientKind kinds[] = {
        CK_RETAIL, CK_FOREVER, CK_CLASSIC_ERA, CK_ANNIVERSARY, CK_CLASSIC_TITAN, CK_CLASSIC,
    };
    memset(recs, 0, sizeof(DbRecord) * DB_MAX_REC);
    int n = 0;
    for (int i = 0; i < (int)(sizeof(kinds) / sizeof(kinds[0])); i++) {
        const char *name = DbNameForKind(kinds[i]);
        if (!name) continue;
        strncpy(recs[n].name, name, sizeof(recs[n].name) - 1);
        n++;
    }
    *count = n;
}
static const BYTE *g_resDb = NULL;
static DWORD g_resDbSize = 0;
static BOOL g_resDbTried = FALSE;
static BOOL LoadResDb(void) {
    if (g_resDb) return TRUE;
    if (g_resDbTried) return FALSE;
    g_resDbTried = TRUE;
    HRSRC r = FindResourceW(NULL, MAKEINTRESOURCEW(1), RT_RCDATA);
    if (!r) return FALSE;
    DWORD sz = SizeofResource(NULL, r);
    HGLOBAL h = LoadResource(NULL, r);
    if (!h || !sz) return FALSE;
    const BYTE *p = (const BYTE*)LockResource(h);
    if (!p) return FALSE;
    g_resDb = p;
    g_resDbSize = sz;
    return TRUE;
}
static BOOL DbReadRes(DbRecord *recs, int *count) {
    *count = 0;
    return LoadResDb() && DbParse(g_resDb, g_resDbSize, recs, count);
}

static wchar_t g_dbCachePath[1200];
static wchar_t g_dbActivePath[1200];  // 缓存 db 存在时 == g_dbCachePath；不存在时为空（用内置资源）
// db 每次整库写回，重新加载时优先读最近保存成功的那一份。
static PVOID volatile g_savedDbPath;
static BOOL g_dbResolved = FALSE;
static DbRecord g_dbRecs[DB_MAX_REC];
static int g_dbCount = 0;

static BOOL CliDataDir(wchar_t *dir, DWORD cap) {
    wchar_t base[MAX_PATH] = L"";
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH);
    if (!n || n >= MAX_PATH) return FALSE;
    if (_snwprintf(dir, cap, L"%ls\\CN-WoW Patcher", base) <= 0) return FALSE;
    CreateDirectoryW(dir, NULL);
    return TRUE;
}
static ULONGLONG DbFileTime(const wchar_t *path) {
    WIN32_FILE_ATTRIBUTE_DATA fd;
    if (!path || !path[0] || !GetFileAttributesExW(path, GetFileExInfoStandard, &fd)) return 0;
    return ((ULONGLONG)fd.ftLastWriteTime.dwHighDateTime << 32) | fd.ftLastWriteTime.dwLowDateTime;
}
// 只关联 %LOCALAPPDATA% 下的缓存 db；exe 同目录的 db 不读取也不写入。
static void ResolveDbSources(void) {
    if (g_dbResolved) return;
    g_dbResolved = TRUE;
    g_dbCachePath[0] = 0;
    g_dbActivePath[0] = 0;
    wchar_t dir[MAX_PATH] = L"";
    if (CliDataDir(dir, MAX_PATH))
        _snwprintf(g_dbCachePath, 1200, L"%ls\\CN-WoW Patcher CLI.db", dir);
    ULONGLONG cacheT = DbFileTime(g_dbCachePath);
    if (cacheT) wcscpy(g_dbActivePath, g_dbCachePath);
}
static void DbMerge(const DbRecord *src, int n) {
    for (int i = 0; i < n; i++) {
        int idx = -1;
        for (int j = 0; j < g_dbCount; j++) {
            if (strncmp(g_dbRecs[j].name, src[i].name, sizeof(g_dbRecs[j].name)) == 0) { idx = j; break; }
        }
        if (idx < 0) {
            if (g_dbCount >= DB_MAX_REC) continue;
            idx = g_dbCount++;
        }
        g_dbRecs[idx] = src[i];
    }
}

static void DbLoadRecords(void) {
    ResolveDbSources();
    const wchar_t *path = InterlockedCompareExchangePointer(&g_savedDbPath, NULL, NULL);
    if (!path) path = g_dbActivePath;
    g_dbCount = 0;
    if (!DbReadRes(g_dbRecs, &g_dbCount)) DbInitEmpty(g_dbRecs, &g_dbCount);
    if (path[0]) {
        DbRecord tmp[DB_MAX_REC];
        int tn = 0;
        if (DbRead(path, tmp, &tn)) DbMerge(tmp, tn);
    }
}

static void LoadOffsets(void) {
    DbLoadRecords();
    for (int i = 0; i < g_dbCount; i++) {
        ClientKind k = DbKindForName(g_dbRecs[i].name);
        ClientOffsets *o = OffForKind(k);
        if (!o) continue;
        o->uncensor_rva  = g_dbRecs[i].uncensor_rva;
        o->svc_rva       = g_dbRecs[i].svc_rva;
        o->region_rva    = g_dbRecs[i].region_rva;
        o->sig_rva       = g_dbRecs[i].sig_rva;
        o->svc_value_off = g_dbRecs[i].svc_value_off;
        o->locale_db_rva = g_dbRecs[i].locale_db_rva;
        o->violence_rva  = g_dbRecs[i].violence_rva;
        if ((g_dbRecs[i].flags & 1) && g_dbRecs[i].expan_pairs[0] && g_dbRecs[i].expan_pairs[1]) {
            g_expanPairs[0][0] = (unsigned char)(g_dbRecs[i].expan_pairs[0] >> 8);
            g_expanPairs[0][1] = (unsigned char)(g_dbRecs[i].expan_pairs[0] & 0xFF);
            g_expanPairs[1][0] = (unsigned char)(g_dbRecs[i].expan_pairs[1] >> 8);
            g_expanPairs[1][1] = (unsigned char)(g_dbRecs[i].expan_pairs[1] & 0xFF);
            g_expanPairsValid = TRUE;
        }
    }
    PinLog("db loaded retail(u=0x%lX svc=0x%lX region=0x%lX sig=0x%lX) forever(u=0x%lX svc=0x%lX region=0x%lX sig=0x%lX)",
           (unsigned long)g_offRetail.uncensor_rva, (unsigned long)g_offRetail.svc_rva,
           (unsigned long)g_offRetail.region_rva, (unsigned long)g_offRetail.sig_rva,
           (unsigned long)g_offForever.uncensor_rva, (unsigned long)g_offForever.svc_rva,
           (unsigned long)g_offForever.region_rva, (unsigned long)g_offForever.sig_rva);
    PinLog("db clients classic_era=%d anniversary=%d classic_titan=%d classic=%d (1=已配置)",
           OffReady(&g_offClassicEra), OffReady(&g_offAnniversary),
           OffReady(&g_offClassicTitan), OffReady(&g_offClassic));
}
// ---- 首次运行自动扫描偏移 ----
// 从正在运行（登录界面 .text 已解密）的客户端里抓 RVA，写回数据库。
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
static BOOL PeSecCode(const IMAGE_SECTION_HEADER *s) {
    return s && (s->Characteristics & (IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE)) ==
                (IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ);
}
static BOOL PeSecData(const IMAGE_SECTION_HEADER *s) {
    return s && (s->Characteristics & (IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE)) ==
                (IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE);
}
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

static DWORD FindViolenceRva(const BYTE *tx, DWORD size);

#define CT_CAP (1u << 22)
// voff 必须落在 [SVC_VOFF_MIN, SVC_VOFF_MAX]、4 字节对齐，且前一槽是指向 "1"/"0"
// 字面量的字符串视图指针；否则视为假偏移（来自旧记录或邻堆同形数据）。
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
// 防止记录半过期（sig 碰巧还在、uncensor/svc 却是不配套的旧值）或 PE 头被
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

// 扫描并校验 violenceLevel 运行时全局：流式读 .text、跑特征，确认目标可写且当前值 ≤2。
// 成功返回 TRUE，*out 为全局 RVA。正式服/无限服/经典系所有客户端共用。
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
    // 优先读安装根的 .build.info：Version!STRING:0 字段就是 12.1.7.71319。
    // 一个安装可能有多行产品，按客户端类型（Product 列）选对应行，不能只取第一行。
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
                const wchar_t *product = NULL;
                switch (KindFromPath(path)) {
                case CK_RETAIL:        product = L"wow"; break;
                case CK_FOREVER:       product = L"wowf"; break;
                case CK_CLASSIC_ERA:   product = L"wow_classic_era"; break;
                case CK_ANNIVERSARY:   product = L"wow_anniversary"; break;
                case CK_CLASSIC_TITAN: product = L"wow_classic_titan"; break;
                case CK_CLASSIC:       product = L"wow_classic"; break;
                default: break;
                }
                char want[32] = "";
                if (product) {
                    size_t wl = wcslen(product);
                    if (wl < sizeof(want)) {
                        for (size_t wi = 0; wi < wl; wi++) want[wi] = (char)product[wi];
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

// 写回数据库：只更新目标客户端记录，保留其余记录；只写 AppData 缓存一份。
static BOOL SaveOffsets(ClientKind k, const ClientOffsets *o, const wchar_t *exePath) {
    const char *name = DbNameForKind(k);
    if (!name) return FALSE;
    DbSaveLock();
    if (g_dbCount <= 0) DbLoadRecords();
    else ResolveDbSources();
    int idx = -1;
    for (int i = 0; i < g_dbCount; i++) {
        if (strncmp(g_dbRecs[i].name, name, sizeof(g_dbRecs[i].name)) == 0) { idx = i; break; }
    }
    if (idx < 0) {
        if (g_dbCount >= DB_MAX_REC) { DbSaveUnlock(); return FALSE; }
        idx = g_dbCount++;
        memset(&g_dbRecs[idx], 0, sizeof(g_dbRecs[idx]));
        strncpy(g_dbRecs[idx].name, name, sizeof(g_dbRecs[idx].name) - 1);
    }
    DbRecord *r = &g_dbRecs[idx];
    r->uncensor_rva  = o->uncensor_rva;
    r->svc_rva       = o->svc_rva;
    r->region_rva    = o->region_rva;
    r->sig_rva       = o->sig_rva;
    r->svc_value_off = o->svc_value_off;
    r->locale_db_rva = o->locale_db_rva;
    r->violence_rva  = o->violence_rva;
    if (g_expanPairsValid) {
        r->expan_pairs[0] = (WORD)((g_expanPairs[0][0] << 8) | g_expanPairs[0][1]);
        r->expan_pairs[1] = (WORD)((g_expanPairs[1][0] << 8) | g_expanPairs[1][1]);
        r->flags |= 1;
    } else {
        r->flags &= ~1u;
    }
    char ver[32] = "?", sha[80] = "?";
    if (exePath && exePath[0]) {
        wchar_t wv[64] = L"", ws[80] = L"";
        GetExeVersion(exePath, wv, 64);
        GetExeSha256(exePath, ws, 80);
        if (wv[0]) WideCharToMultiByte(CP_UTF8, 0, wv, -1, ver, sizeof(ver), NULL, NULL);
        if (ws[0]) WideCharToMultiByte(CP_UTF8, 0, ws, -1, sha, sizeof(sha), NULL, NULL);
    }
    memset(r->version, 0, sizeof(r->version));
    strncpy(r->version, ver, sizeof(r->version) - 1);
    memset(r->sha256, 0, sizeof(r->sha256));
    size_t sl = strlen(sha);
    if (sl > sizeof(r->sha256)) sl = sizeof(r->sha256);
    memcpy(r->sha256, sha, sl);
    if (!g_dbCachePath[0] || !DbWrite(g_dbCachePath, g_dbRecs, g_dbCount)) {
        DbSaveUnlock();
        return FALSE;
    }
    InterlockedExchangePointer(&g_savedDbPath, g_dbCachePath);
    DbSaveUnlock();
    return TRUE;
}

// 重扫并写回 db；成功返回 TRUE。
// 等待 .text 解密不按固定秒数卡点：解密完成时间随机型而异（实测 0.3~4.5s），
// 只要还在进程的启动/补丁窗口内就重试，直到扫到、进程退出或窗口结束。
static BOOL ScanAndSaveOffsets(HANDLE h, BYTE *base, ClientKind kind, const wchar_t *path, BOOL havePath, ClientOffsets *off, BOOL *saved, ULONGLONG procStartFt) {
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
        ULONGLONG age = procStartFt ? ProcAgeMsFromFt(procStartFt) : GetTickCount64() - waitTick;
        if (age >= PATCH_ACTIVE_MS) break;
        Sleep(100);
    }
    if (scanOk) {
        // 扫描期间界面锚点校准线程可能已为当前进程找到新的 locale_db_rva：保留它；
        // 否则扫描结果会把它清零（旧版本的锚点则照常清零，等待重新校准）。
        DbSaveLock();
        if (off->locale_db_rva != prevLoc) sc.locale_db_rva = off->locale_db_rva;
        *off = sc;
        BOOL sv = SaveOffsets(kind, &sc, havePath ? path : NULL);
        DbSaveUnlock();
        if (saved) *saved = sv;
        PinLog("scan result kind=%d saved=%d", (int)kind, (int)sv);
    }
    return scanOk;
}

// ---- 正式服载入界面：DB2Storage 对象锚点直达 ----
// 运行时描述符在堆里，但它的节点指针保存在 .data 的 DB2Storage 对象里。
// 锚点 = 该对象存 DB2Meta_Locale 指针的字段 RVA；运行时只需读 1KB、走一层
// 指针、用 CheckRetailDescAt 校验，避免全堆扫描。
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

// 首次/客户端更新后校准锚点：找 meta → 找字段 → 校验 → 写回数据库。
static BOOL AnchorLocaleCalibrate(DWORD pid, ULONGLONG startFt, int target) {
    HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_VM_WRITE |
                           PROCESS_VM_OPERATION | SYNCHRONIZE, FALSE, pid);
    if (!h) return FALSE;
    BYTE *base = FindWowModuleBaseFast(pid);
    if (!base) { CloseHandle(h); return FALSE; }
    // DB2 Locale 的 meta / 锚点字段由客户端启动时写入（实测快机器 ~0.6s，慢机器更晚）：
    // 不按固定毫秒等，轮询到就绪；进程退出或补丁窗口结束即放弃。
    ULONGLONG waitStart = GetTickCount64();
    DWORD metaRva = 0;
    int mc = 0;
    for (;;) {
        mc = FindDb2MetaLocaleRva(h, base, &metaRva);
        if (mc != 0) break;
        if (WaitForSingleObject(h, 0) == WAIT_OBJECT_0) break;
        if ((startFt ? ProcAgeMsFromFt(startFt) : GetTickCount64() - waitStart) >= PATCH_ACTIVE_MS) break;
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
        if ((startFt ? ProcAgeMsFromFt(startFt) : GetTickCount64() - waitStart) >= PATCH_ACTIVE_MS) break;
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
        DbSaveLock();
        g_offRetail.locale_db_rva = anchor;
        wchar_t path[1024];
        BOOL have = GetProcessPath(pid, path, 1024);
        BOOL saved = SaveOffsets(CK_RETAIL, &g_offRetail, have ? path : NULL);
        DbSaveUnlock();
        PinLog("anchor calib pid=%lu meta=0x%lX anchor=0x%lX saved=%d",
               (unsigned long)pid, (unsigned long)metaRva, (unsigned long)anchor, (int)saved);
    } else {
        PinLog("anchor calib fail pid=%lu meta=0x%lX cands=%d",
               (unsigned long)pid, (unsigned long)metaRva, nc);
    }
    CloseHandle(h);
    return anchor != 0;
}

typedef struct { DWORD pid; int target; ULONGLONG startFt; } AnchorJob;

static void AnchorSlotDone(DWORD pid, ULONGLONG startFt, int state) {
    EnterCriticalSection(&g_patchCS);
    for (int i = 0; i < g_targetCount; i++) {
        if (g_targets[i].pid == pid && g_targets[i].startTime == startFt) {
            g_targets[i].anchorRun = FALSE;
            if (state) { g_targets[i].parsedDone = TRUE; g_targets[i].anchorHit = TRUE; }
            break;
        }
    }
    LeaveCriticalSection(&g_patchCS);
    if (state) VerifySetLocale(pid, state);
}

// 与全堆扫描并行的锚点探测：轮询锚点直到描述符出现，命中后写并记 parsedDone。
static DWORD WINAPI AnchorProbeThread(LPVOID p) {
    AnchorJob *a = (AnchorJob*)p;
    wchar_t path[1024] = L"";
    if (!GetProcessPath(a->pid, path, 1024) || KindFromPath(path) != CK_RETAIL)
        goto done;
    if (!AnchorLocaleReady())
        AnchorLocaleCalibrate(a->pid, a->startFt, a->target);
    if (!AnchorLocaleReady()) goto done;
    {
        HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_VM_WRITE |
                               PROCESS_VM_OPERATION | SYNCHRONIZE, FALSE, a->pid);
        if (!h) goto done;
        BYTE *base = FindWowModuleBaseFast(a->pid);
        if (!base) { CloseHandle(h); goto done; }
        DWORD rva = g_offRetail.locale_db_rva;
        while (g_thrRunning) {
            BOOL slotFound = FALSE;
            EnterCriticalSection(&g_patchCS);
            for (int i = 0; i < g_targetCount; i++) {
                if (g_targets[i].pid == a->pid && g_targets[i].startTime == a->startFt) {
                    slotFound = TRUE;
                    break;
                }
            }
            LeaveCriticalSection(&g_patchCS);
            if (!slotFound) break;
            // 全量/近窗扫描的 t3 命中写的可能是别的 common_data 表，不能因为它
            // （parsedDone）就停掉锚点；只认锚点自己的严格命中。
            if (ProcAgeMsFromFt(a->startFt) >= PATCH_ACTIVE_MS) break;
            int w = 0, v = 0, f = 0, u = 0, r = 0;
            BOOL hit = AnchorBfsAt(h, base, rva, a->target, FALSE, &w, &v, &f, &u, &r);
            if (hit && (w || v || f || u)) {
                AnchorSlotDone(a->pid, a->startFt,
                               v > 0 ? 1 : (f > 0 ? 5 : (u > 0 ? 3 : 2)));
                break;
            }
            if (WaitForSingleObject(h, 20) == WAIT_OBJECT_0) break;
        }
        CloseHandle(h);
    }
done:
    EnterCriticalSection(&g_patchCS);
    for (int i = 0; i < g_targetCount; i++)
        if (g_targets[i].pid == a->pid && g_targets[i].startTime == a->startFt) {
            g_targets[i].anchorRun = FALSE;
            break;
        }
    LeaveCriticalSection(&g_patchCS);
    free(a);
    return 0;
}

static void StartAnchorProbe(DWORD pid, int target, ULONGLONG startFt) {
    if (!startFt || ProcAgeMsFromFt(startFt) >= PATCH_ACTIVE_MS) return;
    EnterCriticalSection(&g_patchCS);
    BOOL claimed = FALSE;
    for (int i = 0; i < g_targetCount; i++) {
        if (g_targets[i].pid == pid && g_targets[i].startTime == startFt) {
            if (!g_targets[i].anchorRun) { g_targets[i].anchorRun = TRUE; claimed = TRUE; }
            break;
        }
    }
    LeaveCriticalSection(&g_patchCS);
    if (!claimed) return;
    AnchorJob *a = (AnchorJob*)malloc(sizeof(AnchorJob));
    if (a) {
        a->pid = pid; a->target = target; a->startFt = startFt;
        HANDLE t = CreateThread(NULL, 0, AnchorProbeThread, a, 0, NULL);
        if (t) { CloseHandle(t); return; }
        free(a);
    }
    EnterCriticalSection(&g_patchCS);
    for (int i = 0; i < g_targetCount; i++)
        if (g_targets[i].pid == pid && g_targets[i].startTime == startFt) {
            g_targets[i].anchorRun = FALSE;
            break;
        }
    LeaveCriticalSection(&g_patchCS);
}

// ---- 反和谐：默认值锁定与服务对象归一化 ----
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

// 从客户端自己的 WTF/Config.wtf 里读指定 SET 项的值；找到返回 TRUE
// 按行解析 Config.wtf：只认行首 SET，最后一个同名项生效；最后一项写坏则作废。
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
    // 偏移可能来自数据库（本次不扫描），写入线程会在服务对象就绪前启动。
    if (!voff) voff = DEFAULT_SVC_VALUE_OFF;
    // fullViews 下 voff 先过结构校验：旧记录里的假偏移回退默认 0x120，
    // 两处都不过则跳过三元组写入（主视图 +0x10/+0x14 归零不受影响）。
    BOOL voffOk = TRUE;
    if (fullViews) {
        voffOk = SvcValueOffUsable(h, (ULONG_PTR)svcObj, voff);
        if (!voffOk) {
            voff = DEFAULT_SVC_VALUE_OFF;
            voffOk = SvcValueOffUsable(h, (ULONG_PTR)svcObj, voff);
        }
    }
    // 12.x 的主判据是 +0x10/+0x14 的 bool 对（浮点视图/整数视图），和 macOS
    // 版一致；+voff 三元组只在布局匹配时作为附加视图写入，布局不符也不会
    // 挡住 +0x14 的归零。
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
#define SVC_PROBE_SLEEP_MS 400
typedef struct { DWORD pid; BYTE *base; DWORD svcRva; DWORD svcValueOff; DWORD defaultRva; BOOL fullViews; ULONGLONG endTick; } SvcProbeArg;

static DWORD WINAPI SvcProbeThread(LPVOID param) {
    SvcProbeArg *a = (SvcProbeArg*)param;
    HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION, FALSE, a->pid);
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
        PinLog("svc settled probe pid=%lu default=%d cvar=%d val=%u/%u/%u",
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

// 辅助写线程：启动 10 秒内满速写默认值字节（多线程提高抢中概率）。
// ABOVE_NORMAL：略高于游戏，但不抢系统线程。
static DWORD WINAPI UncensorWriter(LPVOID param) {
    PinArg *a = (PinArg*)param;
    HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION | SYNCHRONIZE, FALSE, a->pid);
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
    LogMsg(L"pid %lu: 无法访问游戏进程（错误 %lu），请退出游戏和本程序后以管理员身份重新运行",
           (unsigned long)pid, (unsigned long)err);
    VerifyUpdate(pid, (int)kind, 3, 7, 4, 4);
    VerifyMarkLocale(pid, kind, path, havePath, FALSE);
}

// 线程统一出口：释放去重记录的 active 标志。线程失败退出时记录保留，
// 看门狗按 PIN_RETRY_MS 节流重试，而不是一次失败终身跳过。
static DWORD WINAPI UncensorPinThread(LPVOID param) {
    DWORD pid = (DWORD)(ULONG_PTR)param;
    DWORD r = UncensorPinThreadBody(pid);
    EnterCriticalSection(&g_pinCS);
    for (int i = 0; i < g_pinN; i++) {
        if (g_pinPids[i].pid == pid) { g_pinPids[i].active = FALSE; break; }
    }
    LeaveCriticalSection(&g_pinCS);
    return r;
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
        if (w == WAIT_FAILED && ++vMiss > 5) break;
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
            if (++vMiss > 5) break;
            continue;
        }
        vMiss = 0;
        if (vNow == 2) continue;
        vSawClamp = TRUE;
        DWORD vOld = vNow;
        if (!WriteFast(h, base + vRva, &vVal, sizeof(vVal))) continue;
        if (vWrites) (*vWrites)++;
        LONG wc = vWrites ? *vWrites : 0;
        if (wc <= 3 || (wc % 10) == 0)
            PinLog("violence relock pid=%lu old=%lu now=%lu writes=%ld",
                   (unsigned long)pid, (unsigned long)vOld, (unsigned long)vNow, (long)wc);
    }
}

static DWORD WINAPI UncensorPinThreadBody(DWORD pid) {
    ULONGLONG ct = GetProcStartTime(pid);
    // 等主模块映射完成：模块出现 / 进程退出 / 补丁窗口结束为界，不按固定秒数卡点。
    BYTE *base = NULL;
    HANDLE hWait = OpenProcess(SYNCHRONIZE, FALSE, pid);
    while (!base) {
        base = FindWowModuleBase(pid);
        if (base) break;
        if (!hWait) break;
        if (WaitForSingleObject(hWait, 5) == WAIT_OBJECT_0) break;
        if (ct && ProcAgeMsFromFt(ct) >= PATCH_ACTIVE_MS) break;
    }
    if (hWait) CloseHandle(hWait);
    if (!base) {
        PinMarkAccessFail(pid, "base", GetLastError());
        return 0;
    }
    HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION | SYNCHRONIZE, FALSE, pid);
    if (!h) {
        PinMarkAccessFail(pid, "open", GetLastError());
        return 0;
    }
    wchar_t path[1024] = L"";
    DWORD psz = 1024;
    BOOL havePath = QueryFullProcessImageNameW(h, 0, path, &psz);
    ClientKind kind = havePath ? KindFromPath(path) : CK_RETAIL;
    VerifyUpdate(pid, (int)kind, 0, 0, 0, 0);  // 先登记类型，校验期间界面按“待定”处理
    const ClientOffsets *off = OffForKind(kind);
    if (!off) {
        // 无法识别的安装目录（不在已知客户端列表里）：不处理，避免后续空指针。
        PinLog("skip unknown client pid=%lu", (unsigned long)pid);
        VerifyUpdate(pid, (int)kind, 3, 4, 4, 4);
        VerifyMarkLocale(pid, kind, path, havePath, FALSE);
        CloseHandle(h);
        return 0;
    }
    // 偏移为空：第一次运行，从正在运行的客户端里自动扫描，写入数据库。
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
            VerifyUpdate(pid, (int)kind, 3, 2, 4, 4);
            PinMarkRestart(pid);
            VerifyMarkLocale(pid, kind, path, havePath, FALSE);
            CloseHandle(h);
            return 0;
        }
        // 扫描成功但数据库写不进去（目录只读/权限不足）：本次直接用新偏移继续
        PinLog("scan unsaved kind=%d pid=%lu", (int)kind, (unsigned long)pid);
        LogMsg(L"已抓取客户端偏移，但无法写入%ls；本次直接使用新偏移", CFG_NAME);
    }
    DWORD rva = off->uncensor_rva;
    // 区域判断：读客户端 WTF 的 portal。只有明确 CN 才处理；非 CN 跳过；
    // 读不到/路径未知时 fail-closed，不写内存（之后窗口内还可重试读取）。
    {
        wchar_t portal[32] = L"";
        BOOL portalOk = havePath && ReadWtfPortal(path, portal, 32);
        if (!portalOk) {
            PinLog("skip region unknown pid=%lu havePath=%d", (unsigned long)pid, (int)havePath);
            LogMsg(L"pid %lu: 无法读取客户端区域（WTF portal），已跳过反和谐", (unsigned long)pid);
            VerifyUpdate(pid, (int)kind, 3, 8, 4, 4);
            VerifyMarkLocale(pid, kind, path, havePath, FALSE);
            CloseHandle(h);
            return 0;
        }
        if (_wcsicmp(portal, L"CN") != 0) {
            PinLog("skip portal=%ls pid=%lu", portal, (unsigned long)pid);
            LogMsg(L"pid %lu: 客户端区域为 %ls（非国服），反和谐无需处理", (unsigned long)pid, portal);
            VerifyUpdate(pid, (int)kind, 2, 3, 4, 4);
            VerifyMarkLocale(pid, kind, path, havePath, FALSE);
            CloseHandle(h);
            return 0;
        }
    }
    // 版本保护：注册代码处应为 sete bl (0F 94 C3)，且存默认值指令的目标和 svc 槽
    // 都要与数据库里的 uncensor_rva / svc_rva 配套（见 VerifyConfiguredOffsets）。
    // .text 在启动早期是加密的，解密完成时间随机型而异（实测 0.3~4.5s，期间还会短暂
    // 不可读）：不按固定秒数判过期，等到签名真正可读为止——可读且配套就直接用，
    // 可读但不配套才说明偏移失效去重扫；只在进程退出或补丁窗口结束时放弃。
    {
        DWORD sigRva = off->sig_rva;
        BOOL ok = FALSE, sigOk = FALSE;
        ULONGLONG waitStart = GetTickCount64();
        PeLayout diskPe;
        BOOL haveDiskPe = havePath && PeLoadFile(path, &diskPe);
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
        if (!ok && !sigOk && WaitForSingleObject(h, 0) == WAIT_OBJECT_0) {
            PinLog("pin abort: process exited pid=%lu", (unsigned long)pid);
            CloseHandle(h);
            return 0;
        }
        if (sigOk && !ok)
            PinLog("config verify fail pid=%lu sig=0x%lX u=0x%lX svc=0x%lX",
                   (unsigned long)pid, (unsigned long)sigRva, (unsigned long)off->uncensor_rva,
                   (unsigned long)off->svc_rva);
        if (sigOk && !ok) {
            // 偏移失效：自动重扫并写回数据库。
            PinLog("rescan begin kind=%d pid=%lu (offset mismatch)", (int)kind, (unsigned long)pid);
            BOOL saved = FALSE;
            BOOL scanOk = ScanAndSaveOffsets(h, base, kind, path, havePath, (ClientOffsets*)off, &saved, ct);
            if (!scanOk) {
                if (WaitForSingleObject(h, 0) == WAIT_OBJECT_0) {
                    PinLog("pin abort: process exited pid=%lu", (unsigned long)pid);
                    CloseHandle(h);
                    return 0;
                }
                PinLog("skip unsupported build pid=%lu", (unsigned long)pid);
                LogMsg(L"pid %lu: 未适配的客户端版本，已跳过反和谐", (unsigned long)pid);
                VerifyUpdate(pid, (int)kind, 3, 4, 4, 4);
                VerifyMarkLocale(pid, kind, path, havePath, FALSE);
                CloseHandle(h);
                return 0;
            }
            if (saved) {
                PinLog("rescan saved kind=%d (offset mismatch)", (int)kind);
                LogMsg(L"客户端版本已更新，已重新抓取偏移：请正常退出游戏，再次进入即可生效");
                VerifyUpdate(pid, (int)kind, 3, 2, 4, 4);
                PinMarkRestart(pid);
                VerifyMarkLocale(pid, kind, path, havePath, FALSE);
                CloseHandle(h);
                return 0;
            }
            rva = off->uncensor_rva;  // 用刚扫到的偏移继续
            PinLog("rescan unsaved kind=%d pid=%lu", (int)kind, (unsigned long)pid);
            LogMsg(L"客户端版本已更新，已抓取新偏移但无法写入%ls；本次直接使用新偏移", CFG_NAME);
        } else if (!ok) {
            // 窗口内一直读不到签名：极慢解密或同版本签名移位/记录过期。做一次全量扫描
            // 自愈；扫不到就按“已过写入窗口”处理，不误报未适配。
            PinLog("verify wait expired pid=%lu sig=0x%lX, single rescan", (unsigned long)pid, (unsigned long)sigRva);
            BOOL saved = FALSE;
            BOOL scanOk = ScanAndSaveOffsets(h, base, kind, path, havePath, (ClientOffsets*)off, &saved, ct);
            if (scanOk) {
                rva = off->uncensor_rva;
                if (saved) {
                    PinLog("rescan saved kind=%d", (int)kind);
                    LogMsg(L"已重新抓取客户端偏移：请正常退出游戏，再次进入即可生效");
                    VerifyUpdate(pid, (int)kind, 3, 2, 4, 4);
                    PinMarkRestart(pid);
                    VerifyMarkLocale(pid, kind, path, havePath, FALSE);
                    CloseHandle(h);
                    return 0;
                }
                PinLog("rescan unsaved kind=%d pid=%lu", (int)kind, (unsigned long)pid);
                LogMsg(L"已抓取新偏移但无法写入%ls；本次直接使用新偏移", CFG_NAME);
            } else if (WaitForSingleObject(h, 0) == WAIT_OBJECT_0) {
                PinLog("pin abort: process exited pid=%lu", (unsigned long)pid);
                CloseHandle(h);
                return 0;
            }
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
            PinLog("probe age=%lldms pid=%lu default=%d cvar=%d val=%u/%u/%u",
                   (long long)ageMs, (unsigned long)pid, vDefault, vCvar, cur[0], cur[1], cur[2]);
            LogMsg(L"pid %lu: 已过写入窗口，当前反和谐状态 default=%d cvar=%d",
                   (unsigned long)pid, vDefault, vCvar);
            VerifyUpdate(pid, (int)kind, 1, 0, vDefault, vCvar);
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
    // 若数据库记录过期/指到了别处，先不要写；走下面的重扫，重扫后仍不对就放弃本进程。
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
            VerifyUpdate(pid, (int)kind, 3, 2, 4, 4);
            PinMarkRestart(pid);
            VerifyMarkLocale(pid, kind, path, havePath, FALSE);
            CloseHandle(h);
            return 0;
        }
        rva = off->uncensor_rva;  // 用刚扫到的偏移继续
        PinLog("guard rescan unsaved pid=%lu", (unsigned long)pid);
        LogMsg(L"偏移校验失败，已抓取新偏移但无法写入%ls；本次直接使用新偏移", CFG_NAME);
    }
    // 若上面刚重扫过（或第一次写前被绕过），重扫结果也必须是 0/1 才写。
    oldDefaultByte = 0xFF;
    if (!ReadProcessMemory(h, base + rva, &oldDefaultByte, 1, NULL) ||
        (oldDefaultByte != 0 && oldDefaultByte != 1)) {
        PinLog("default guard fail pid=%lu rva=0x%lX value=0x%02X", (unsigned long)pid,
               (unsigned long)rva, (unsigned)oldDefaultByte);
        LogMsg(L"pid %lu: 反和谐默认值偏移校验失败，已跳过本进程", (unsigned long)pid);
        VerifyUpdate(pid, (int)kind, 3, 4, 4, 4);
        VerifyMarkLocale(pid, kind, path, havePath, FALSE);
        CloseHandle(h);
        return 0;
    }
    VerifyUpdate(pid, (int)kind, 1, 0, 0, 0);
    // 载入界面只在正式服 + textLocale=zhCN 时适用；其余客户端标记为不适用。
    VerifyMarkLocale(pid, kind, path, havePath, FALSE);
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
    // 偏移移动也能自动跟上），扫描失败才回退到数据库里的值。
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
            DbSaveLock();
            ((ClientOffsets*)off)->violence_rva = vScanned;
            BOOL vsaved = SaveOffsets(kind, off, havePath ? path : NULL);
            DbSaveUnlock();
            PinLog("violence scan pid=%lu rva=0x%lX (db was 0x%lX) saved=%d",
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
    // 档位只应有 0/1/2；读到别的值说明数据库里的偏移已过期，宁可不写。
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
    PinLog("verify pid=%lu default=%d cvar=%d val=%u/%u/%u detail=%d",
           (unsigned long)pid, vDefault, vCvar, cur[0], cur[1], cur[2], antiCode);
    VerifyUpdate(pid, (int)kind, 1, antiCode, vDefault, vCvar);
    if (writes > 0) {
        if (vDefault == 1 && vCvar == 1)
            LogMsg(L"反和谐: overrideArchive 已验证 (pid %lu, %ld 次, rva 0x%lX)", (unsigned long)pid, writes, (unsigned long)rva);
        else
            LogMsg(L"反和谐: 已写入，回读未通过 (pid %lu, default=%d cvar=%d)", (unsigned long)pid, vDefault, vCvar);
    }
    // 没有 violence_rva 的客户端（无限服/经典系）：反和谐窗口结束后再扫。
    // 启动早期 .text 可能还有未解密页，扫早了会误报 not found；扫到、进程退出
    // 或到达 2 分钟读上限为止，不按固定次数卡点。
    if (!vRva) {
        while (!vRva) {
            DWORD vFound = 0;
            if (TryScanViolenceRva(h, base, &vFound)) {
                vRva = vFound;
                DbSaveLock();
                ((ClientOffsets*)off)->violence_rva = vRva;
                BOOL vsaved = SaveOffsets(kind, off, havePath ? path : NULL);
                DbSaveUnlock();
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
        if (vRead && vCur == 2)
            LogMsg(L"暴力: 运行时档位已锁定为 2 (pid %lu)", (unsigned long)pid);
        else
            LogMsg(L"暴力: 运行时档位回读未通过 (pid %lu)", (unsigned long)pid);
        // 暴力档位单独设置：固定地址的一个 DWORD，不套 2 分钟进程上限。
        // 进世界或重载 CVar 时客户端会反复钳回 1；监视线程会 disarm CVar 回调
        // 并持续到游戏进程退出，每次只读 4 字节。
        ViolenceWatchLoop(h, pid, base, vRva, &vWrites, fullViews);
        PinLog("violence pid=%lu final writes=%ld", (unsigned long)pid, (long)vWrites);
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
        // 线程在跑、或失败退出后还没到重试间隔、或进程已过窗口：都不重起。
        if (g_pinPids[idx].active || now - g_pinPids[idx].lastTry < PIN_RETRY_MS || !inWindow) {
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
        g_pinPids[idx].antiState = 0;
        g_pinPids[idx].antiCode = 0;
        g_pinPids[idx].antiSettled = FALSE;
        g_pinPids[idx].needRestart = FALSE;
    }
    g_pinPids[idx].active = TRUE;
    g_pinPids[idx].lastTry = now;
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

// 初始化/重置一个扫描目标（新进程或 pid 复用）。
static void ResetTarget(int slot, DWORD pid, ULONGLONG st) {
    g_targets[slot].pid = pid;
    g_targets[slot].startTime = st;
    g_targets[slot].target = TargetForProcess(st);
    g_targets[slot].parsedDone = FALSE;
    g_targets[slot].t2Scan = FALSE;
    g_targets[slot].anchorRun = FALSE;
    g_targets[slot].anchorHit = FALSE;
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
                    PinLog("locale skip textLocale=%ls pid=%lu", tl, (unsigned long)all[i]);
                }
                continue;
            }
        }
        pids[n++] = all[i];
    }
    if (n == 0) { g_targetCount = 0; g_doneN = 0; LeaveCriticalSection(&g_patchCS); return; }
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
        // 启动已超过 20 秒补丁窗口的客户端：不再扫描、不再写，直接放手。
        // （重启 patcher 时已在游戏中的进程就属于这一类。）
        if (st) {
            FILETIME nft; GetSystemTimeAsFileTime(&nft);
            ULONGLONG nnow = ((ULONGLONG)nft.dwHighDateTime << 32) | nft.dwLowDateTime;
            if ((nnow - st) / 10000 >= PATCH_ACTIVE_MS) {
                BOOL doneAlready = FALSE;
                for (int d = 0; d < g_doneN; d++) if (g_done[d] == pids[i]) { doneAlready = TRUE; break; }
                if (!doneAlready && g_doneN < MAX_PROC) {
                    BOOL probeStarted = FALSE;
                    if (InterlockedExchange(&g_fullScanBusy, 1) == 0) {
                        FullScanJob *job = (FullScanJob*)malloc(sizeof(FullScanJob));
                        if (job) {
                            job->pid = pids[i];
                            job->target = TargetForProcess(st);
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
                LogMsg(L"检测到游戏进程 (pid %lu)", (unsigned long)pids[i]);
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
    for (int i = 0; i < g_targetCount; i++) {
        ULONGLONG ageMs = g_targets[i].startTime ? (nowFile - g_targets[i].startTime) / 10000 : 0;
        // 窗口到点不再仅凭时间判“界面未读回”：交给上面的 verifyOnly 只读探测
        // 判定（槽位忙则 probe defer，下一轮再试）；探测完成前保持“检测中”。
        BOOL done = FALSE;
        for (int d = 0; d < g_doneN; d++) if (g_done[d] == g_targets[i].pid) { done = TRUE; break; }
        if (!done && ageMs < PATCH_ACTIVE_MS && !g_targets[i].parsedDone) {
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
// 无 GUI、无窗口、无日志的常驻进程。
static void CliAntiAll(void) {
    DWORD pids[MAX_PROC];
    int n = WowProcs(pids, MAX_PROC);
    for (int i = 0; i < n; i++) PinOnce(pids[i]);
}

static int CliRun(void) {
    while (g_thrRunning) {
        PrunePinPids();
        if (ProcIncrementalReady()) ProcIncrementalPoll(IsWowName);
        PatchAll();  // 正式服载入界面修复；DB2 扫描在后台线程
        CliAntiAll();
        Sleep(100);
    }
    return 0;
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE hPrev, LPWSTR cmd, int show) {
    GetSystemTimeAsFileTime(&g_appStartFt);
    (void)hInst;
    (void)hPrev;
    (void)cmd;
    (void)show;
    InitializeCriticalSection(&g_patchCS);
    InitializeCriticalSection(&g_pinCS);
    LoadOffsets();
    int rc = CliRun();
    DeleteCriticalSection(&g_pinCS);
    DeleteCriticalSection(&g_patchCS);
    return rc;
}
