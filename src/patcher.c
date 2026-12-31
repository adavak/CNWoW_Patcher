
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

#ifndef min
#define min(a, b) ((a) < (b) ? (a) : (b))
#endif

#ifdef _MSC_VER
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "kernel32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "shell32.lib")
#endif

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
#define IDC_HINT_LBL   1007
#define IDC_TOP_LBL    1008
#define IDC_LOG_COPY   1009

#define WM_TRAYICON  (WM_APP + 1)
#define WM_APP_LOG   (WM_APP + 3)
#define WM_SHOW_EXISTING (WM_APP + 4)
#define WM_SHOW_TOAST (WM_APP + 5)
#define IDM_FEEDBACK_GITHUB 2100
#define IDM_FEEDBACK_LOG    2102
enum { TOAST_INI_WARN, TOAST_OFFSETS_CAPTURED, TOAST_CLIENT_UPDATED,
       TOAST_ADMIN_REQUIRED, TOAST_INI_UNWRITABLE };
#define TIMER_TOAST_SLIDE 1
#define TIMER_TOAST_HIDE  2
#define TOAST_W 580
#define TOAST_H 104
#define TIMER_SLIDE  2
#define TIMER_CLOSE  3
#define TIMER_BREATH 4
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
static HWND g_btnStart, g_lblStatus, g_dotStatus, g_lblHint, g_tipHint;
static HFONT g_fontUI, g_fontTitle, g_fontSmall, g_fontMono;
static HBRUSH g_brBG, g_brPanel;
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
static CRITICAL_SECTION g_pinCS;

#define MAX_PROC 16
// Patch window: the first 10 seconds after process start are a full-speed
// write race for the registration store (~759 ms); the next 10 seconds are a
// 50 ms low-frequency tail to catch a re-registration during login. After the
// window we let go.
#define PATCH_ACTIVE_MS 20000
#define PATCH_FULL_MS   10000
#define PIN_RETRY_MS    1000  // retry interval after a pin thread fails
// Default offset of the overrideArchive numeric triple inside the service object (12.x layout).
#define DEFAULT_SVC_VALUE_OFF 0x120
// 12.x service-object layout: the name overrideArchive starts at +0x88, so the
// default-value triple can only sit at a 4-byte aligned offset between the end
// of the name and the string slot 0x160, and the slot before it (voff-8) is a
// string-view pointer to the shared "1"/"0" literal. Look-alike (1.0f,1,1)
// data in neighbouring heap does not count.
#define SVC_VOFF_MIN 0x98
#define SVC_VOFF_MAX 0x154
typedef struct {
    DWORD pid;
    ULONGLONG start;
    BOOL active;        // a pin thread is running (prevents retry thread stacking)
    ULONGLONG lastTry;  // tick of the last thread start; failed threads retry on PIN_RETRY_MS
    int kind;       // ClientKind, -1 unknown
    int vDefault;   // 0 pending, 1 pass, 2 wrong value, 3 unread, 4 skipped
    int vCvar;      // same
    int state;      // 0 pending, 1 applicable, 2 skipped
    int code;       // skip reason when state=2: 2 saved, 4 unsupported, 5 window passed, 7 access denied;
                    // failure detail when state=1: 9 object not found, 10 name mismatch, 11 bool pair mismatch,
                    // 12 triple mismatch, 13 object read failed, 14 default byte mismatch, 15 cvar value mismatch
    BOOL probeDone; // out-of-window read-only state probe already ran
    BOOL needRestart; // offsets saved / client updated: restart the game; do not retry this process
} PinRec;
static PinRec g_pinPids[MAX_PROC];
static int g_pinN = 0;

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

// Hot path for process-name matching (the watchdog walks every process each
// round): hand-rolled ASCII case-insensitive compare avoids thousands of
// locale-aware _wcsicmp calls per round.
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

// Client type, distinguished by install directory. Classic-family clients
// (Classic Era / Anniversary / Classic) run WowClassic.exe; Retail and
// Forever run Wow.exe.
typedef enum { CK_RETAIL, CK_FOREVER, CK_CLASSIC_ERA, CK_ANNIVERSARY, CK_CLASSIC, CK_NONE } ClientKind;
// Case-insensitive substring search: install directories may be _Retail_,
// _Classic_Era_, etc. Windows paths are case-insensitive, so wcsstr is not safe.
static BOOL ContainsNoCase(const wchar_t *hay, const wchar_t *needle) {
    size_t n = wcslen(needle);
    if (!n) return TRUE;
    for (const wchar_t *p = hay; *p; p++)
        if (_wcsnicmp(p, needle, n) == 0) return TRUE;
    return FALSE;
}
static ClientKind KindFromPath(const wchar_t *path) {
    if (!path || !path[0]) return CK_RETAIL;  // no path: keep the old behavior (assume Retail)
    if (ContainsNoCase(path, L"_forever_")) return CK_FOREVER;
    if (ContainsNoCase(path, L"_classic_era")) return CK_CLASSIC_ERA;
    if (ContainsNoCase(path, L"_anniversary_")) return CK_ANNIVERSARY;
    if (ContainsNoCase(path, L"_classic_")) return CK_CLASSIC;
    if (ContainsNoCase(path, L"_retail_")) return CK_RETAIL;
    return CK_NONE;
}
typedef struct {
    ClientKind kind;
    const wchar_t *dir;      // install directory name
    const wchar_t *label;    // UI / log label
    const wchar_t *product;  // Battle.net product id (agent/catalog)
} ClientMeta;
// Order matches the ClientKind enum so the table can be indexed directly.
static const ClientMeta g_metaClients[] = {
    { CK_RETAIL,        L"_retail_",        L"Retail",            L"wow" },
    { CK_FOREVER,       L"_forever_",       L"Forever",           L"wowf" },
    { CK_CLASSIC_ERA,   L"_classic_era_",   L"Classic Era / SoD", L"wow_classic_era" },
    { CK_ANNIVERSARY,   L"_anniversary_",   L"Anniversary",       L"wow_anniversary" },
    { CK_CLASSIC,       L"_classic_",       L"Classic",           L"wow_classic" },
};
#define META_CLIENT_COUNT ((int)(sizeof(g_metaClients) / sizeof(g_metaClients[0])))
static const ClientMeta *MetaForKind(ClientKind k) {
    if ((unsigned)k >= (unsigned)META_CLIENT_COUNT) return NULL;
    return &g_metaClients[k];
}

// Fast process enumeration: K32EnumProcesses returns only the PID list
// (~20 us per call), whereas NtQuerySystemInformation(SystemProcessInformation)
// attaches thread info for every process (about 5 ms on a machine with 300+
// processes / 7000+ threads). The watcher polls at a short interval, so idle
// spinning would burn about 0.2 of a core (roughly 1% in Task Manager on a
// 20-core machine). Keep a PID -> image name cache keyed by PID snapshots:
// each round only compares PIDs and only new PIDs query the image name, so
// idle CPU is near zero; detection latency for new processes is unchanged
// (visible in the same round).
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
// 1 = got image name; 0 = transient failure (exiting / not ready, not cached,
// retried next round); -1 = cannot open (no access etc., cached with an empty
// name so OpenProcess is not repeated every round).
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
    if (!enumProc) return -1;  // lookup failed: fall back to Toolhelp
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
        if (j + 1 < cnt && snap[j + 1] == pid) continue;  // sorted adjacent dedupe
        while (i < g_procCacheN && g_procCache[i].pid < pid) i++;  // drop exited entries
        if (i < g_procCacheN && g_procCache[i].pid == pid) {
            if (g_procCache[i].name[0] && match(g_procCache[i].name) && n < max) pids[n++] = pid;
            if (nout < PROC_CACHE_MAX) g_procCacheTmp[nout++] = g_procCache[i];
            i++;
            continue;
        }
        // New PID: query the image name once. pid 0/4 are Idle/System pseudo-processes.
        ProcCacheEntry e;
        e.pid = pid;
        e.name[0] = 0;
        int r = (pid == 0 || pid == 4) ? -1 : QueryProcBaseName(pid, e.name, 64);
        if (r == 0) continue;  // transient failure: do not cache, retry next round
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
    // Fallback: Toolhelp snapshot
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

static ULONGLONG ProcAgeMsFromFt(ULONGLONG startFt) {
    if (!startFt) return 0;
    FILETIME nft; GetSystemTimeAsFileTime(&nft);
    ULONGLONG now = ((ULONGLONG)nft.dwHighDateTime << 32) | nft.dwLowDateTime;
    return now > startFt ? (now - startFt) / 10000 : 0;
}

static int GetProcessPath(DWORD pid, wchar_t *buf, int cap) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return 0;
    DWORD sz = cap;
    BOOL ok = QueryFullProcessImageNameW(h, 0, buf, &sz);
    CloseHandle(h);
    return ok ? (int)sz : 0;
}

#if defined(__GNUC__)
__attribute__((format(printf, 1, 2)))
#endif
static void PinLog(const char *fmt, ...);


static ULONGLONG ProcAgeMsFromFt(ULONGLONG startFt);

