
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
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
#define APP_VER  L"v1.16.0"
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
#define IDM_LAUNCH_RETAIL 2001
#define IDM_LAUNCH_FOREVER 2002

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

static const unsigned char PREFIX[3] = { 0x64, 0x62, 0x96 };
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
#define PATCH_SETTLE_MS 15000
static struct { DWORD pid; ULONGLONG startTime; int target; ULONGLONG settleUntil; ULONGLONG lastScan; BOOL parsedDone; BOOL quiet; BOOL hadRec; ULONGLONG rescanGap; SIZE_T rec[48]; unsigned char recsz[48]; int nrec; } g_targets[MAX_PROC];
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
    return _wcsicmp(n, L"wow.exe") == 0 || _wcsicmp(n, L"wow") == 0;
}
static BOOL IsBnetName(const wchar_t *n) {
    return _wcsicmp(n, L"battle.net.exe") == 0 || _wcsicmp(n, L"battle.net") == 0;
}

static int FindProcesses(BOOL (*match)(const wchar_t*), DWORD *pids, int max) {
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
static int g_launchTarget = 0;  // 0 = retail, 1 = forever

static BOOL TryWowUnder(const wchar_t *dir, const wchar_t *product, wchar_t *out) {
    wchar_t cand[1200];
    swprintf(cand, 1200, L"%ls\\%ls\\Wow.exe", dir, product);
    if (GetFileAttributesW(cand) != INVALID_FILE_ATTRIBUTES) {
        wcscpy(out, cand);
        return TRUE;
    }
    return FALSE;
}

static BOOL ScanInstalledKeysFor(HKEY root, const wchar_t *sub, const wchar_t *product, wchar_t *out) {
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
            if (TryWowUnder(inst, product, out)) { RegCloseKey(sk); RegCloseKey(k); return TRUE; }
        }
        isz = sizeof(inst);
        if (RegQueryValueExW(sk, L"InstallPath", NULL, NULL, (BYTE*)inst, &isz) == ERROR_SUCCESS && inst[0]) {
            if (TryWowUnder(inst, product, out)) { RegCloseKey(sk); RegCloseKey(k); return TRUE; }
        }
        RegCloseKey(sk);
    }
    RegCloseKey(k);
    return FALSE;
}