// ---- Incremental process watch (NtGetNextProcess) ----
// K32EnumProcesses copies the whole system process/thread snapshot on every
// call (1-2 ms measured here), which costs ~5% of one core for the 25 ms
// watchdog even when idle. NtGetNextProcess can continue from the process
// handle returned last round; new processes are always appended at the tail,
// so an idle round only confirms "no more entries". We request
// PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE: system/protected processes
// are skipped while same-user clients across integrity levels are still
// visible (same set the old enumeration could pin). If the export is missing
// or enumeration keeps failing, fall back to the full FindProcesses polling.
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
    // pid reused by a new process: drop the stale record (and its handle).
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
// Called by the watchdog every 25 ms: walk newly appeared processes from the
// cursor and prune exited ones.
static void ProcIncrementalPoll(BOOL (*match)(const wchar_t*)) {
    if (!ProcIncrementalReady()) return;
    InitOnceExecuteOnce(&g_incOnce, IncCsInit, NULL, NULL);
    EnterCriticalSection(&g_incCS);
    if (match != g_incMatch) {
        IncClearLocked();
        g_incMatch = match;
    }
    IncPruneLocked();
    // Handles whose image name failed last round (just created / exiting):
    // retry a few rounds so a new client is never skipped over.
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
                // Cursor/enumeration error: drop the cursor and rebuild next round;
                // disable incremental mode after repeated errors.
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
        if (WaitForSingleObject(next, 0) == WAIT_OBJECT_0) continue;  // already exited (zombie) object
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
// Snapshot of matched client PIDs: prefer the incremental cache, fall back to
// full enumeration on old systems.
static int WowProcs(DWORD *pids, int max) {
    if (ProcIncrementalReady() && g_incPrimed) return ProcIncrementalList(pids, max);
    return FindProcesses(IsWowName, pids, max);
}

// Verification state: 0 pending, 1 pass, 2 wrong value, 3 unread, 4 skipped.
static void VerifyUpdate(DWORD pid, int kind, int state, int code, int vDefault, int vCvar) {
    EnterCriticalSection(&g_pinCS);
    for (int i = 0; i < g_pinN; i++) {
        if (g_pinPids[i].pid != pid) continue;
        if (kind >= 0) g_pinPids[i].kind = kind;
        if (state >= 0) g_pinPids[i].state = state;
        if (code >= 0) g_pinPids[i].code = code;
        if (vDefault >= 0) g_pinPids[i].vDefault = vDefault;
        if (vCvar >= 0) g_pinPids[i].vCvar = vCvar;
        break;
    }
    LeaveCriticalSection(&g_pinCS);
}

// Offsets saved / client updated: tell the user to restart the game and make
// sure the watchdog does not retry this same process. Otherwise the retry
// thread writes well past the registration window (~0.76 s) and the read-back
// passes, falsely reporting the client as harmonized.
static void PinMarkRestart(DWORD pid) {
    EnterCriticalSection(&g_pinCS);
    for (int i = 0; i < g_pinN; i++) {
        if (g_pinPids[i].pid == pid) { g_pinPids[i].needRestart = TRUE; break; }
    }
    LeaveCriticalSection(&g_pinCS);
}

// ---- Client offsets and logging ----
// All offsets start at zero: the first run auto-scans them from a running
// client and writes them back to the AppData ini (the exe-adjacent ini is
// neither read nor written).
typedef struct { DWORD uncensor_rva, svc_rva, region_rva, sig_rva, svc_value_off; } ClientOffsets;
static ClientOffsets g_offRetail  = { 0, 0, 0, 0, 0 };
static ClientOffsets g_offForever = { 0, 0, 0, 0, 0 };
// Both classic and other clients start empty; a scan fills them in.
// All zeros means "not adapted yet" (skip).
static ClientOffsets g_offClassicEra   = { 0, 0, 0, 0, 0 };  // _classic_era_  Classic Era
static ClientOffsets g_offAnniversary  = { 0, 0, 0, 0, 0 };  // _anniversary_  Anniversary (TBC)
static ClientOffsets g_offClassic      = { 0, 0, 0, 0, 0 };  // _classic_      Classic (MoP)
// Client kind -> ini section name / offsets table (same order as ClientKind).
typedef struct { const wchar_t *sec; ClientOffsets *off; } IniSection;
static const IniSection g_iniSections[] = {
    { L"retail",        &g_offRetail },
    { L"forever",       &g_offForever },
    { L"classic_era",   &g_offClassicEra },
    { L"anniversary",   &g_offAnniversary },
    { L"classic",       &g_offClassic },
};
#define INI_SECTION_COUNT ((int)(sizeof(g_iniSections) / sizeof(g_iniSections[0])))
static const wchar_t *SectionForKind(ClientKind k) {
    if ((unsigned)k >= (unsigned)INI_SECTION_COUNT) return NULL;
    return g_iniSections[k].sec;
}
static BOOL OffReady(const ClientOffsets *o) {
    return o && o->uncensor_rva && o->svc_rva && o->sig_rva && o->svc_value_off;
}
static const ClientOffsets *OffForKind(ClientKind k) {
    if ((unsigned)k >= (unsigned)INI_SECTION_COUNT) return NULL;
    return g_iniSections[k].off;
}
static BYTE *FindWowModuleBaseFast(DWORD pid) {
    // Fast path: PEB->ImageBaseAddress, read the main module base directly.
    // A Toolhelp snapshot waits for the target loader lock, which can block for
    // hundreds of ms during startup and lose the race against StartupService.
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

// Trim the log at startup: read back at most 4 MiB and keep the newest 19
// previous sessions, leaving a slot for the current one. Append-only while
// running, so the file may grow past 4 MiB.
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
        // Started mid-file: drop the partial first line and count complete lines only.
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
        while (end > base && buf[end - 1] == '\n') end--;  // skip trailing newline (incl. CRLF)
        if (end <= base) break;
        size_t start = end;
        while (start > base && buf[start - 1] != '\n') start--;
        size_t span = end - start;
        BOOL plain = span >= mlen && memcmp(buf + start, marker, mlen) == 0;
        BOOL stamped = span >= mlen + 13 && memcmp(buf + start + 13, marker, mlen) == 0;
        if (plain || stamped) {
            // A line may start with "session start" directly or carry PinLog's
            // 13-byte "HH:MM:SS.mmm " timestamp first. The current session's
            // "session start" is not written yet: keep 19 old sessions, plus
            // the current one = 20.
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

// Config and logs live in %LOCALAPPDATA%\WoW Harmonizer so the program folder can be
// read-only, non-ASCII or under Program Files.
static BOOL AppDataDir(wchar_t *dir, DWORD cap) {
    wchar_t base[MAX_PATH] = L"";
    if (SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA | CSIDL_FLAG_CREATE, NULL, 0, base) != S_OK) {
        DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH);
        if (!n || n >= MAX_PATH) return FALSE;
    }
    if (_snwprintf(dir, cap, L"%ls\\WoW Harmonizer", base) <= 0) return FALSE;
    CreateDirectoryW(dir, NULL);
    return TRUE;
}
static void PinLogInit(void) {
    wchar_t path[MAX_PATH * 2];
    wchar_t dir[MAX_PATH] = L"";
    if (AppDataDir(dir, MAX_PATH)) {
        _snwprintf(g_pinLogDir, MAX_PATH, L"%ls\\", dir);
        _snwprintf(path, ARRAYSIZE(path), L"%ls\\wowharmonizer_pin.log", dir);
        TrimPinLog(path);
        g_pinLog = _wfopen(path, L"a");
    }
    if (!g_pinLog) {
        wchar_t tmp2[MAX_PATH] = L"";
        if (GetTempPathW(MAX_PATH, tmp2)) {
            wcscpy(g_pinLogDir, tmp2);
            _snwprintf(path, ARRAYSIZE(path), L"%ls%ls", tmp2, L"wowharmonizer_pin.log");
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
// Wide-argument log lines go through UTF-8: narrow printf's %ls stops at the first
// non-ASCII character in the C locale, hiding non-ASCII ini/game paths.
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

// ---- Offset config ----
// Two sources: %LOCALAPPDATA%\WoW Harmonizer\WoW Harmonizer.ini (auto-scan
// write-back, the only config file; the exe-adjacent ini is not read or
// written) > the RCDATA default built into the exe (key template only, no
// client offsets; all zeros mean "not captured yet").
// 0 = explicitly unconfigured (placeholder); RVA 1..0xFFFF is treated as a typo.
#define INI_FILE_NAME L"WoW Harmonizer.ini"

static wchar_t g_iniCachePath[1200];
static wchar_t g_iniActivePath[1200];  // == g_iniCachePath when the cache ini exists, else empty (embedded)
// Remember the last successful save for each client without switching other sections.
static PVOID volatile g_savedIniPath[CK_NONE];
static BOOL g_iniResolved = FALSE;

static const BYTE *g_resIni = NULL;
static DWORD g_resIniSize = 0;
static BOOL g_resIniTried = FALSE;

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

// In-memory INI parser; the embedded defaults only use ASCII keys and values.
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
// String key reader: an empty ini means the embedded resource. Used by version / sha256.
static BOOL IniGetString(const wchar_t *ini, const wchar_t *section, const wchar_t *key,
                         wchar_t *out, DWORD cap) {
    if (out && cap) out[0] = 0;
    if (!out || cap < 2) return FALSE;
    if (!ini || !ini[0]) return ResIniWide(section, key, out, cap);
    DWORD n = GetPrivateProfileStringW(section, key, L"", out, cap, ini);
    return n > 0 && out[0] != 0;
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
// Only the %LOCALAPPDATA% cache ini is used; an exe-adjacent ini is neither
// read nor written.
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
// Startup writability probe: detect an unwritable %LOCALAPPDATA% config folder /
// ini early (permissions, read-only, antivirus blocking) instead of only failing
// on the first save. Only creates/deletes a probe temp file and opens an
// existing ini for write without truncating it; the config is not modified.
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

static void ApplyIniOffsetsRes(void) {
    for (int i = 0; i < INI_SECTION_COUNT; i++) {
        ClientOffsets *o = g_iniSections[i].off;
        DWORD v;
        if (IniTryRes(g_iniSections[i].sec, L"uncensor_rva", FALSE, &v)) o->uncensor_rva = v;
        if (IniTryRes(g_iniSections[i].sec, L"svc_rva", FALSE, &v)) o->svc_rva = v;
        if (IniTryRes(g_iniSections[i].sec, L"region_rva", FALSE, &v)) o->region_rva = v;
        if (IniTryRes(g_iniSections[i].sec, L"sig_rva", FALSE, &v)) o->sig_rva = v;
        if (IniTryRes(g_iniSections[i].sec, L"svc_value_off", TRUE, &v)) o->svc_value_off = v;
    }
}
static void ApplyIniOffsetsFile(const wchar_t *ini) {
    for (int i = 0; i < INI_SECTION_COUNT; i++) {
        ClientOffsets *o = g_iniSections[i].off;
        DWORD v;
        if (IniTryFile(ini, g_iniSections[i].sec, L"uncensor_rva", FALSE, &v)) o->uncensor_rva = v;
        if (IniTryFile(ini, g_iniSections[i].sec, L"svc_rva", FALSE, &v)) o->svc_rva = v;
        if (IniTryFile(ini, g_iniSections[i].sec, L"region_rva", FALSE, &v)) o->region_rva = v;
        if (IniTryFile(ini, g_iniSections[i].sec, L"sig_rva", FALSE, &v)) o->sig_rva = v;
        if (IniTryFile(ini, g_iniSections[i].sec, L"svc_value_off", TRUE, &v)) o->svc_value_off = v;
    }
}

static void LoadOffsets(void) {
    ResolveIniSources();
    // Start from the embedded defaults, then overlay keys present in the active ini.
    ApplyIniOffsetsRes();
    if (g_iniActivePath[0]) ApplyIniOffsetsFile(g_iniActivePath);
    PinLog("ini loaded retail(u=0x%lX svc=0x%lX region=0x%lX sig=0x%lX) forever(u=0x%lX svc=0x%lX region=0x%lX sig=0x%lX)",
           (unsigned long)g_offRetail.uncensor_rva, (unsigned long)g_offRetail.svc_rva,
           (unsigned long)g_offRetail.region_rva, (unsigned long)g_offRetail.sig_rva,
           (unsigned long)g_offForever.uncensor_rva, (unsigned long)g_offForever.svc_rva,
           (unsigned long)g_offForever.region_rva, (unsigned long)g_offForever.sig_rva);
    PinLog("ini clients classic_era=%d anniversary=%d classic=%d (1=configured)",
           OffReady(&g_offClassicEra), OffReady(&g_offAnniversary),
           OffReady(&g_offClassic));
}

// ---- First-run offset auto-scan ----
// Capture RVAs from a running client (its .text is decrypted at the login
// screen) and write them back to the ini. Detection matches tools/scan_offsets.py:
//   overrideArchive string -> LEA ref -> sete bl + store bl
//   region: tiny getter returning 5 (mov eax,[rip]; ret) with direct callers
//   svc_value_off: overrideArchive name in the service object + the 1.0/1/1 fields after it
typedef struct { DWORD va, size; } PeSection;

// ---- PE image header parsing and validation ----
// Shared by scanning and offset verification. The Windows loader / client
// rewrites a few mapped header fields (Machine, SizeOfHeaders,
// NumberOfRvaAndSizes, etc.), so parsing a memory image does not require
// those fields to match disk; comparing "is this memory image the exe on
// disk" only looks at stable fields and the mapping columns of the section table.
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
// Parse PE32+ headers and section table; mapped=TRUE for an in-process image
// (some fields may have been rewritten).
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
// In-memory image vs exe on disk: compare only stable fields and the mapping
// columns of the section table.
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
// Code section: executable, readable, not writable.
static BOOL PeSecCode(const IMAGE_SECTION_HEADER *s) {
    return s && (s->Characteristics & (IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE)) ==
                (IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ);
}
// Data section: readable, writable, not executable.
static BOOL PeSecData(const IMAGE_SECTION_HEADER *s) {
    return s && (s->Characteristics & (IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE)) ==
                (IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE);
}
// Readable, non-executable data section (string literals may live in .rdata/.data/.rodata).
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

// [rva, rva+len) in a writable PE section: 1 yes, 0 no, -1 headers unreadable.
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

#define CT_CAP (1u << 22)
// voff must be in [SVC_VOFF_MIN, SVC_VOFF_MAX], 4-byte aligned, and the qword
// before it must point to a "1"/"0" literal (string-view slot). Anything else
// is a fake offset (stale ini or neighbouring look-alike data).
static BOOL SvcValueOffUsable(HANDLE h, ULONG_PTR obj, DWORD voff) {
    if (!obj || voff < SVC_VOFF_MIN || voff > SVC_VOFF_MAX || (voff & 3)) return FALSE;
    ULONGLONG p = 0;
    if (!ReadProcessMemory(h, (PVOID)(obj + voff - 8), &p, 8, NULL)) return FALSE;
    if (p < 0x10000ULL || p >= 0x0001000000000000ULL) return FALSE;
    char sb[2] = {0, 0};
    if (!ReadProcessMemory(h, (PVOID)(ULONG_PTR)p, sb, 2, NULL)) return FALSE;
    return sb[1] == 0 && (sb[0] == '1' || sb[0] == '0');
}
// Effective triple offset for reads/writes: validated under fullViews, falling
// back to the default on a fake value.
static DWORD SvcEffectiveValueOff(HANDLE h, ULONGLONG svcObj, DWORD voff, BOOL fullViews) {
    if (!voff) voff = DEFAULT_SVC_VALUE_OFF;
    if (fullViews && svcObj && !SvcValueOffUsable(h, (ULONG_PTR)svcObj, voff))
        return DEFAULT_SVC_VALUE_OFF;
    return voff;
}
static SIZE_T ReadObjPrefix(HANDLE h, ULONGLONG addr, BYTE *buf, SIZE_T cap);
static BOOL ObjHasName(HANDLE h, const BYTE *buf, SIZE_T got);
// Configured-offset consistency check (same rules as the scan, no full scan):
//   sig_rva holds sete bl (0F 94 C3) in an executable read-only section; within
//   the previous 0x400 bytes there is a RIP-relative LEA referencing the
//   "overrideArchive" string;
//   within the next 0x200 bytes a mov [rip+disp32], bl (88 1D) writes to
//   uncensor_rva, which is in a writable non-executable section whose current
//   default byte can only be 0 or 1;
//   svc_rva must equal uncensor_rva - 0xB8, 8-byte aligned, also writable;
//   when diskPe is given (parsed disk exe), the memory image must match it on
//   stable fields and the section table.
// Guards against a half-stale ini (signature still matches while uncensor/svc
// are stale values) or rewritten PE headers writing to the wrong address.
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
    // A RIP-relative LEA to the "overrideArchive" string is required within
    // the 0x400 bytes before the signature.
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
// Candidate acceptance: signature in an executable read-only section, store
// target in a writable non-executable section, and the current default byte 0/1.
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
        SIZE_T got = ReadObjPrefix(h, svcPtr, obj, sizeof(obj));
        if (got >= 0x18 && ObjHasName(h, obj, got)) {
            DWORD namePos = 0;
            DWORD start = SVC_VOFF_MIN;
            if (MemFind(obj, (DWORD)got, "overrideArchive", &namePos) &&
                namePos + 15 > start)
                start = namePos + 15;  // the default-value field follows the name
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
            if (cand && !multi) svcValueOff = cand;
            if (!svcValueOff) {
                BYTE tb[12];
                SIZE_T tg = ReadObjPrefix(h, (ULONGLONG)(ULONG_PTR)svcPtr + DEFAULT_SVC_VALUE_OFF, tb, sizeof(tb));
                DWORD probe[3] = {0};
                if (tg == sizeof(tb)) memcpy(probe, tb, sizeof(probe));
                (void)probe;  // name confirmed; SvcNormalize re-validates the triple before writing
                // Fallback when the object prefix was cut at a page boundary.
                svcValueOff = DEFAULT_SVC_VALUE_OFF;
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
    return out->uncensor_rva && out->sig_rva && out->svc_value_off;
}

// Read a recorded field: prefer the last successful save for this client, then
// the startup source, then the embedded ini.
static BOOL ReadRecordedKey(ClientKind kind, const wchar_t *key, wchar_t *out, DWORD cap) {
    const wchar_t *sec = SectionForKind(kind);
    if (!sec || !out || !cap) return FALSE;
    const wchar_t *ini = InterlockedCompareExchangePointer(&g_savedIniPath[kind], NULL, NULL);
    if (!ini) ini = g_iniActivePath;
    BOOL ok = FALSE;
    if (ini[0]) ok = IniGetString(ini, sec, key, out, cap);
    if (!ok) ok = IniGetString(NULL, sec, key, out, cap);
    return ok;
}
// Both fields must be present for a complete build record. When the signature
// check passes the client is the recorded build, so the log reuses version and
// sha256 instead of hashing Wow.exe (100+ MB) again during the startup window.
static BOOL ReadRecordedBuild(ClientKind kind, wchar_t *ver, DWORD vcap, wchar_t *sha, DWORD scap) {
    if (!sha || !scap) return FALSE;
    return ReadRecordedKey(kind, L"version", ver, vcap) && ReadRecordedKey(kind, L"sha256", sha, scap);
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
    // Prefer the install root .build.info: the Version!STRING:0 field is e.g. 12.1.7.71319.
    // A shared install may have one row per product, so pick the row matching this
    // client's Product instead of blindly taking the first data row.
    // Only SaveOffsets calls this, to fill ini comment lines; startup never reads it.
    {
        wchar_t root[1200];
        wcsncpy(root, path, 1199);
        root[1199] = 0;
        wchar_t *p = wcsrchr(root, L'\\');
        if (p) *p = 0;  // strip Wow.exe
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
                    // Count empty columns manually: strtok skips them and shifts indices.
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
                            // In a multi-product install, skip rows for other products;
                            // never write another client's version.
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

static BOOL SaveOffsetsTo(const wchar_t *ini, const wchar_t *sec, const ClientMeta *meta,
                          const ClientOffsets *o, const wchar_t *exePath) {
    if (!ini || !ini[0] || !sec || !meta) return FALSE;

    wchar_t ver[64] = L"?";
    wchar_t sha[80] = L"?";
    if (exePath && exePath[0]) {
        GetExeVersion(exePath, ver, 64);
        GetExeSha256(exePath, sha, 80);
    }

    wchar_t blockW[2048];
    _snwprintf(blockW, 2048,
        L"[%ls]\n; %ls %ls (%ls)\nversion = %ls\nsha256  = %ls\n"
        L"uncensor_rva = 0x%lX\nsvc_rva      = 0x%lX\nregion_rva   = 0x%lX\nsig_rva      = 0x%lX\nsvc_value_off = 0x%lX\n\n",
        sec, meta->label, meta->dir, meta->product, ver, sha,
        (unsigned long)o->uncensor_rva, (unsigned long)o->svc_rva,
        (unsigned long)o->region_rva, (unsigned long)o->sig_rva,
        (unsigned long)o->svc_value_off);
    char block[4096];
    int bl = WideCharToMultiByte(CP_UTF8, 0, blockW, -1, block, sizeof(block), NULL, NULL);
    if (bl <= 1) return FALSE;
    bl--;  // drop NUL

    char header[64];
    _snprintf(header, sizeof(header), "[%ls]", sec);
    size_t hl = strlen(header);

    char *data = NULL;
    size_t len = 0;
    FILE *f = _wfopen(ini, L"rb");
    if (!f) {
        // A missing file is fine (first save); an existing but unreadable file
        // must not be replaced with a partial config.
        if (GetFileAttributesW(ini) != INVALID_FILE_ATTRIBUTES) {
            PinLogW(L"ini save read failed path=%ls", ini);
            return FALSE;
        }
    } else {
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (sz < 0) {
            fclose(f);
            PinLogW(L"ini save read failed path=%ls", ini);
            return FALSE;
        }
        if (sz > 0) {
            data = (char*)malloc((size_t)sz + 1);
            if (!data || fread(data, 1, (size_t)sz, f) != (size_t)sz) {
                free(data);
                fclose(f);
                PinLogW(L"ini save read failed path=%ls", ini);
                return FALSE;
            }
            len = (size_t)sz;
            data[len] = 0;
        }
        fclose(f);
    }
    size_t base = (len >= 3 && (unsigned char)data[0] == 0xEF &&
                   (unsigned char)data[1] == 0xBB && (unsigned char)data[2] == 0xBF) ? 3 : 0;
    size_t found = (size_t)-1;
    for (size_t i = base; i + hl <= len; i++) {
        if ((i == base || data[i - 1] == '\n') && memcmp(data + i, header, hl) == 0 &&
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

    wchar_t tmp[1280];
    // Include the PID so multiple instances never race on the same temp file.
    _snwprintf(tmp, 1280, L"%ls.%lu.tmp", ini, (unsigned long)GetCurrentProcessId());
    FILE *w = _wfopen(tmp, L"wb");
    if (!w) {
        PinLogW(L"ini save open failed path=%ls", tmp);
        free(data);
        return FALSE;
    }
    BOOL ok = TRUE;
    if (found != (size_t)-1) {
        if (fwrite(data, 1, found, w) != found) ok = FALSE;
        if (ok && fwrite(block, 1, (size_t)bl, w) != (size_t)bl) ok = FALSE;
        if (ok && fwrite(data + blockEnd, 1, len - blockEnd, w) != len - blockEnd) ok = FALSE;
    } else {
        if (data && len) {
            if (fwrite(data, 1, len, w) != len) ok = FALSE;
            if (ok && data[len - 1] != '\n') fputc('\n', w);
            if (ok) fputc('\n', w);
        }
        if (ok && fwrite(block, 1, (size_t)bl, w) != (size_t)bl) ok = FALSE;
    }
    if (fclose(w) != 0) ok = FALSE;
    if (ok) {
        if (!MoveFileExW(tmp, ini, MOVEFILE_REPLACE_EXISTING)) {
            PinLogW(L"ini save replace failed path=%ls", ini);
            ok = FALSE;
        }
    } else {
        PinLogW(L"ini save write failed path=%ls", tmp);
    }
    if (!ok) DeleteFileW(tmp);
    free(data);
    if (ok) PinLogW(L"ini saved section=%ls", sec);
    return ok;
}

static BOOL SaveOffsets(ClientKind k, const ClientOffsets *o, const wchar_t *exePath) {
    const wchar_t *sec = SectionForKind(k);
    const ClientMeta *meta = MetaForKind(k);
    if (!sec || !meta) return FALSE;
    ResolveIniSources();
    if (!g_iniCachePath[0] || !SaveOffsetsTo(g_iniCachePath, sec, meta, o, exePath)) return FALSE;
    InterlockedExchangePointer(&g_savedIniPath[k], g_iniCachePath);
    return TRUE;
}

// Rescan and write the ini back; TRUE on success.
// Waiting for .text decryption is not gated by a fixed number of seconds: the
// decryption time varies by machine (measured 0.3-4.5 s), so retry while the
// process is still inside its startup/patch window until the scan succeeds,
// the process exits or the window ends.
static BOOL ScanAndSaveOffsets(HANDLE h, BYTE *base, ClientKind kind, const wchar_t *path, BOOL havePath, ClientOffsets *off, BOOL *saved, ULONGLONG procStartFt) {
    ClientOffsets sc = { 0 };
    BOOL scanOk = FALSE;
    if (saved) *saved = FALSE;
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
        // Processes past the window (.text long decrypted) get a single attempt;
        // inside the window keep retrying while it decrypts.
        ULONGLONG age = procStartFt ? ProcAgeMsFromFt(procStartFt) : GetTickCount64() - waitTick;
        if (age >= PATCH_ACTIVE_MS) break;
        Sleep(100);
    }
    if (scanOk) {
        *off = sc;
        BOOL sv = SaveOffsets(kind, &sc, havePath ? path : NULL);
        if (saved) *saved = sv;
        PinLog("scan result kind=%d saved=%d", (int)kind, (int)sv);
    }
    return scanOk;
}

// ---- Harmonize runtime: default-byte lock and service object ----
// Pin the overrideArchive default byte. At about +759 ms the registration code
// writes the CVar default according to the region (1 on CN, 0 elsewhere). The
// code section is Warden-protected, so we can only blind-write the .data default
// byte during that window. StartupService reads it right away, only a few calls
// later, and the client bakes the material state into the service object in the
// same window (writing later is too late and causes missing pieces in practice).
// Observer polling cannot win the 1~2 us store-read window, so a single thread
// blind-writes the byte continuously. Region is never touched.
#define PIN_WRITERS 2

// Direct ntdll call: the kernel32 WriteProcessMemory wrapper does parameter
// checks, and this is the hot path.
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

typedef struct { DWORD pid; DWORD rva; BYTE *base; ULONGLONG endTick; ULONGLONG fullEndTick; } PinArg;

// Find a standalone NUL-terminated literal of `want` near `nearPtr`. The game
// interns the "0"/"1" strings in one pool (about 0x88 apart in practice).
// Returns 0 if nothing is found; the caller can allocate its own literal.
static ULONGLONG FindLiteral(HANDLE h, ULONGLONG nearPtr, char want) {
    if (!nearPtr) return 0;
    ULONGLONG start = (nearPtr > 0x2000) ? nearPtr - 0x2000 : 0x10000;
    BYTE win[0x4000];
    SIZE_T got = 0;
    if (!ReadProcessMemory(h, (BYTE*)(ULONG_PTR)start, win, sizeof(win), &got) || got < 16) return 0;
    ULONGLONG best = 0, bestDist = ~0ULL;
    for (SIZE_T i = 0; i + 16 <= got; i++) {
        if (win[i] != (BYTE)want) continue;
        BOOL ok = TRUE;
        for (int k = 1; k < 16; k++) { if (win[i + k]) { ok = FALSE; break; } }
        if (!ok) continue;
        if (i > 0 && win[i - 1] != 0) continue;  // must be the start of the literal
        ULONGLONG addr = start + i;
        ULONGLONG dist = (addr < nearPtr) ? nearPtr - addr : addr - nearPtr;
        if (dist < bestDist) { bestDist = dist; best = addr; }
    }
    return best;
}

static BOOL IsIdentByte(BYTE b) {
    return (b >= 'A' && b <= 'Z') || (b >= 'a' && b <= 'z') ||
           (b >= '0' && b <= '9') || b == '_';
}
// Read an object prefix; if it crosses into an unmapped page, retry up to the
// end of the committed region instead of failing the whole 0x400 read.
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
// Find overrideArchive anywhere in the first 0x400 bytes (with identifier
// boundaries), and follow out-of-line string pointers in the first 0x200.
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
// Failure detail codes (2..7 are skip reasons shown on the status line).
#define ANTI_DETAIL_NO_OBJECT 9
#define ANTI_DETAIL_NAME      10
#define ANTI_DETAIL_BOOL_PAIR 11
#define ANTI_DETAIL_TRIPLE    12
#define ANTI_DETAIL_READ      13
#define ANTI_DETAIL_DEFAULT   14
#define ANTI_DETAIL_CVAR      15

// Confirm a real service object via the "overrideArchive" name; the global
// pointer can be transiently non-zero early in startup.
// why != NULL receives a failure detail code (missing / name mismatch / read).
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

// Make the service object report 1 consistently across its string, float and
// integer views:
//   Retail/Forever: string slots (+0x08/+0x50/+0x118/+0x160) are repointed to a
//   shared "1" literal (contents never modified); +0x10 is the float view
//   (1.0f), +0x14/+0x18 are integers.
//   Classic-family objects store pointers at +0x10/+0x18, so only the value
//   triple at +voff (float/int/int) is written for them.
// Returns 0 on success; otherwise an ANTI_DETAIL_* code describing which
// validation step stopped it, so the status line/log can say why.
static int SvcNormalizeObject(HANDLE h, ULONGLONG svcObj, DWORD voff, ULONGLONG *oneStr,
                              BOOL fullViews) {
    SIZE_T written = 0, got = 0;
    if (!svcObj) return ANTI_DETAIL_NO_OBJECT;
    // Pre-filled offsets can start the writer before the service object exists.
    // Validate that +voff holds a value triple (0.0/0/0 or 1.0/1/1) before
    // writing; a wrong object can contain pointers there (5.5.4 crash at 1 s).
    if (!voff) voff = DEFAULT_SVC_VALUE_OFF;
    // fullViews (12.x): a fake voff from an old ini (neighbouring look-alike
    // triple) falls back to the default 0x120; if neither passes the layout
    // check, skip instead of writing elsewhere.
    if (fullViews && !SvcValueOffUsable(h, (ULONG_PTR)svcObj, voff)) {
        if (!SvcValueOffUsable(h, (ULONG_PTR)svcObj, DEFAULT_SVC_VALUE_OFF))
            return ANTI_DETAIL_TRIPLE;
        voff = DEFAULT_SVC_VALUE_OFF;
    }
    DWORD cur[3] = {0};
    BYTE *curPtr = (BYTE*)(ULONG_PTR)svcObj + voff;
    BOOL tripleRead = ReadProcessMemory(h, curPtr, cur, sizeof(cur), &got) && got == sizeof(cur);
    if (!tripleRead) {
        BYTE tmp[12];
        SIZE_T g2 = ReadObjPrefix(h, (ULONGLONG)(ULONG_PTR)curPtr, tmp, sizeof(tmp));
        if (g2 == sizeof(tmp)) { memcpy(cur, tmp, sizeof(cur)); tripleRead = TRUE; }
    }
    if (!tripleRead) return ANTI_DETAIL_READ;
    BOOL atZero = (cur[0] == 0 && cur[1] == 0 && cur[2] == 0);
    BOOL atOne = (cur[0] == 0x3F800000 && cur[1] == 1 && cur[2] == 1);
    if (!atZero && !atOne) return ANTI_DETAIL_TRIPLE;
    DWORD oneInt = 1;
    DWORD oneFloat = 0x3F800000;  // 1.0f
    if (fullViews) {
        if (!*oneStr) {
            ULONGLONG anchor = 0;
            const DWORD slots[4] = { 0x08, 0x50, 0x118, 0x160 };
            for (int i = 0; i < 4 && !*oneStr; i++) {
                ULONGLONG q = 0;
                if (ReadProcessMemory(h, (BYTE*)(ULONG_PTR)svcObj + slots[i], &q, 8, NULL) && q) {
                    BYTE sb = 0;
                    if (ReadProcessMemory(h, (BYTE*)(ULONG_PTR)q, &sb, 1, NULL)) {
                        if (sb == '1') *oneStr = q;
                        else if (sb == '0' && !anchor) anchor = q;
                    }
                }
            }
            if (!*oneStr) *oneStr = FindLiteral(h, anchor, '1');
            if (!*oneStr && anchor) {
                BYTE *p = (BYTE*)VirtualAllocEx(h, NULL, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
                const char o[2] = { '1', 0 };
                if (p && WriteProcessMemory(h, p, o, 2, &written)) *oneStr = (ULONGLONG)(ULONG_PTR)p;
            }
        }
        if (*oneStr) {
            const DWORD slots[4] = { 0x08, 0x50, 0x118, 0x160 };
            for (int i = 0; i < 4; i++)
                WriteProcessMemory(h, (BYTE*)(ULONG_PTR)svcObj + slots[i], oneStr, 8, &written);
        }
        WriteProcessMemory(h, (BYTE*)(ULONG_PTR)svcObj + 0x10, &oneFloat, 4, &written);
        WriteProcessMemory(h, (BYTE*)(ULONG_PTR)svcObj + 0x14, &oneInt, 4, &written);
        WriteProcessMemory(h, (BYTE*)(ULONG_PTR)svcObj + 0x18, &oneInt, 4, &written);
    }
    WriteProcessMemory(h, (BYTE*)(ULONG_PTR)svcObj + voff, &oneFloat, 4, &written);
    WriteProcessMemory(h, (BYTE*)(ULONG_PTR)svcObj + voff + 4, &oneInt, 4, &written);
    WriteProcessMemory(h, (BYTE*)(ULONG_PTR)svcObj + voff + 8, &oneInt, 4, &written);
    return 0;
}

static int SvcNormalize(HANDLE h, BYTE *base, DWORD svcRva, DWORD voff, ULONGLONG *oneStr, BOOL fullViews) {
    int why = 0;
    ULONGLONG svcObj = RealSvcPtrEx(h, base, svcRva, &why);
    if (!svcObj) return why;
    return SvcNormalizeObject(h, svcObj, voff, oneStr, fullViews);
}

// Helper thread: joins the byte race as a second writer during the first
// 10 seconds (better odds of winning the store-read gap), then follows the
// same 50 ms low-frequency tail.
// Normal priority; it does not steal CPU from the game.
static DWORD WINAPI HarmonizeWriter(LPVOID param) {
    PinArg *a = (PinArg*)param;
    HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION | SYNCHRONIZE, FALSE, a->pid);
    if (h) {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
        unsigned char one = 1;
        LONG fails = 0;
        LONG iters = 0;
        while (g_thrRunning && GetTickCount64() < a->endTick) {
            if (WriteFast(h, a->base + a->rva, &one, 1)) {
                fails = 0;
                if (GetTickCount64() >= a->fullEndTick) {
                    if (WaitForSingleObject(h, 0) == WAIT_OBJECT_0) break;
                    Sleep(50);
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

static void PostToast(int id);
static void ShowIniSaveWarn(void);
static void ShowFeedbackMenu(void);
static DWORD WINAPI HarmonizePinThreadBody(DWORD pid);

// Resolve the client type through a limited handle, so the status line has a
// readable result even when the pin thread cannot get full access.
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

// The pin thread failed before it could obtain a full-access process handle
// (typically the game runs as administrator while this tool does not). Log the
// stage and error code, and surface the reason on the status line instead of
// leaving it at "Game running".
static void PinMarkAccessFail(DWORD pid, const char *stage, DWORD err) {
    wchar_t path[1024] = L"";
    BOOL havePath = FALSE;
    ClientKind kind = ResolvePinKind(pid, path, 1024, &havePath);
    // q=1 means the process is alive and limited queries work; only the
    // full-access handle was denied (a classic elevation problem).
    PinLog("pin %s fail pid=%lu err=%lu q=%d", stage, (unsigned long)pid, (unsigned long)err, havePath ? 1 : 0);
    LogMsg(L"PID %lu: cannot access the game process (error %lu). Close the game and this tool, then right-click this tool and choose Run as administrator.",
           (unsigned long)pid, (unsigned long)err);
    if (err == ERROR_ACCESS_DENIED) {
        static LONG lastAdminPid = 0;
        LONG oldPid = InterlockedExchange(&lastAdminPid, (LONG)pid);
        if ((DWORD)oldPid != pid) PostToast(TOAST_ADMIN_REQUIRED);
    }
    VerifyUpdate(pid, (int)kind, 2, 7, 4, 4);
}

// Single exit point for the pin thread: release the dedupe record's active
// flag. Failed threads keep their record; the watchdog retries them on the
// PIN_RETRY_MS throttle instead of skipping the process for its lifetime.
static DWORD WINAPI HarmonizePinThread(LPVOID param) {
    DWORD pid = (DWORD)(ULONG_PTR)param;
    PinLog("--- PID %lu ---", (unsigned long)pid);
    DWORD r = HarmonizePinThreadBody(pid);
    EnterCriticalSection(&g_pinCS);
    for (int i = 0; i < g_pinN; i++) {
        if (g_pinPids[i].pid == pid) { g_pinPids[i].active = FALSE; break; }
    }
    LeaveCriticalSection(&g_pinCS);
    PinLog("--- END %lu ---", (unsigned long)pid);
    return r;
}

static DWORD WINAPI HarmonizePinThreadBody(DWORD pid) {
    ULONGLONG ct = GetProcStartTime(pid);
    // Wait for the main module mapping: module appears / process exits / patch
    // window ends are the bounds, not a fixed number of seconds.
    BYTE *base = NULL;
    HANDLE hWait = OpenProcess(SYNCHRONIZE, FALSE, pid);
    while (!base) {
        base = FindWowModuleBase(pid);
        if (base) break;
        if (!hWait) break;  // process exited or cannot be synced; use the failure path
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
    PinLogW(L"pin exe=%ls pid=%lu", havePath ? path : L"?", (unsigned long)pid);
    VerifyUpdate(pid, (int)kind, 0, 0, 0, 0);  // register type while checks are pending
    const ClientOffsets *off = OffForKind(kind);
    if (!off) {
        // Unknown install directory: skip instead of risking a null deref.
        PinLog("skip unknown client pid=%lu", (unsigned long)pid);
        VerifyUpdate(pid, (int)kind, 2, 4, 4, 4);
        CloseHandle(h);
        return 0;
    }
    // Empty offsets: first run. Scan the running client and save to the ini.
    if (!OffReady(off)) {
        PinLog("scan begin kind=%d pid=%lu", (int)kind, (unsigned long)pid);
        // .text is encrypted early in startup, so a scan right after pinning
        // fails; ScanAndSaveOffsets retries within the patch window until .text
        // is decrypted and the registration code and service object are ready.
        BOOL saved = FALSE;
        BOOL scanOk = ScanAndSaveOffsets(h, base, kind, path, havePath, (ClientOffsets*)off, &saved, ct);
        if (!scanOk) {
            PinLog("scan failed kind=%d pid=%lu", (int)kind, (unsigned long)pid);
            LogMsg(L"Offset scan failed. Make sure the game reached the login screen and try again.");
            VerifyUpdate(pid, (int)kind, 2, 6, 4, 4);
            CloseHandle(h);
            return 0;
        }
        if (saved) {
            PinLog("scan saved kind=%d", (int)kind);
            LogMsg(L"Client offsets captured. Please exit the game normally and start it again.");
            PostToast(TOAST_OFFSETS_CAPTURED);
            VerifyUpdate(pid, (int)kind, 2, 2, 4, 4);
            PinMarkRestart(pid);
            CloseHandle(h);
            return 0;
        }
        // Scan succeeded but the ini is not writable (read-only folder or file):
        // use the new offsets for this session.
        PinLog("scan unsaved kind=%d pid=%lu", (int)kind, (unsigned long)pid);
        LogMsg(L"Client offsets captured, but the settings could not be written; using them for this session.");
        ShowIniSaveWarn();
    }
    DWORD rva = off->uncensor_rva;
    // Version guard: the registration code must contain sete bl (0F 94 C3), a
    // RIP-relative LEA to "overrideArchive", and the default-value store target
    // / svc slot must pair with the uncensor and svc RVAs recorded in the ini
    // (see VerifyConfiguredOffsets). .text is encrypted early in startup; the
    // decryption time varies by machine (measured 0.3-4.5 s): do not judge expiry
    // by a fixed number of seconds. Wait until the signature is actually
    // readable: readable and consistent -> use it; readable but inconsistent ->
    // stale offsets, rescan; wait only gives up on process exit or when the
    // patch window ends.
    {
        DWORD sigRva = off->sig_rva;
        BOOL ok = FALSE, sigOk = FALSE;
        ULONGLONG waitStart = GetTickCount64();
        // Parse the disk exe once and compare against the mapped headers (stable
        // fields / section table) inside the loop.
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
            // Stale offsets: rescan and write the ini back.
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
                LogMsg(L"PID %lu: unsupported client version, skipped", (unsigned long)pid);
                VerifyUpdate(pid, (int)kind, 2, 4, 4, 4);
                CloseHandle(h);
                return 0;
            }
            if (saved) {
                PinLog("rescan saved kind=%d (build changed)", (int)kind);
                LogMsg(L"Client updated; offsets re-captured. Please exit the game normally and start it again.");
                PostToast(TOAST_CLIENT_UPDATED);
                VerifyUpdate(pid, (int)kind, 2, 2, 4, 4);
                PinMarkRestart(pid);
                CloseHandle(h);
                return 0;
            }
            rva = off->uncensor_rva;  // continue with the freshly scanned offsets
            PinLog("rescan unsaved kind=%d pid=%lu", (int)kind, (unsigned long)pid);
            LogMsg(L"Client updated; offsets re-captured but the settings could not be written; using them for this session.");
            ShowIniSaveWarn();
        } else if (!ok) {
            // No readable signature during the whole window: either a very slow
            // .text decryption or a moved signature / stale ini of the same build.
            // .text is usually ready by now, so try one full scan to self-heal;
            // if it fails, fall through to the window-passed probe below rather
            // than misreporting an unsupported build.
            PinLog("verify wait expired pid=%lu sig=0x%lX, single rescan", (unsigned long)pid, (unsigned long)sigRva);
            BOOL saved = FALSE;
            BOOL scanOk = ScanAndSaveOffsets(h, base, kind, path, havePath, (ClientOffsets*)off, &saved, ct);
            if (scanOk) {
                rva = off->uncensor_rva;
                if (saved) {
                    PinLog("rescan saved kind=%d", (int)kind);
                    LogMsg(L"Client offsets re-captured. Please exit the game normally and start it again.");
                    PostToast(TOAST_CLIENT_UPDATED);
                    VerifyUpdate(pid, (int)kind, 2, 2, 4, 4);
                    PinMarkRestart(pid);
                    CloseHandle(h);
                    return 0;
                }
                PinLog("rescan unsaved kind=%d pid=%lu", (int)kind, (unsigned long)pid);
                LogMsg(L"Offsets re-captured but the settings could not be written; using them for this session.");
                ShowIniSaveWarn();
            } else if (WaitForSingleObject(h, 0) == WAIT_OBJECT_0) {
                PinLog("pin abort: process exited pid=%lu", (unsigned long)pid);
                CloseHandle(h);
                return 0;
            }
        }
        // Signature matches the ini record: this is the recorded build. Reuse
        // the stored version / sha256 in the log; do not recompute the hash.
        if (ok) {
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
    // Region is probed for diagnostics only; it is never pressed or gated on.
    {
        DWORD rv = 0;
        if (off->region_rva && ReadProcessMemory(h, base + off->region_rva, &rv, 4, NULL))
            PinLog("region probe=%lu pid=%lu", (unsigned long)rv, (unsigned long)pid);
    }
    ULONGLONG pinEnd, fullEnd;
    {
        FILETIME nowft; GetSystemTimeAsFileTime(&nowft);
        ULONGLONG now = ((ULONGLONG)nowft.dwHighDateTime << 32) | nowft.dwLowDateTime;
        ULONGLONG ageMs = ct ? (now - ct) / 10000 : 0;
        PinLog("pin start pid=%lu rva=0x%lX delta=%lldms", (unsigned long)pid, (unsigned long)rva, ct ? (long long)ageMs : -1LL);
        // Twenty seconds after start the registration window is over; later
        // writes are pointless, so let go.
        if (ct && ageMs >= PATCH_ACTIVE_MS) {
            // Too late to write, but read the current memory to report the real state.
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
            LogMsg(L"PID %lu: patch window already passed; current state default=%d cvar=%d",
                   (unsigned long)pid, vDefault, vCvar);
            VerifyUpdate(pid, (int)kind, 1, 0, vDefault, vCvar);
            CloseHandle(h);
            return 0;
        }
        ULONGLONG tick = GetTickCount64();
        pinEnd = tick + (ct ? (PATCH_ACTIVE_MS - ageMs) : PATCH_ACTIVE_MS);
        ULONGLONG fullMs = (!ct || ageMs < PATCH_FULL_MS)
                               ? (ct ? PATCH_FULL_MS - ageMs : PATCH_FULL_MS) : 0;
        fullEnd = tick + fullMs;
    }
    // Write-time address guard: the default byte and the service-object pointer
    // slot must be in writable PE sections. Unknown headers fail open.
    int uW = RvaWritable(h, base, off->uncensor_rva, 1);
    int sW = off->svc_rva ? RvaWritable(h, base, off->svc_rva, (DWORD)sizeof(ULONGLONG)) : 1;
    // The target byte itself must be the overrideArchive boolean default byte:
    // its old value can only be 0 or 1. If the stored offsets are stale or point
    // elsewhere, do not write; rescan below, and skip the client if it still
    // fails after the rescan.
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
            LogMsg(L"Offset validation failed. Make sure the game reached the login screen and try again.");
            VerifyUpdate(pid, (int)kind, 2, 6, 4, 4);
            CloseHandle(h);
            return 0;
        }
        if (saved) {
            LogMsg(L"Client offsets captured. Please exit the game normally and start it again.");
            PostToast(TOAST_OFFSETS_CAPTURED);
            VerifyUpdate(pid, (int)kind, 2, 2, 4, 4);
            PinMarkRestart(pid);
            CloseHandle(h);
            return 0;
        }
        rva = off->uncensor_rva;  // continue with the freshly scanned offsets
        PinLog("guard rescan unsaved pid=%lu", (unsigned long)pid);
        LogMsg(L"Offset validation failed; offsets re-captured but the settings could not be written; using them for this session.");
        ShowIniSaveWarn();
    }
    // After a rescan (or if the first check was bypassed), the value must still
    // be 0/1 before writing.
    oldDefaultByte = 0xFF;
    if (!ReadProcessMemory(h, base + rva, &oldDefaultByte, 1, NULL) ||
        (oldDefaultByte != 0 && oldDefaultByte != 1)) {
        PinLog("default guard fail pid=%lu rva=0x%lX value=0x%02X", (unsigned long)pid,
               (unsigned long)rva, (unsigned)oldDefaultByte);
        LogMsg(L"PID %lu: default-value offset validation failed; skipped this client", (unsigned long)pid);
        VerifyUpdate(pid, (int)kind, 2, 4, 4, 4);
        CloseHandle(h);
        return 0;
    }
    VerifyUpdate(pid, (int)kind, 1, 0, 0, 0);
    for (int i = 1; i < PIN_WRITERS; i++) {
        PinArg *a = (PinArg*)malloc(sizeof(PinArg));
        if (!a) break;
        a->pid = pid; a->rva = rva; a->base = base; a->endTick = pinEnd;
        a->fullEndTick = fullEnd;
        HANDLE t = CreateThread(NULL, 0, HarmonizeWriter, a, 0, NULL);
        if (t) CloseHandle(t); else free(a);
    }
    // Keep HIGHEST: TIME_CRITICAL (priority 15) starves system service threads
    // (12-13) and freezes the machine with several clients; HIGHEST (10) is
    // already above the game threads' normal priority and wins enough slices.
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    unsigned char one = 1;
    LONG writes = 0;
    LONG fails = 0;
    ULONGLONG oneStr = 0;
    // Only Retail/Forever use the full service-object view layout. Classic-family
    // objects store pointers at +0x10/+0x18, so only the value triple is written.
    BOOL fullViews = (kind == CK_RETAIL || kind == CK_FOREVER);
    // Main thread: full-speed blind write of the default byte during the first
    // 10 seconds (the helper joins as a second writer), then a 50 ms
    // low-frequency tail for the remaining 10 seconds. Region is never
    // touched. Observer polling cannot win the 1~2 us store-read window.
    while (g_thrRunning && GetTickCount64() < pinEnd) {
        if (WriteFast(h, base + rva, &one, 1)) {
            fails = 0;
            writes++;
            ULONGLONG now = GetTickCount64();
            if (now < fullEnd) {
                if ((writes & 0xFF) == 0)
                    SvcNormalize(h, base, off->svc_rva, off->svc_value_off, &oneStr, fullViews);
                if ((writes & 0xFFF) == 0 && WaitForSingleObject(h, 0) == WAIT_OBJECT_0) break;
            } else {
                SvcNormalize(h, base, off->svc_rva, off->svc_value_off, &oneStr, fullViews);
                if (WaitForSingleObject(h, 0) == WAIT_OBJECT_0) break;
                Sleep(50);
            }
        } else if (++fails > 64) {
            break;  // target exited or is inaccessible; stop spinning
        }
    }
    int antiDetail = SvcNormalize(h, base, off->svc_rva, off->svc_value_off, &oneStr, fullViews);
    // Read back: default byte and the service-object value triple.
    DWORD voff = off->svc_value_off ? off->svc_value_off : DEFAULT_SVC_VALUE_OFF;
    int vDefault = 3, vCvar = 3;
    unsigned char db = 0;
    if (ReadProcessMemory(h, base + rva, &db, 1, NULL))
        vDefault = (db == 1) ? 1 : 2;
    DWORD cur[3] = {0};
    ULONGLONG svcObj = RealSvcPtr(h, base, off->svc_rva);
    if (svcObj) {
        SIZE_T got = 0;
        voff = SvcEffectiveValueOff(h, svcObj, voff, fullViews);
        if (ReadProcessMemory(h, (BYTE*)(ULONG_PTR)svcObj + voff, cur, sizeof(cur), &got) && got == sizeof(cur))
            vCvar = (cur[0] == 0x3F800000 && cur[1] == 1 && cur[2] == 1) ? 1 : 2;
    }
    int antiCode = 0;
    if (vDefault == 2) antiCode = ANTI_DETAIL_DEFAULT;
    else if (vCvar == 2) antiCode = antiDetail ? antiDetail : ANTI_DETAIL_CVAR;
    else if (vCvar == 3) antiCode = antiDetail ? antiDetail : ANTI_DETAIL_READ;
    else if (vDefault == 3) antiCode = ANTI_DETAIL_READ;
    PinLog("verify pid=%lu default=%d cvar=%d val=%lu/%lu/%lu detail=%d",
           (unsigned long)pid, vDefault, vCvar, cur[0], cur[1], cur[2], antiCode);
    VerifyUpdate(pid, (int)kind, 1, antiCode, vDefault, vCvar);
    if (writes > 0) {
        if (vDefault == 1 && vCvar == 1)
            LogMsg(L"Harmonized: overrideArchive verified (PID %lu, %ld writes, rva 0x%lX)", (unsigned long)pid, writes, (unsigned long)rva);
        else
            LogMsg(L"Harmonized: written, read-back failed (PID %lu, default=%d cvar=%d)", (unsigned long)pid, vDefault, vCvar);
    }
    CloseHandle(h);
    return 0;
}

// Keep only dedup records for Wow processes that are still running (and whose
// pid was not reused). Older builds pruned by live pids; switching to an
// "oldest first" eviction pushed still-running clients out of the table, the
// watchdog re-pinned them and stacked write threads that never exit.
// Do not use a process-name snapshot for liveness: a transient snapshot failure
// would be mistaken for all clients exiting.
static void PrunePinPids(void) {
    EnterCriticalSection(&g_pinCS);
    int w = 0;
    for (int i = 0; i < g_pinN; i++) {
        BOOL keep = TRUE;
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, g_pinPids[i].pid);
        if (!h) {
            // ERROR_INVALID_PARAMETER = pid is gone; other failures (access/transient) keep the record
            if (GetLastError() == ERROR_INVALID_PARAMETER) keep = FALSE;
        } else {
            FILETIME ct, et, kt, ut;
            if (GetProcessTimes(h, &ct, &et, &kt, &ut)) {
                ULONGLONG st = ((ULONGLONG)ct.dwHighDateTime << 32) | ct.dwLowDateTime;
                if (st != g_pinPids[i].start) keep = FALSE;  // pid was reused by a new process
            }
            CloseHandle(h);
        }
        if (keep) g_pinPids[w++] = g_pinPids[i];
    }
    g_pinN = w;
    LeaveCriticalSection(&g_pinCS);
}

static BOOL PinOnce(DWORD pid) {
    // Dedupe by pid + process start time: a reused pid still gets pinned again.
    ULONGLONG st = GetProcStartTime(pid);
    if (!st) return FALSE;  // no start time (just exited / access denied): retry next round to avoid duplicate pins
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
        // Offsets saved / client updated: the user must restart the game; do not
        // retry this process (a late retry would write past the registration window).
        if (g_pinPids[idx].needRestart) {
            LeaveCriticalSection(&g_pinCS);
            return FALSE;
        }
        // A running thread or an unexpired retry throttle: do not start another.
        if (g_pinPids[idx].active || now - g_pinPids[idx].lastTry < PIN_RETRY_MS) {
            LeaveCriticalSection(&g_pinCS);
            return FALSE;
        }
        // Past the write window: allow one read-only state probe so reopening
        // the tool can display the current state instead of "game running".
        if (!inWindow && g_pinPids[idx].probeDone) {
            LeaveCriticalSection(&g_pinCS);
            return FALSE;
        }
    } else {
        if (g_pinN >= MAX_PROC) {
            // A full table means the tracking limit is reached; never evict live
            // records, or the watchdog re-pins them and threads stack up forever.
            LeaveCriticalSection(&g_pinCS);
            return FALSE;
        }
        // A reused pid may leave a stale record behind before PrunePinPids
        // gets to it.
        for (int i = 0; i < g_pinN; i++) {
            if (g_pinPids[i].pid == pid) { g_pinPids[i] = g_pinPids[--g_pinN]; break; }
        }
        idx = g_pinN++;
        g_pinPids[idx].pid = pid;
        g_pinPids[idx].start = st;
        g_pinPids[idx].kind = -1;
        g_pinPids[idx].vDefault = 0;
        g_pinPids[idx].vCvar = 0;
        g_pinPids[idx].state = 0;
        g_pinPids[idx].code = 0;
        g_pinPids[idx].probeDone = FALSE;
        g_pinPids[idx].needRestart = FALSE;
    }
    g_pinPids[idx].active = TRUE;
    g_pinPids[idx].lastTry = now;
    if (!inWindow) g_pinPids[idx].probeDone = TRUE;  // out-of-window thread probes once
    LeaveCriticalSection(&g_pinCS);
    HANDLE t = CreateThread(NULL, 0, HarmonizePinThread, (LPVOID)(ULONG_PTR)pid, 0, NULL);
    if (t) { CloseHandle(t); return TRUE; }
    // Thread creation failed: release active so the next round can retry.
    EnterCriticalSection(&g_pinCS);
    for (int i = 0; i < g_pinN; i++)
        if (g_pinPids[i].pid == pid && g_pinPids[i].start == st) { g_pinPids[i].active = FALSE; break; }
    LeaveCriticalSection(&g_pinCS);
    return FALSE;
}

static DWORD WINAPI HarmonizeWatchThread(LPVOID unused) {
    (void)unused;
    // HIGHEST is enough; the watch thread must not use TIME_CRITICAL with the write thread or system threads starve.
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    while (g_thrRunning) {
        PrunePinPids();
        // The incremental watch only looks forward for newly appeared processes
        // (see ProcIncrementalPoll); on old systems or errors WowProcs falls
        // back to the full FindProcesses snapshot; detection latency is the same.
        if (ProcIncrementalReady()) ProcIncrementalPoll(IsWowName);
        DWORD pids[16];
        int n = WowProcs(pids, 16);
        for (int i = 0; i < n; i++) {
            PinOnce(pids[i]);
        }
        Sleep(100);  // 100 ms polling: Wow registers the default at ~759 ms, so pin fast
    }
    return 0;
}

// ---- Tray, status and window (GUI) ----

static BOOL g_inTray = FALSE;
static void TrayShow(void) { if (Shell_NotifyIconW(NIM_ADD, &g_nid)) g_inTray = TRUE; }
static void TrayHide(void) { if (Shell_NotifyIconW(NIM_DELETE, &g_nid)) g_inTray = FALSE; }
// Bring the main window back from the tray or a second launch: show, restore, focus, drop tray icon.
static void RevealMainWindow(HWND hwnd) {
    ShowWindow(hwnd, SW_SHOW);
    ShowWindow(hwnd, SW_RESTORE);
    SetForegroundWindow(hwnd);
    TrayHide();
}
// Tray hover tip carries the current status so it is visible while hidden in the tray.
static void TrayUpdateTip(const wchar_t *status) {
    wchar_t tip[ARRAYSIZE(g_nid.szTip)];
    _snwprintf(tip, ARRAYSIZE(tip) - 1, L"WoW Harmonizer " APP_VER L" - %ls", status ? status : L"");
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
// The game is only patched during the first 20 seconds after process start;
// after that the pin thread simply lets go. There is no periodic patching.
static const wchar_t *SkipText(int code) {
    if (code == 2) return L"offsets saved, restart the game";
    if (code == 4) return L"unsupported client version";
    if (code == 5) return L"patch window already passed";
    if (code == 7) return L"access denied (run as administrator)";
    if (code == 8) return L"unknown region";
    if (code == 9) return L"object not found";
    if (code == 10) return L"object name mismatch";
    if (code == 11) return L"bool pair mismatch";
    if (code == 12) return L"triple mismatch";
    if (code == 13) return L"object read failed";
    if (code == 14) return L"default byte mismatch";
    if (code == 15) return L"cvar value mismatch";
    return L"offset scan failed";
}
// Show only the newest client, one line. No transient "processing" text.
static const wchar_t kWaitText[] = L"Waiting for the game…";

// A record still belongs to the same live process only when the pid and the
// creation time match. Matching by pid alone misreads a reused pid (old process
// exited, new process took the same pid) as a second client and shows a PID for
// a single client. If the start time cannot be read, stay conservative.
static BOOL LiveRecMatches(const PinRec *r, const DWORD *livePids, int liveN) {
    for (int k = 0; k < liveN; k++) {
        if (livePids[k] != r->pid) continue;
        ULONGLONG st = GetProcStartTime(livePids[k]);
        if (!st || st == r->start) return TRUE;
    }
    return FALSE;
}
static void BuildLatestClientStatus(wchar_t *out, int cap, COLORREF *outColor, BOOL *outSettled) {
    PinRec recs[MAX_PROC];
    int nrec = 0;
    *outSettled = FALSE;
    EnterCriticalSection(&g_pinCS);
    for (int i = 0; i < g_pinN && nrec < MAX_PROC; i++) recs[nrec++] = g_pinPids[i];
    LeaveCriticalSection(&g_pinCS);
    // Only count clients that are still running; stale records must not look like multi-client.
    DWORD livePids[MAX_PROC];
    int liveN = WowProcs(livePids, MAX_PROC);
    if (liveN == 0) {
        g_gameRunning = FALSE;
        wcscpy(out, kWaitText);
        *outColor = COL_GRAY;
        return;
    }
    int validIdx[MAX_PROC];
    int valid = 0;
    for (int i = 0; i < nrec; i++) {
        if (recs[i].kind < 0 || valid >= MAX_PROC) continue;
        if (!LiveRecMatches(&recs[i], livePids, liveN)) continue;
        // Count each process once; a duplicate record must not turn one client into multi.
        BOOL dup = FALSE;
        for (int k = 0; k < valid; k++) {
            if (recs[validIdx[k]].pid == recs[i].pid && recs[validIdx[k]].start == recs[i].start) { dup = TRUE; break; }
        }
        if (!dup) validIdx[valid++] = i;
    }
    if (valid == 0) {
        wcscpy(out, L"Game running");
        *outColor = COL_GRAY;
        return;
    }
    // Newest first; with multiple clients rotate through this order.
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
    // Reset the rotation when a client joins or leaves; new PIDs show immediately.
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
    const wchar_t *label = cm ? cm->label : L"client";
    wchar_t who[96];
    if (multi) swprintf(who, 96, L"%ls (PID %lu)", label, (unsigned long)r->pid);
    else { wcsncpy(who, label, 95); who[95] = 0; }
    if (r->state == 0) {
        swprintf(out, cap, L"%ls · …", who);
        *outColor = COL_GRAY;
        return;
    }
    if (r->state == 2) {
        swprintf(out, cap, L"%ls · %ls", who, SkipText(r->code));
        *outColor = COL_ORANGE;
        return;
    }
    int a = r->vDefault, b = r->vCvar;
    if (a == 1 && b == 1) {
        swprintf(out, cap, L"%ls · √", who);
        *outColor = COL_GREEN;
        *outSettled = TRUE;
    } else if ((a && b) || a == 2 || b == 2 || a == 3 || b == 3) {
        swprintf(out, cap, L"%ls · ×", who);
        *outColor = (a == 1 || b == 1 || a == 2 || b == 2) ? COL_ORANGE : COL_GRAY;
    } else {
        swprintf(out, cap, L"%ls · …", who);
        *outColor = COL_GRAY;
    }
}
static void UpdateUI(void) {
    if (!g_hwnd) return;
    static ULONGLONG probeAt = 0;
    ULONGLONG now = GetTickCount64();
    // Refresh the running-client list every second (cheap: a few processes).
    if (now - probeAt >= 1000) {
        probeAt = now;
        DWORD pids[16];
        g_gameRunning = WowProcs(pids, 16) > 0;
    }
    wchar_t statusBuf[192];
    if (!g_gameRunning) {
        g_clientSettled = FALSE;
        wcscpy(statusBuf, kWaitText);
        SetTextIfChanged(g_lblStatus, statusBuf);
        SetDot(g_dotStatus, &g_statusColor, COL_GRAY);
    } else {
        COLORREF dot = COL_GRAY;
        BOOL settled = FALSE;
        BuildLatestClientStatus(statusBuf, 192, &dot, &settled);
        if (settled) g_runOk = TRUE;
        g_clientSettled = settled;
        SetTextIfChanged(g_lblStatus, statusBuf);
        SetDot(g_dotStatus, &g_statusColor, dot);
    }
    TrayUpdateTip(statusBuf);
    if (g_closeWait && g_runOk && (!g_gameRunning || g_clientSettled)) {
        g_closeWait = FALSE;
        g_closeAt = GetTickCount64() + (ULONGLONG)CLOSE_SECONDS * 1000;
        g_closeShown = CLOSE_SECONDS;
        SetTimer(g_hwnd, TIMER_CLOSE, 200, NULL);
        InvalidateRect(g_btnStart, NULL, FALSE);
    }
}

static void OpenLogWindow(void);
// Append a key and maintain the sequence prefix; TRUE when the target sequence completes (ci = case-insensitive).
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
    DiagAppend(out, cap, &len, L"WoW Harmonizer %ls diagnostic\r\n", APP_VER);
    DiagAppend(out, cap, &len, L"time=%04u-%02u-%02u %02u:%02u:%02u patcher_pid=%lu\r\n",
               (unsigned)st.wYear, (unsigned)st.wMonth, (unsigned)st.wDay,
               (unsigned)st.wHour, (unsigned)st.wMinute, (unsigned)st.wSecond,
               (unsigned long)GetCurrentProcessId());
    DiagAppend(out, cap, &len, L"game_running=%d\r\n", (int)g_gameRunning);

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
                   L"  pid=%lu start=%llu kind=%d active=%d state=%d code=%d vDefault=%d vCvar=%d\r\n",
                   (unsigned long)r->pid, (unsigned long long)r->start, r->kind,
                   (int)r->active, r->state, r->code, r->vDefault, r->vCvar);
    }
    DiagAppend(out, cap, &len, L"offsets:\r\n");
    for (int i = 0; i < INI_SECTION_COUNT; i++) {
        const ClientOffsets *o = g_iniSections[i].off;
        DiagAppend(out, cap, &len,
                   L"  [%ls] uncensor=0x%lX sig=0x%lX svc=0x%lX region=0x%lX svc_value_off=0x%lX\r\n",
                   g_iniSections[i].sec, (unsigned long)o->uncensor_rva,
                   (unsigned long)o->sig_rva, (unsigned long)o->svc_rva,
                   (unsigned long)o->region_rva, (unsigned long)o->svc_value_off);
    }
    DiagAppend(out, cap, &len, L"--- recent log ---\r\n");
    wchar_t *log = BuildLogText();
    if (log) {
        DiagAppend(out, cap, &len, L"%ls", log);
        free(log);
    }
    return out;
}
// Dark title bar + rounded corners (Win10 1809+).
static void EnableDarkMode(void) {
    HMODULE ux = LoadLibraryW(L"uxtheme.dll");
    if (!ux) return;
    typedef int (WINAPI *SPAM)(int);
    SPAM sp = (SPAM)(void*)GetProcAddress(ux, MAKEINTRESOURCEA(135));
    if (sp) sp(2);  // ForceDark
}
static void SetDarkTitle(HWND hwnd) {
    HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    if (!dwm) return;
    HRESULT (WINAPI *dwa)(HWND, DWORD, const void*, DWORD) =
        (HRESULT(WINAPI*)(HWND,DWORD,const void*,DWORD))(void*)GetProcAddress(dwm, "DwmSetWindowAttribute");
    if (dwa) {
        int dark = 1;
        if (FAILED(dwa(hwnd, 20, &dark, sizeof(dark))))
            dwa(hwnd, 19, &dark, sizeof(dark));
        int corner = 2;
        dwa(hwnd, 33, &corner, sizeof(corner));
    }
    FreeLibrary(dwm);
}
static void LayoutLogWindow(HWND hwnd) {
    RECT cr;
    GetClientRect(hwnd, &cr);
    int margin = 8, bh = 32;
    int editH = cr.bottom - bh - margin * 2;
    if (editH < 40) editH = cr.bottom;  // very short window: do not squeeze the EDIT away
    if (g_logEdit) MoveWindow(g_logEdit, 0, 0, cr.right, editH, TRUE);
    if (g_logCopy) {
        int bw = 158;
        int bx = cr.right - bw - margin;
        if (bx < 0) bx = 0;
        MoveWindow(g_logCopy, bx, editH + margin, bw, bh, TRUE);
    }
}
static void OpenLogWindow(void) {
    if (g_logOpen) return;
    g_hwndLog = CreateWindowExW(0, L"WoWHarmonizerLog", L"WoW Harmonizer · Log",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MAXIMIZEBOX | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, 675, 525, NULL, NULL, GetModuleHandleW(NULL), NULL);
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
    g_logCopy = CreateWindowExW(0, L"BUTTON", L"Copy diagnostics",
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
    LogMsg(L"Cheat code accepted! Log mode enabled");
}

static void RefreshLog(void) {
    wchar_t *all = BuildLogText();
    if (all) { SetWindowTextW(g_logEdit, all); free(all); }
    int end = GetWindowTextLengthW(g_logEdit);
    SendMessageW(g_logEdit, EM_SETSEL, end, end);
    SendMessageW(g_logEdit, EM_SCROLLCARET, 0, 0);
}

static void SlideHandleRect(HWND h, RECT *handle) {
    RECT rc;
    GetClientRect(h, &rc);
    int left = SLIDE_MARGIN;
    int span = rc.right - SLIDE_MARGIN - left - SLIDE_HANDLE_W;
    if (span < 1) span = 1;
    int x = left + (int)((long long)g_slidePos * span / SLIDE_MAX);
    handle->left = x;
    handle->right = x + SLIDE_HANDLE_W;
    handle->top = (rc.bottom - SLIDE_HANDLE_H) / 2;
    handle->bottom = handle->top + SLIDE_HANDLE_H;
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
static void ShowHintTip(void);
static void HideHintTip(void);

static LRESULT CALLBACK FwdProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    WNDPROC old = (WNDPROC)GetPropW(h, L"OLDPROC");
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
    if (h == g_btnStart) {
        int mx = (short)LOWORD(l), my = (short)HIWORD(l);
        if (m == WM_LBUTTONDOWN) {
            RECT handle;
            SlideHandleRect(h, &handle);
            InflateRect(&handle, 4, 4);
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
                int span = rc.right - 2 * SLIDE_MARGIN - SLIDE_HANDLE_W;
                if (span < 1) span = 1;
                int pos = (mx - g_slideGrabDx - SLIDE_MARGIN) * SLIDE_MAX / span;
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
// Open the Battle.net launcher; the game is always started from Battle.net.
// If the exe cannot be found or launched, fall back to the installer-registered
// battlenet:// protocol. No notification card on failure.
static void OpenBattleNet(void) {
    wchar_t bn[1024];
    if (FindBattleNetPath(bn, 1024) &&
        (INT_PTR)ShellExecuteW(g_hwnd, L"open", bn, NULL, NULL, SW_SHOWNORMAL) > 32) {
        LogMsg(L"Opened Battle.net");
        return;
    }
    if (BattleNetProtocolRegistered() &&
        (INT_PTR)ShellExecuteW(g_hwnd, L"open", L"battlenet://", NULL, NULL, SW_SHOWNORMAL) > 32) {
        LogMsg(L"Opened Battle.net via battlenet://");
        return;
    }
    LogMsg(L"Could not open Battle.net; start it manually from the Start menu");
}

// ---- Bottom-right notification card (shared by every prompt) ----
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
        RoundRect(mem, 0, 0, rc.right, rc.bottom, 12, 12);
        SetBkMode(mem, TRANSPARENT);
        HBRUSH badge = CreateSolidBrush(COL_ORANGE);
        SelectObject(mem, badge);
        SelectObject(mem, GetStockObject(NULL_PEN));
        Ellipse(mem, 22, 20, 48, 46);
        SelectObject(mem, g_fontTitle);
        SetTextColor(mem, COL_BG);
        RECT ir = { 22, 20, 48, 46 };
        DrawTextW(mem, L"!", -1, &ir, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SetTextColor(mem, COL_MUTED);
        RECT xr = { rc.right - 38, 6, rc.right - 10, 34 };
        DrawTextW(mem, L"×", -1, &xr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SetTextColor(mem, COL_TEXT);
        RECT tr = { 60, 12, rc.right - 44, 40 };
        DrawTextW(mem, g_toastTitle, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        SelectObject(mem, g_fontSmall);
        SetTextColor(mem, COL_MUTED);
        RECT br = { 60, 44, rc.right - 18, 96 };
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
        g_toastTitle = L"Cannot save settings";
        g_toastBody = L"Cannot write to %LOCALAPPDATA%\\WoW Harmonizer. Works this session; next launch rescans.";
        break;
    case TOAST_OFFSETS_CAPTURED:
        g_toastTitle = L"Client offsets captured";
        g_toastBody = L"Please exit the game normally and start it again.";
        break;
    case TOAST_CLIENT_UPDATED:
        g_toastTitle = L"Client updated";
        g_toastBody = L"Offsets re-captured. Please exit the game normally and start it again.";
        break;
    case TOAST_ADMIN_REQUIRED:
        g_toastTitle = L"Administrator access required";
        g_toastBody = L"Close the game and this tool, then right-click this tool and choose Run as administrator. If the game and Battle.net are elevated, this tool must be too.";
        break;
    case TOAST_INI_UNWRITABLE:
        g_toastTitle = L"Config not writable";
        g_toastBody = L"Cannot create or write %LOCALAPPDATA%\\WoW Harmonizer. Check permissions or antivirus blocking; captured offsets cannot be saved otherwise.";
        break;
    }
    if (!g_toast) {
        g_toast = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
                                  L"WoWHarmonizerToast", L"", WS_POPUP,
                                  0, 0, TOAST_W, TOAST_H, NULL, NULL, GetModuleHandleW(NULL), NULL);
        if (!g_toast) return;
        HRGN rgn = CreateRoundRectRgn(0, 0, TOAST_W + 1, TOAST_H + 1, 12, 12);
        if (rgn) SetWindowRgn(g_toast, rgn, TRUE);
    }
    // Follow the monitor hosting the main window instead of always the primary one.
    RECT wa = { 0, 0, 1024, 768 };
    MONITORINFO mi = { 0 };
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTONEAREST), &mi))
        wa = mi.rcWork;
    else
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    g_toastX = wa.right - TOAST_W - 24;
    g_toastTargetY = wa.bottom - TOAST_H - 24;
    g_toastStartY = g_toastTargetY + 32;
    g_toastStartTick = GetTickCount64();
    SetWindowPos(g_toast, HWND_TOPMOST, g_toastX, g_toastStartY, TOAST_W, TOAST_H,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(g_toast, NULL, FALSE);
    SetTimer(g_toast, TIMER_TOAST_SLIDE, 15, NULL);
    SetTimer(g_toast, TIMER_TOAST_HIDE, 15000, NULL);
}

static void PostToast(int id) {
    if (g_hwnd) PostMessageW(g_hwnd, WM_SHOW_TOAST, (WPARAM)id, 0);
}

// Show the warning from the UI thread as a bottom-right notification card,
// so the write window is not blocked.
static void ShowIniSaveWarn(void) {
    PostToast(TOAST_INI_WARN);
}

// Pop up the menu at the cursor and destroy it here; flags with TPM_RETURNCMD return the choice.
static int PopupMenuAtCursor(HMENU menu, HWND owner, UINT flags) {
    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(owner);
    int cmd = TrackPopupMenu(menu, flags, pt.x, pt.y, 0, owner, NULL);
    DestroyMenu(menu);
    return cmd;
}
static void ShowFeedbackMenu(void) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING, IDM_FEEDBACK_GITHUB, L"New GitHub Issue");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING, IDM_FEEDBACK_LOG, L"Open log folder");
    int cmd = PopupMenuAtCursor(menu, g_hwnd, TPM_RETURNCMD | TPM_RIGHTBUTTON);
    if (cmd == IDM_FEEDBACK_GITHUB) {
        ShellExecuteW(g_hwnd, L"open", L"https://github.com/adavak/CNWoW_Patcher/issues/new", NULL, NULL, SW_SHOWNORMAL);
    } else if (cmd == IDM_FEEDBACK_LOG) {
        if (g_pinLogDir[0]) {
            ShellExecuteW(g_hwnd, L"open", g_pinLogDir, NULL, NULL, SW_SHOWNORMAL);
        } else {
            wchar_t dir[MAX_PATH] = L"";
            DWORD n = GetTempPathW(MAX_PATH, dir);
            if (n) ShellExecuteW(g_hwnd, L"open", dir, NULL, NULL, SW_SHOWNORMAL);
        }
    }
}

static const wchar_t kHintTip[] = L"Settings / Feedback";

// 设置图标：8 齿齿轮，中心孔和内环镂空。坐标/笔宽按位图像素给。
static void DrawGearIcon(HDC hdc, int cx, int cy, int s, int penW, COLORREF color) {
    const double PI = 3.14159265358979323846;
    const int teeth = 8;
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
        TextOutW(hdc, 12, (rc.bottom - a.cy) / 2, kHintTip, (int)wcslen(kHintTip));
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
    int w = 12 * 2 + a.cx;
    int h = a.cy + 12;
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
    // 提示中心对准图标中心（图标贴控件左缘，宽度 20）。
    int x = r.left + 10 - w / 2;
    int y = r.top - h - 6;
    MONITORINFO mi = { 0 };
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTONEAREST), &mi)) {
        if (x < mi.rcWork.left) x = mi.rcWork.left;
        if (x + w > mi.rcWork.right) x = mi.rcWork.right - w;
        if (y < mi.rcWork.top) y = r.bottom + 6;
    }
    SetWindowPos(g_tipHint, HWND_TOPMOST, x, y, 0, 0,
        SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

static void HideHintTip(void) {
    if (g_tipHint && IsWindowVisible(g_tipHint)) ShowWindow(g_tipHint, SW_HIDE);
}

static const wchar_t kOpenBnetText[] = L"▶  Open Battle.net";

// Draw only the breathing handle on the slide button (4x supersampling):
// the supersample buffer is reused, no full-button off-screen bitmap per frame.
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
        RoundRect(hmem, 0, 0, hw * SS, hh * SS, 8 * SS, 8 * SS);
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
        RoundRect(hdc, handle.left, handle.top, handle.right, handle.bottom, 8, 8);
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
        g_fontUI = CreateFontW(-21, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_fontTitle = CreateFontW(-24, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_fontSmall = CreateFontW(-18, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_fontMono = CreateFontW(-20, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");

        RECT cr;
        GetClientRect(hwnd, &cr);
        int W = cr.right;
        int bx = (W - 600) / 2;
        if (bx < 10) bx = 10;

        CreateWindowExW(0, L"STATIC", L"Start the game from Battle.net; keep this tool running in the background",
            WS_CHILD | WS_VISIBLE | SS_CENTER, 0, 21, W, 30, hwnd, (HMENU)IDC_TOP_LBL, NULL, NULL);
        HWND topLbl = GetDlgItem(hwnd, IDC_TOP_LBL);
        SendMessageW(topLbl, WM_SETFONT, (WPARAM)g_fontSmall, TRUE);

        g_btnStart = CreateWindowExW(0, L"BUTTON", kOpenBnetText,
            WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, bx, 114, 600, 69, hwnd, (HMENU)IDC_START_BTN, NULL, NULL);
        SendMessageW(g_btnStart, WM_SETFONT, (WPARAM)g_fontTitle, TRUE);
        SetClassLongPtrW(g_btnStart, GCLP_HCURSOR, (LONG_PTR)LoadCursorW(NULL, IDC_HAND));

        g_dotStatus = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_OWNERDRAW,
            bx, 207, 18, 18, hwnd, (HMENU)IDC_STATUS_DOT, NULL, NULL);
        // Leave room for two lines so wrapped multi-client/long statuses are not clipped.
        g_lblStatus = CreateWindowExW(0, L"STATIC", kWaitText, WS_CHILD | WS_VISIBLE,
            bx + 30, 201, 600, 64, hwnd, (HMENU)IDC_STATUS_LBL, NULL, NULL);
        SendMessageW(g_lblStatus, WM_SETFONT, (WPARAM)g_fontUI, TRUE);

        Subclass(g_btnStart);

        g_lblHint = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | SS_OWNERDRAW | SS_NOTIFY,
            bx, 292, 33, 33, hwnd, (HMENU)IDC_HINT_LBL, NULL, NULL);
        SendMessageW(g_lblHint, WM_SETFONT, (WPARAM)g_fontUI, TRUE);
        Subclass(g_lblHint);

        g_tipHint = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
            L"WoWHarmonizerHintTip", NULL, WS_POPUP, 0, 0, 0, 0,
            hwnd, NULL, GetModuleHandleW(NULL), NULL);
        if (g_tipHint) LayoutHintTip();

        memset(&g_nid, 0, sizeof(g_nid));
        g_nid.cbSize = sizeof(g_nid);
        g_nid.hWnd = hwnd;
        g_nid.uID = 1;
        g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
        g_nid.uCallbackMessage = WM_TRAYICON;
        g_nid.hIcon = LoadIconW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(1));
        _snwprintf(g_nid.szTip, ARRAYSIZE(g_nid.szTip) - 1, L"WoW Harmonizer " APP_VER L" - %ls", kWaitText);
        g_nid.szTip[ARRAYSIZE(g_nid.szTip) - 1] = 0;

        {
            HICON hIcon = LoadIconW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(1));
            SendMessageW(hwnd, WM_SETICON, ICON_BIG, (LPARAM)hIcon);
            SendMessageW(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)hIcon);
        }
        InitializeCriticalSection(&g_logCS);
        InitializeCriticalSection(&g_pinCS);
        CreateThread(NULL, 0, HarmonizeWatchThread, NULL, 0, NULL);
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

            // The breathing handle appears in the last 2 s of each cycle; it is
            // solid while hovered/dragging/closing.
            double breath = 1.0;
            if (g_slidePos == 0 && !g_slideDragging && !g_closeWait && !g_closeAt && !g_btnHover) {
                ULONGLONG cyc = (GetTickCount64() - g_breathStart) % BREATH_CYCLE_MS;
                if (cyc < BREATH_LIT_MS) breath = 0.0;
                else {
                    double t = (double)(cyc - BREATH_LIT_MS) / (double)(BREATH_CYCLE_MS - BREATH_LIT_MS);
                    breath = sin(t * 3.14159265358979323846);
                }
            }
            // Pulse frames only repaint the small handle region: fill that patch
            // with the background and draw the handle, skipping the full button.
            if (!disabled && !down && g_slidePos == 0 && !g_slideDragging &&
                !g_closeWait && !g_closeAt && !g_btnHover) {
                RECT hr;
                SlideHandleRect(di->hwndItem, &hr);
                InflateRect(&hr, 2, 2);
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
                swprintf(closeLabel, 32, L"Exiting in %d s", g_closeShown);
                label = closeLabel;
                txt = COL_GOLD;
            } else if (g_closeWait) {
                label = L"Exiting after harmonizing…";
                txt = COL_GOLD;
            } else if (pos >= mid) {
                label = L"Exit completely";
                int k = mid + SLIDE_FADE - pos;
                if (k <= 0) {
                    txt = COL_GOLD;
                } else {
                    txt = BlendColor(bg, COL_GOLD, 1.0 - (double)k / SLIDE_FADE);
                    shift = -(k * SLIDE_DRIFT / SLIDE_FADE);
                }
            } else {
                int k = pos - (mid - SLIDE_FADE);
                if (k > 0) {
                    txt = BlendColor(bg, RGB(255, 255, 255), 1.0 - (double)k / SLIDE_FADE);
                    shift = k * SLIDE_DRIFT / SLIDE_FADE;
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
        if (di->CtlType == ODT_STATIC && di->CtlID == IDC_HINT_LBL) {
            HDC hdc = di->hDC;
            RECT r = di->rcItem;
            int bw = r.right - r.left, bh = r.bottom - r.top;
            if (bw < 1 || bh < 1) return TRUE;
            const int SS = 4;
            HDC mem = CreateCompatibleDC(hdc);
            HBITMAP bmp = mem ? CreateCompatibleBitmap(hdc, bw * SS, bh * SS) : NULL;
            if (mem && bmp) {
                HGDIOBJ oldBmp = SelectObject(mem, bmp);
                RECT mr = { 0, 0, bw * SS, bh * SS };
                HBRUSH bg = CreateSolidBrush(COL_BG);
                FillRect(mem, &mr, bg);
                DeleteObject(bg);
                DrawGearIcon(mem, 10 * SS, (bh * SS) / 2, 20 * SS, 2 * SS, COL_TEXT);
                int oldMode = SetStretchBltMode(hdc, HALFTONE);
                SetBrushOrgEx(hdc, 0, 0, NULL);
                StretchBlt(hdc, r.left, r.top, bw, bh, mem, 0, 0, bw * SS, bh * SS, SRCCOPY);
                if (oldMode) SetStretchBltMode(hdc, oldMode);
                SelectObject(mem, oldBmp);
            } else {
                HBRUSH bg = CreateSolidBrush(COL_BG);
                FillRect(hdc, &r, bg);
                DeleteObject(bg);
                DrawGearIcon(hdc, r.left + 10, r.top + bh / 2, 20, 2, COL_TEXT);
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
                }
            }
            if (g_btnStart && g_slidePos == 0 && !g_slideDragging &&
                !g_closeWait && !g_closeAt && !g_btnHover) {
                // The handle pulse only exists in the last 2 s of each cycle:
                // invalidate only the small handle patch while lit and once more
                // when it goes dark instead of repainting the whole button.
                ULONGLONG cyc = (GetTickCount64() - g_breathStart) % BREATH_CYCLE_MS;
                BOOL lit = (cyc >= BREATH_LIT_MS);
                if (lit || g_breathLit) {
                    RECT hr;
                    SlideHandleRect(g_btnStart, &hr);
                    InflateRect(&hr, 2, 2);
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
            AppendMenuW(menu, MF_STRING, 1, L"Show window");
            AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
            AppendMenuW(menu, MF_STRING, 2, L"Exit completely");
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
            LogMsg(copied ? L"Diagnostics copied to clipboard"
                          : L"Copy failed (clipboard unavailable)");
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

// ---- Entry point ----

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE hPrevInst, LPWSTR lpCmdLine, int nCmdShow) {
    (void)hPrevInst;
    (void)lpCmdLine;
    (void)nCmdShow;
    // Single instance: a second launch just brings the existing window forward.
    HANDLE instMutex = CreateMutexW(NULL, TRUE, L"Local\\WoWHarmonizer_SingleInstance");
    if (instMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = NULL;
        for (int i = 0; i < 20 && !existing; i++) {
            existing = FindWindowW(L"WoWHarmonizerMain", NULL);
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
    EnableDarkMode();
    srand((unsigned)time(NULL) ^ GetCurrentProcessId());
    LoadOffsets();
    BOOL iniWritable = IniWriteProbe();
    PinLogW(L"ini write probe ok=%d path=%ls", (int)iniWritable,
            g_iniCachePath[0] ? g_iniCachePath : L"?");

    WNDCLASSW wc = {0};
    wc.lpfnWndProc = MainWndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = L"WoWHarmonizerMain";
    RegisterClassW(&wc);

    WNDCLASSW wc2 = {0};
    wc2.lpfnWndProc = LogWndProc;
    wc2.hInstance = hInst;
    wc2.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc2.lpszClassName = L"WoWHarmonizerLog";
    RegisterClassW(&wc2);

    WNDCLASSW wc3 = {0};
    wc3.lpfnWndProc = ToastProc;
    wc3.hInstance = hInst;
    wc3.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc3.lpszClassName = L"WoWHarmonizerToast";
    RegisterClassW(&wc3);

    WNDCLASSW wc4 = {0};
    wc4.style = CS_DROPSHADOW;
    wc4.lpfnWndProc = HintTipProc;
    wc4.hInstance = hInst;
    wc4.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc4.lpszClassName = L"WoWHarmonizerHintTip";
    RegisterClassW(&wc4);

    HWND hwnd = CreateWindowExW(0, L"WoWHarmonizerMain", L"WoW Harmonizer - Adavak " APP_VER,
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, 720, 400, NULL, NULL, hInst, NULL);
    if (!hwnd) return 0;
    SetDarkTitle(hwnd);
    ShowWindow(hwnd, SW_SHOW);
    if (!iniWritable) {
        LogMsg(L"Config not writable: cannot create or write %ls",
               g_iniCachePath[0] ? g_iniCachePath : L"%LOCALAPPDATA%\\WoW Harmonizer");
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