static BOOL ScanSiblingsFor(const wchar_t *knownWowPath, const wchar_t *product, wchar_t *out) {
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
            if (TryWowUnder(sub, product, out)) { found = TRUE; break; }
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
        if (GetProcessPath(pids[i], buf, 1024) && !wcsstr(buf, L"_forever_") && GetFileAttributesW(buf) != INVALID_FILE_ATTRIBUTES) {
            wcscpy(g_wowPath, buf);
            return;
        }
    }
    if (ScanInstalledKeysFor(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall", L"_retail_", g_wowPath) ||
        ScanInstalledKeysFor(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall", L"_retail_", g_wowPath) ||
        ScanInstalledKeysFor(HKEY_CURRENT_USER, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall", L"_retail_", g_wowPath) ||
        ScanInstalledKeysFor(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Blizzard Entertainment", L"_retail_", g_wowPath) ||
        ScanInstalledKeysFor(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Blizzard Entertainment", L"_retail_", g_wowPath)) {
        return;
    }
    if (g_wowPathForever[0]) ScanSiblingsFor(g_wowPathForever, L"_retail_", g_wowPath);
}

static void DetectWowPathForever(void) {
    g_wowPathForever[0] = 0;
    DWORD pids[16];
    int n = FindProcesses(IsWowName, pids, 16);
    for (int i = 0; i < n; i++) {
        wchar_t buf[1024];
        if (GetProcessPath(pids[i], buf, 1024) && wcsstr(buf, L"_forever_") && GetFileAttributesW(buf) != INVALID_FILE_ATTRIBUTES) {
            wcscpy(g_wowPathForever, buf);
            return;
        }
    }
    if (ScanInstalledKeysFor(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall", L"_forever_", g_wowPathForever) ||
        ScanInstalledKeysFor(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall", L"_forever_", g_wowPathForever) ||
        ScanInstalledKeysFor(HKEY_CURRENT_USER, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall", L"_forever_", g_wowPathForever) ||
        ScanInstalledKeysFor(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Blizzard Entertainment", L"_forever_", g_wowPathForever) ||
        ScanInstalledKeysFor(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Blizzard Entertainment", L"_forever_", g_wowPathForever)) {
        return;
    }
    DetectWowPath();
    if (g_wowPath[0]) ScanSiblingsFor(g_wowPath, L"_forever_", g_wowPathForever);
}

static void PinLog(const char *fmt, ...);
static void RecAddr(SIZE_T *rec, unsigned char *recsz, int *nrec, int cap, SIZE_T addr, unsigned char sz) {
    for (int k = 0; k < *nrec; k++) if (rec[k] == addr) return;
    if (*nrec < cap) { rec[*nrec] = addr; recsz[*nrec] = sz; (*nrec)++; }
}
static int ScanRegion(HANDLE h, unsigned char *buf, SIZE_T size, SIZE_T baseAddr, int target, SIZE_T limit,
                      SIZE_T *rec, unsigned char *recsz, int *nrec, int reccap, int *rawSeen, int *parsedSeen) {
    int patched = 0;
    for (SIZE_T i = 0; i + 24 <= size; i++) {
        if (i >= limit) break;
        // <= 12.1.5: 5-byte Locale record, ClientDisplayExpansion at byte 3.
        if (buf[i] == PREFIX[0] && buf[i+1] == PREFIX[1] && buf[i+2] == PREFIX[2] && buf[i+4] == 0x01) {
            RecAddr(rec, recsz, nrec, reccap, baseAddr + i + 3, 1);
            unsigned char want = (unsigned char)(0x40 + target * 2);
            if (buf[i+3] != want) {
                SIZE_T written = 0;
                if (WriteProcessMemory(h, (BYTE*)(baseAddr + i + 3), &want, 1, &written) && written == 1) {
                    patched++;
                    PinLog("loc write t1 addr=%llx old=%u new=%u", (unsigned long long)(baseAddr + i + 3), (unsigned)buf[i+3], (unsigned)want);
                }
            }
        }
        // 12.1.7+: the zhCN Locale row is 8 bytes = 4-byte Name_lang + packed
        // ID | WowLocale<<6 | FontFileDataID<<10. ClientDisplayExpansion moved
        // out of the row into the DB2 common_data map (ID 6 -> 6, Legion).
        // Patch the raw common_data copy first (harmless; the client may keep
        // several copies), then the parsed runtime map.
        if (buf[i] == 0x06 && buf[i+1] == 0 && buf[i+2] == 0 && buf[i+3] == 0 &&
            memcmp(buf + i + 8, RAW_CDE + 8, 16) == 0) {
            if (rawSeen) (*rawSeen)++;
            RecAddr(rec, recsz, nrec, reccap, baseAddr + i + 4, 4);
            unsigned int want = (unsigned int)target;
            unsigned int cur = 0;
            memcpy(&cur, buf + i + 4, 4);
            if (cur != want) {
                SIZE_T written = 0;
                if (WriteProcessMemory(h, (BYTE*)(baseAddr + i + 4), &want, 4, &written) && written == 4) {
                    patched++;
                    PinLog("loc write t2 addr=%llx old=%u new=%u", (unsigned long long)(baseAddr + i + 4), cur, want);
                }
            }
        }
        // Parsed common_data map entry for record 6: key (6, any) followed by
        // the 0xFFFFFFFE sentinel; the Locale Cfg pairs (6,5) and (8,4) are
        // nearby. The value can be any expansion (chaos mode), so match the key
        // only. Patch the value, leaving the row ID and WowLocale untouched.
        if (i + 12 <= size &&
            buf[i] == 0x06 && buf[i+1] == 0 && buf[i+2] == 0 && buf[i+3] == 0 &&
            memcmp(buf + i + 8, SENTINEL, 4) == 0) {
            SIZE_T lo = i > 0x100 ? i - 0x100 : 0;
            SIZE_T hi = i + 0x100; if (hi > size) hi = size;
            if (ContainsBytes(buf + lo, hi - lo, PAIR_65, 8) &&
                ContainsBytes(buf + lo, hi - lo, PAIR_84, 8)) {
                if (parsedSeen) (*parsedSeen)++;
                RecAddr(rec, recsz, nrec, reccap, baseAddr + i + 4, 4);
                unsigned int want = (unsigned int)target;
                unsigned int cur = 0;
                memcpy(&cur, buf + i + 4, 4);
                if (cur != want) {
                    SIZE_T written = 0;
                    if (WriteProcessMemory(h, (BYTE*)(baseAddr + i + 4), &want, 4, &written) && written == 4) {
                        patched++;
                        PinLog("loc write t3 addr=%llx old=%u new=%u", (unsigned long long)(baseAddr + i + 4), cur, want);
                    }
                }
            }
        }
    }
    return patched;
}

typedef struct { HANDLE h; unsigned char *base; SIZE_T size; int target; int result; SIZE_T rec[48]; unsigned char recsz[48]; int nrec; int rawSeen, parsedSeen; } ScanJob;
static DWORD WINAPI ScanWorker(LPVOID p) {
    ScanJob *job = (ScanJob*)p;
    job->result = 0;
    job->nrec = 0;
    job->rawSeen = 0;
    job->parsedSeen = 0;
    SIZE_T maxChunk = min(4*1024*1024 + 0x220, job->size);
    unsigned char *buf = malloc(maxChunk);
    if (!buf) return 0;
    for (SIZE_T off = 0; off < job->size; off += 4*1024*1024) {
        SIZE_T chunk = min(4*1024*1024, job->size - off);
        SIZE_T want = min(chunk + 0x220, job->size - off);
        SIZE_T read = 0;
        if (ReadProcessMemory(job->h, job->base + off, buf, want, &read) && read > 0)
            job->result += ScanRegion(job->h, buf, read, (SIZE_T)(job->base + off), job->target, chunk, job->rec, job->recsz, &job->nrec, 48, &job->rawSeen, &job->parsedSeen);
    }
    free(buf);
    return 0;
}
static int PatchPid(DWORD pid, int target, SIZE_T *outRec, unsigned char *outRecsz, int *outN, int *outRawSeen, int *outParsedSeen) {
    *outN = 0;
    *outRawSeen = 0;
    *outParsedSeen = 0;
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
        if (mbi.State != MEM_COMMIT || mbi.Type != MEM_PRIVATE) continue;
        if (!(mbi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE | PAGE_WRITECOPY))) continue;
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
    const int NT = 4;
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
        for (int k = 0; k < jobs[j].nrec; k++)
            RecAddr(outRec, outRecsz, outN, 48, jobs[j].rec[k], jobs[j].recsz[k]);
    }
    free(jobs);
    CloseHandle(h);
    return total;
}

// 便宜的地址校验：只读写记录过的值地址；返回本次重写的处数，全部地址失效返回 -1
static int VerifyPatch(DWORD pid, int target, SIZE_T *rec, unsigned char *recsz, int *nrec) {
    if (*nrec <= 0) return -1;
    HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION, FALSE, pid);
    if (!h) return -1;
    int alive = 0, fixed = 0, w = 0;
    for (int k = 0; k < *nrec; k++) {
        unsigned int cur = 0;
        SIZE_T got = 0;
        SIZE_T sz = recsz[k];
        if (!ReadProcessMemory(h, (BYTE*)rec[k], &cur, sz, &got) || got != sz) continue;
        alive++;
        unsigned int want = (sz == 1) ? (unsigned int)(0x40 + target * 2) : (unsigned int)target;
        if (cur != want) {
            if (WriteProcessMemory(h, (BYTE*)rec[k], &want, sz, &got) && got == sz) fixed++;
        }
        rec[w] = rec[k]; recsz[w] = recsz[k]; w++;
    }
    *nrec = w;
    CloseHandle(h);
    return alive ? fixed : -1;
}

// ---- 反和谐: overrideArchive 默认值锁定 ----
// 12.1.7 的注册代码在启动 ~759ms 时按 region==5 把 CVar 默认值写成 1，
// StartupService 初始化立即读走并存入服务对象，之后再改 CVar 无效。
// 代码段受 Warden 保护不可写，只能在该窗口内盲写 .data 里的默认值字节。
#define UNCENSOR_RVA 0x8651C98          // _retail_
#define UNCENSOR_RVA_FOREVER 0x84A3608  // _forever_ (wowf)
#define SVC_RVA 0x8651BE0
#define SVC_RVA_FOREVER 0x84A3550
#define UNCENSOR_WRITE_MS 10000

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

// 正式服只做默认值字节锁定（v1.11 行为）：注册代码在 +759ms 把默认值写成 1，
// StartupService 随即读走。机器负载高或多开时读-写间隔可能没赶上（失灵时不灵），
// 所以每个进程同时开 4 个写线程，把写间隔压到最小。
#define PIN_WRITERS 4

typedef struct { DWORD pid; DWORD rva; BYTE *base; } PinArg;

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

static DWORD WINAPI UncensorWriter(LPVOID param) {
    PinArg *a = (PinArg*)param;
    HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION, FALSE, a->pid);
    if (h) {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
        unsigned char zero = 0;
        SIZE_T written = 0;
        ULONGLONG end = GetTickCount64() + UNCENSOR_WRITE_MS;
        while (g_thrRunning && GetTickCount64() < end)
            WriteProcessMemory(h, a->base + a->rva, &zero, 1, &written);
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
    DWORD rva = UNCENSOR_RVA;
    wchar_t path[1024] = L"";
    DWORD psz = 1024;
    BOOL isForever = FALSE;
    BOOL havePath = QueryFullProcessImageNameW(h, 0, path, &psz);
    if (havePath && wcsstr(path, L"_forever_")) { rva = UNCENSOR_RVA_FOREVER; isForever = TRUE; }
    // 区域判断：读客户端 WTF 的 portal，非 CN 区域（美服等）天然不和谐，直接跳过
    {
        wchar_t portal[32] = L"";
        if (havePath && ReadWtfPortal(path, portal, 32) && _wcsicmp(portal, L"CN") != 0) {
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
        DWORD sigRva = isForever ? 0x30E9B3 : 0x313853;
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
            PinLog("skip unsupported build pid=%lu", (unsigned long)pid);
            LogMsg(L"pid %lu: 未适配的客户端版本，已跳过反和谐", (unsigned long)pid);
            CloseHandle(h);
            return 0;
        }
    }
    {
        ULONGLONG ct = GetProcStartTime(pid);
        FILETIME nowft; GetSystemTimeAsFileTime(&nowft);
        ULONGLONG now = ((ULONGLONG)nowft.dwHighDateTime << 32) | nowft.dwLowDateTime;
        PinLog("pin start pid=%lu rva=0x%lX delta=%lldms", (unsigned long)pid, (unsigned long)rva, ct ? (long long)((now - ct) / 10000) : -1LL);
    }
    for (int i = 1; i < PIN_WRITERS; i++) {
        PinArg *a = (PinArg*)malloc(sizeof(PinArg));
        if (!a) break;
        a->pid = pid; a->rva = rva; a->base = base;
        HANDLE t = CreateThread(NULL, 0, UncensorWriter, a, 0, NULL);
        if (t) CloseHandle(t); else free(a);
    }
    // 保持 HIGHEST：TIME_CRITICAL（优先级 15）会饿死系统服务线程（12-13），
    // 多开时整机假死；HIGHEST（10）已经高于游戏线程的普通优先级，足够抢到时间片。
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    unsigned char zero = 0;
    SIZE_T written = 0;
    LONG writes = 0;
    // 游戏在登录时（启动后几十秒）会重新注册一次默认值，所以不能只写 10 秒，
    // 主线程一直写到游戏进程退出，把登录那一刻也覆盖。
    ULONGLONG burstEnd = GetTickCount64() + UNCENSOR_WRITE_MS;
    BOOL burstLogged = FALSE;
    BYTE lastB = 0;
    // 注册代码按 region==5 决定默认值。启动窗口把 region 压成 4，
    // 注册就会写 0（不依赖微秒级竞速）；服务对象创建后立刻还原成 5。
    // 正式服 region RVA 0x5E5F014，无限服 0x5D34014。
    BOOL regionDone = FALSE;
    DWORD regionRva = isForever ? 0x5D34014 : 0x5E5F014;
    DWORD svcRva = isForever ? SVC_RVA_FOREVER : SVC_RVA;
    DWORD regionVal = 4;
    while (g_thrRunning) {
        BYTE rb = 0;
        SIZE_T got = 0;
        if (ReadProcessMemory(h, base + rva, &rb, 1, &got) && got == 1 && rb != 0 && lastB == 0)
            PinLog("byte=1 pid=%lu", (unsigned long)pid);
        lastB = rb;
        WriteProcessMemory(h, base + rva, &zero, 1, &written);
        writes++;
        if (!regionDone) {
            if ((writes & 0x7) == 0)
                WriteProcessMemory(h, base + regionRva, &regionVal, 4, &written);
            if ((writes & 0x3F) == 0) {
                BYTE sp[8];
                if (ReadProcessMemory(h, base + svcRva, sp, 8, NULL) && *(ULONGLONG*)sp) {
                    DWORD five = 5;
                    WriteProcessMemory(h, base + regionRva, &five, 4, &written);
                    regionDone = TRUE;
                    PinLog("region restored pid=%lu", (unsigned long)pid);
                }
            }
        }
        if (!burstLogged && GetTickCount64() >= burstEnd) {
            burstLogged = TRUE;
            LogMsg(L"反和谐: overrideArchive 默认值已锁定 (pid %lu, %ld 次, rva 0x%lX)", (unsigned long)pid, writes, (unsigned long)rva);
        }
        if ((writes & 0xFFF) == 0 && WaitForSingleObject(h, 0) == WAIT_OBJECT_0) break;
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
        int n = FindProcesses(IsWowName, pids, 16);
        for (int i = 0; i < n; i++) {
            PinOnce(pids[i]);  // 内部按 pid+启动时间去重
        }
        Sleep(50);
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
    // 界面修复只针对正式服（_retail_），且载入界面跟着语言走：textLocale=zhCN 才修。
    // 美服简体客户端同样是 7.0 载入图，也需要修复；非 zhCN 正式服只做反和谐。
    for (int i = 0; i < na; i++) {
        wchar_t path[1024];
        BOOL have = GetProcessPath(all[i], path, 1024);
        BOOL isForever = have && wcsstr(path, L"_forever_");
        if (!isForever) anyRetail = TRUE;
        if (isForever) continue;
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
        int j;
        for (j = 0; j < g_targetCount; j++) if (g_targets[j].pid == pids[i]) break;
        if (j == g_targetCount) {
            if (g_targetCount < MAX_PROC) {
                g_targets[g_targetCount].pid = pids[i];
                g_targets[g_targetCount].startTime = st;
                int pendingTarget;
                g_targets[g_targetCount].target = TakePendingTarget(pids[i], &pendingTarget) ? pendingTarget : TargetForProcess(st);
                g_targets[g_targetCount].settleUntil = GetTickCount64() + PATCH_SETTLE_MS;
                g_targets[g_targetCount].lastScan = 0;
                g_targets[g_targetCount].parsedDone = FALSE;
                g_targets[g_targetCount].hadRec = FALSE;
                g_targets[g_targetCount].rescanGap = 30000;
                g_targets[g_targetCount].nrec = 0;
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
            g_targets[j].settleUntil = GetTickCount64() + PATCH_SETTLE_MS;
            g_targets[j].lastScan = 0;
            g_targets[j].parsedDone = FALSE;
            g_targets[j].hadRec = FALSE;
            g_targets[j].rescanGap = 30000;
            g_targets[j].nrec = 0;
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
    FILETIME nowft; GetSystemTimeAsFileTime(&nowft);
    ULONGLONG nowFile = ((ULONGLONG)nowft.dwHighDateTime << 32) | nowft.dwLowDateTime;
    for (int i = 0; i < g_targetCount; i++) {
        BOOL done = FALSE;
        for (int d = 0; d < g_doneN; d++) if (g_done[d] == g_targets[i].pid) { done = TRUE; break; }
        ULONGLONG now = GetTickCount64();
        if (!done) {
            ULONGLONG ageMs = g_targets[i].startTime ? (nowFile - g_targets[i].startTime) / 10000 : 0;
            ULONGLONG since = now - g_targets[i].lastScan;
            BOOL scanNow = (g_targets[i].lastScan == 0) || (ageMs < 15000) || (since >= 5000);
            int rawSeen = 0, parsedSeen = 0;
            int c = 0;
            if (scanNow) {
                c = PatchPid(g_targets[i].pid, g_targets[i].target, g_targets[i].rec, g_targets[i].recsz, &g_targets[i].nrec, &rawSeen, &parsedSeen);
                // 无论有没有改到都记录扫描时间：否则 c==0 时 lastScan 永远是 0，
                // 每次 PatchAll 都会触发一次全内存扫描，直到 3 分钟放弃为止。
                g_targets[i].lastScan = now;
                if (g_targets[i].nrec > 0) g_targets[i].hadRec = TRUE;
            }
            if (parsedSeen > 0) g_targets[i].parsedDone = TRUE;
            if (c > 0) {
                LogMsg(L"pid %lu: 已修改 %d 处 → 值 %d", g_targets[i].pid, c, g_targets[i].target);
                PinLog("locale patch pid=%lu count=%d target=%d", (unsigned long)g_targets[i].pid, c, g_targets[i].target);
            }
            // 一次命中：继续扫描直到运行时解析表（真正被 UI 读取的副本）出现并改好；
            // 3 分钟仍未出现则放弃重扫，保留已记录地址的校验。
            // 非国服：改过一次后最多再扫到 25 秒就完全停手（不长期持有句柄/扫描）
            BOOL quietDone = g_targets[i].quiet && c > 0 && ageMs > 25000;
            if (g_targets[i].parsedDone || ageMs > 180000 || quietDone) {
                if (g_doneN < MAX_PROC) g_done[g_doneN++] = g_targets[i].pid;
            }
        } else if (g_targets[i].quiet) {
            // 非国服：补丁已应用过一次，完全放手（不校验、不重扫、不开句柄）
        } else {
            int fx = VerifyPatch(g_targets[i].pid, g_targets[i].target, g_targets[i].rec, g_targets[i].recsz, &g_targets[i].nrec);
            if (fx > 0)
                LogMsg(L"pid %lu: 被改回，重新修正 %d 处 → 值 %d", g_targets[i].pid, fx, g_targets[i].target);
            BOOL rescan = (fx < 0);  // 仅记录的地址全部失效时才重扫
            if (rescan) {
                ULONGLONG ageMs = g_targets[i].startTime ? (nowFile - g_targets[i].startTime) / 10000 : 0;
                // 重扫要有限度：从未命中过且启动已超过 3 分钟的（未适配版本等）
                // 放弃重扫，否则每次 PatchAll 都会全量扫描一遍进程内存。
                // 命中过、后来地址失效的，按 30s 起、翻倍到 5 分钟的间隔重扫。
                BOOL neverFound = (!g_targets[i].hadRec && ageMs > 180000);
                BOOL tooSoon = (now - g_targets[i].lastScan < g_targets[i].rescanGap);
                if (!neverFound && !tooSoon) {
                    int rawSeen = 0, parsedSeen = 0;
                    int c = PatchPid(g_targets[i].pid, g_targets[i].target, g_targets[i].rec, g_targets[i].recsz, &g_targets[i].nrec, &rawSeen, &parsedSeen);
                    g_targets[i].lastScan = now;
                    g_targets[i].rescanGap = min(g_targets[i].rescanGap * 2, 300000);
                    if (g_targets[i].nrec > 0) g_targets[i].hadRec = TRUE;
                    if (c > 0) {
                        g_targets[i].hadRec = TRUE;
                        g_targets[i].rescanGap = 30000;
                        LogMsg(L"pid %lu: 补充修正 %d 处 → 值 %d", g_targets[i].pid, c, g_targets[i].target);
                        PinLog("locale repatch pid=%lu count=%d target=%d", (unsigned long)g_targets[i].pid, c, g_targets[i].target);
                    }
                }
            }
        }
        if (g_targets[i].target == 6) jackpot = 1;
        else if (g_targets[i].target == 2) jackpot = 2;
        else if (g_targets[i].target == 1) jackpot = 3;
        lastVal = g_targets[i].target;
    }
    g_lastValue = lastVal;
    if (jackpot == 1) LogMsg(L"你中奖了！扎昆守护着你！");
    if (jackpot == 2) LogMsg(L"龙飞走了，堡垒化了…");
    if (jackpot == 3) LogMsg(L"光源远征了…");
    PostMessageW(g_hwnd, WM_PATCH_DONE, 0, 0);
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
// 高频校验：已修改的地址每 10ms 检查一次，被游戏改回立即重写，不靠 500ms 轮询猜。
static DWORD WINAPI VerifyThread(LPVOID) {
    while (g_thrRunning) {
        EnterCriticalSection(&g_patchCS);
        for (int i = 0; i < g_targetCount; i++) {
            BOOL done = FALSE;
            for (int dd = 0; dd < g_doneN; dd++) if (g_done[dd] == g_targets[i].pid) { done = TRUE; break; }
            if (!done || g_targets[i].nrec <= 0) continue;
            if (g_targets[i].quiet) continue;  // 非国服：改完即放手，不再持有句柄
            int fx = VerifyPatch(g_targets[i].pid, g_targets[i].target, g_targets[i].rec, g_targets[i].recsz, &g_targets[i].nrec);
            if (fx > 0)
                LogMsg(L"pid %lu: 被改回，已重新修正 %d 处 → 值 %d", g_targets[i].pid, fx, g_targets[i].target);
        }
        LeaveCriticalSection(&g_patchCS);
        Sleep(10);
    }
    return 0;
}
static DWORD WINAPI PollThread(LPVOID) {
    while (g_thrRunning) {
        PatchAll();
        Sleep(500);
    }
    return 0;
}
static DWORD WINAPI WmiThread(LPVOID) {
    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (SUCCEEDED(hr)) {
        hr = CoInitializeSecurity(NULL, -1, NULL, NULL, RPC_C_AUTHN_LEVEL_DEFAULT,
                                  RPC_C_IMP_LEVEL_IMPERSONATE, NULL, EOAC_NONE, NULL);
    }
    IWbemLocator *loc = NULL;
    IWbemServices *svc = NULL;
    IEnumWbemClassObject *en = NULL;
    BSTR ns = SysAllocString(L"ROOT\\CIMV2");
    BSTR q = SysAllocString(L"SELECT * FROM Win32_ProcessStartTrace WHERE ProcessName='Wow.exe' OR ProcessName='wow.exe'");
    BSTR wql = SysAllocString(L"WQL");
    BOOL wmiOK = FALSE;
    if (SUCCEEDED(CoCreateInstance(&CLSID_WbemLocator, 0, CLSCTX_INPROC_SERVER, &IID_IWbemLocator, (LPVOID*)&loc)) &&
        SUCCEEDED(loc->lpVtbl->ConnectServer(loc, ns, NULL, NULL, 0, 0, NULL, NULL, &svc)) &&
        SUCCEEDED(svc->lpVtbl->ExecNotificationQuery(svc, wql, q, WBEM_FLAG_FORWARD_ONLY, NULL, &en))) {
        wmiOK = TRUE;
    }
    if (!wmiOK) {
        while (g_thrRunning) {
            DWORD pids[16];
            int n = FindProcesses(IsWowName, pids, 16);
            if (n > 0) {
                PatchAll();
                Sleep(100);
            } else {
                if (g_gameRunning) { g_gameRunning = FALSE; g_retailRunning = FALSE; g_retailAny = FALSE; g_targetCount = 0; g_doneN = 0; }
                Sleep(500);
            }
        }
        if (en) en->lpVtbl->Release(en);
        if (svc) svc->lpVtbl->Release(svc);
        if (loc) loc->lpVtbl->Release(loc);
        SysFreeString(ns); SysFreeString(q); SysFreeString(wql);
        if (SUCCEEDED(hr)) CoUninitialize();
        return 0;
    }
    while (g_thrRunning) {
        IWbemClassObject *obj = NULL;
        ULONG got = 0;
        HRESULT hr2 = en->lpVtbl->Next(en, 500, 1, &obj, &got);
        if (hr2 == WBEM_S_NO_ERROR && got) {
            VARIANT v;
            VariantInit(&v);
            DWORD started = 0;
            if (SUCCEEDED(obj->lpVtbl->Get(obj, L"ProcessID", 0, &v, 0, 0)) && v.vt == VT_I4) {
                started = (DWORD)v.lVal;
                LogMsg(L"检测到游戏进程 (pid %lu)", (unsigned long)started);
                if (started) PinOnce(started);
            }
            VariantClear(&v);
            obj->lpVtbl->Release(obj);
            for (int a = 0; a < 8 && g_thrRunning; a++) {
                PatchAll();
                if (started == 0) break;
                Sleep(250);
            }
        } else if (hr2 == WBEM_S_TIMEDOUT) {
            PatchAll();
        }
    }
    en->lpVtbl->Release(en);
    svc->lpVtbl->Release(svc);
    loc->lpVtbl->Release(loc);
    SysFreeString(ns); SysFreeString(q); SysFreeString(wql);
    if (SUCCEEDED(hr)) CoUninitialize();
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
        if (!ReadWtfPortal(path, portal, 32)) return TRUE;
        if (!out[0]) { wcsncpy(out, portal, cap - 1); out[cap - 1] = 0; }
        if (_wcsicmp(portal, L"CN") == 0) return TRUE;
    }
    return FALSE;
}
static void UpdateUI(void) {
    if (!g_hwnd) return;
    BOOL bnet = BattleNetRunning();
    SetTextIfChanged(g_lblBnet, bnet ? L"战网：运行中" : L"战网：未运行");
    SetDot(g_dotBnet, &g_bnetColor, bnet ? COL_GREEN : COL_GRAY);
    if (bnet) {
        SetTextIfChanged(g_lblHint, L"多开/重开后若未生效，请反馈");
        g_hintColor = COL_GOLD;
    } else {
        SetTextIfChanged(g_lblHint, L"⚠ 战网未运行，仅可查看登录界面");
        g_hintColor = COL_ORANGE;
    }
    if (g_gameRunning) {
        wchar_t portal[32] = L"";
        BOOL anti = GetRunningPortal(portal, 32);
        wchar_t noAnti[48] = L"非国服无需反和谐";
        if (!anti && portal[0])
            swprintf(noAnti, 48, L"%ls 服无需反和谐", portal);
        BOOL did = anti;
        if (g_retailRunning) {
            did = TRUE;
            BOOL chaos = ChaosChecked();
            wchar_t buf[96];
            if (!chaos)
                swprintf(buf, 96, anti ? L"已生效 · 载入界面版本 → %d.0 · 反和谐"
                                       : L"已生效 · 载入界面版本 → %d.0 · %ls", g_lastValue + 1, noAnti);
            else
                swprintf(buf, 96, anti ? L"已生效 · 混乱模式 → %d.0 · 反和谐"
                                       : L"已生效 · 混乱模式 → %d.0 · %ls", g_lastValue + 1, noAnti);
            SetTextIfChanged(g_lblStatus, buf);
        } else if (g_retailAny) {
            // 正式服但 textLocale 不是 zhCN：只做反和谐，载入界面跟着语言走不用管
            if (anti) SetTextIfChanged(g_lblStatus, L"已生效 · 反和谐（正式服）");
            else SetTextIfChanged(g_lblStatus, L"游戏运行中 · 无需处理");
        } else {
            wchar_t buf[96];
            if (anti)
                SetTextIfChanged(g_lblStatus, L"已生效 · 反和谐（无限服）");
            else {
                swprintf(buf, 96, L"游戏运行中 · %ls（无限服）", noAnti);
                SetTextIfChanged(g_lblStatus, buf);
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
static void LaunchGameEx(const wchar_t *path, const wchar_t *uid, const wchar_t *label) {
    if (path[0] == 0) {
        MessageBoxW(g_hwnd, L"找不到游戏，请先启动一次游戏。\n（未检测到运行中的 Wow.exe，注册表也无安装记录）", L"错误", MB_ICONWARNING);
        return;
    }
    int launchTarget = TargetForMode();
    wchar_t cmd[1100];
    if (BattleNetRunning())
        swprintf(cmd, 1100, L"\"%ls\" -launcherlogin -uid %ls", path, uid);
    else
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
    // 战网启动的客户端才带登录会话（父进程=Battle.net）；直接拉起 Wow.exe 无法登录。
    // 所以正式服优先走战网的命令行启动；战网没有/失败时回退直接启动。
    wchar_t bn[1024];
    if (FindBattleNetPath(bn, 1024)) {
        wchar_t cmd[1200];
        swprintf(cmd, 1200, L"\"%ls\" --exec=\"launch WoW\"", bn);
        STARTUPINFOW si;
        ZeroMemory(&si, sizeof(si));
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi;
        if (CreateProcessW(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
            CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
            LogMsg(L"已通过战网启动正式服");
            return;
        }
        LogMsg(L"战网启动失败，回退直接启动");
    }
    LaunchGameEx(g_wowPath, L"wow", L"正式服");
}
static void LaunchGameForever(void) {
    DetectWowPathForever();
    LaunchGameEx(g_wowPathForever, L"wowf", L"无限服");
}
static void ShowLaunchMenu(HWND h) {
    POINT pt;
    GetCursorPos(&pt);
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, IDM_LAUNCH_RETAIL, L"正式服");
    AppendMenuW(m, MF_STRING, IDM_LAUNCH_FOREVER, L"无限服");
    SetForegroundWindow(g_hwnd);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hwnd, NULL);
    DestroyMenu(m);
    if (cmd == IDM_LAUNCH_RETAIL) { g_launchTarget = 0; ShowWindow(g_chkChaos, SW_SHOW); InvalidateRect(g_btnStart, NULL, TRUE); }
    else if (cmd == IDM_LAUNCH_FOREVER) { g_launchTarget = 1; ShowWindow(g_chkChaos, SW_HIDE); InvalidateRect(g_btnStart, NULL, TRUE); }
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
        CreateThread(NULL, 0, WmiThread, NULL, 0, NULL);
        CreateThread(NULL, 0, PollThread, NULL, 0, NULL);
        CreateThread(NULL, 0, VerifyThread, NULL, 0, NULL);
        CreateThread(NULL, 0, UncensorWatchThread, NULL, 0, NULL);
        SetTimer(hwnd, 1, 500, NULL);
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
            BOOL down = (di->itemState & ODS_SELECTED) != 0;
            HBRUSH br = CreateSolidBrush(down ? COL_ACCENT_H : (g_btnHover ? COL_ACCENT_HV : COL_ACCENT));
            FillRect(hdc, &r, br);
            DeleteObject(br);
            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, RGB(255,255,255));
            DrawTextW(hdc, g_launchTarget ? L"▶  进入游戏（无限服）" : L"▶  进入游戏（正式服）", -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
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
            if (g_launchTarget) LaunchGameForever(); else LaunchGame();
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
