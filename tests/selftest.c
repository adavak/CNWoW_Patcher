// Minimal self-test for pure/shared helpers. Includes the main source so the
// static functions are reachable without splitting the single-file build.
#define wWinMain wWinMain_unused
#include "../src/patcher.c"
#undef wWinMain

static int failures;

static BOOL MatchSelftestProc(const wchar_t *n) {
    return _wcsicmp(n, L"selftest.exe") == 0;
}
static BOOL MatchDummyProc(const wchar_t *n) {
    return _wcsicmp(n, L"cnwow_selftest_dummy.exe") == 0;
}

static void check(int cond, const char *name) {
    if (cond) {
        printf("ok: %s\n", name);
    } else {
        printf("FAIL: %s\n", name);
        failures++;
    }
}

int main(void) {
    InitializeCriticalSection(&g_logCS);
    {
        wchar_t longLine[512];
        wmemset(longLine, L'x', 511);
        longLine[511] = 0;
        LogMsg(L"%ls", longLine);
        wchar_t *log = BuildLogText();
        check(log && wcslen(log) == 161 && !wcscmp(log + 158, L"x\r\n"), "bounded log line");
        free(log);
        for (int i = 0; i < 66; i++) LogMsg(L"item%d", i);
        log = BuildLogText();
        check(log && g_logCount == 64 && !wcsncmp(log + 11, L"item2\r\n", 7)
              && wcslen(log) >= 8 && !wcscmp(log + wcslen(log) - 8, L"item65\r\n"), "log ring order");
        free(log);
        g_logCount = g_logHead = g_logStart = 0;
    }
    check(KindFromPath(L"C:\\Games\\World of Warcraft\\_retail_\\Wow.exe") == CK_RETAIL,
          "kind: retail");
    check(KindFromPath(L"C:\\Games\\World of Warcraft\\_classic_era_\\WowClassic.exe") == CK_CLASSIC_ERA,
          "kind: classic era");
    check(KindFromPath(L"C:\\Games\\World of Warcraft\\_forever_\\Wow.exe") == CK_FOREVER,
          "kind: forever");
    {
        PinRec r;
        memset(&r, 0, sizeof(r));
        DWORD pids[1] = { GetCurrentProcessId() };
        ULONGLONG st = GetProcStartTime(GetCurrentProcessId());
        r.pid = GetCurrentProcessId();
        r.start = st;
        check(st != 0 && LiveRecMatches(&r, pids, 1), "live rec matches same start");
        r.start = st + 1;
        check(!LiveRecMatches(&r, pids, 1), "live rec rejects reused pid");
    }
    {
        ULONGLONG u = 100, e = 200, c = 50;
        check(!IniUseUserFile(u, e, c), "ini: older than exe is ignored");
        check(IniUseUserFile(u + 200, e, c), "ini: newer than exe and cache wins");
        check(!IniUseUserFile(u + 200, e, u + 300), "ini: older than cache is ignored");
        check(IniUseUserFile(u + 200, 0, 0), "ini: unknown exe time still usable");
        check(!IniUseUserFile(0, e, 0), "ini: missing user file is ignored");
    }
    {
        static const char fakeIni[] = "[retail]\r\nuncensor_rva = 0x123456\r\n";
        char vb[64];
        g_resIni = (const BYTE*)fakeIni;
        g_resIniSize = (DWORD)(sizeof(fakeIni) - 1);
        check(ResIniString("retail", "uncensor_rva", vb, sizeof(vb)) && strcmp(vb, "0x123456") == 0,
              "embedded ini parse");
        g_resIni = NULL;
        g_resIniSize = 0;
    }
    {
        ClientOffsets so = { 0x123456, 0x123460, 0x123470, 0x123480, 0x120 };
        const ClientMeta *meta = MetaForKind(CK_RETAIL);
        wchar_t tmpIni[512] = L"";
        DWORD tn = GetTempPathW(512, tmpIni);
        if (tn && tn < 500) wcscat(tmpIni, L"wowharmonizer_selftest_ini.tmp");
        DeleteFileW(tmpIni);
        check(meta && tmpIni[0] && SaveOffsetsTo(tmpIni, L"retail", meta, &so, NULL), "save offsets writes ini");
        DWORD rv = 0;
        check(IniTryFile(tmpIni, L"retail", L"uncensor_rva", FALSE, &rv) && rv == 0x123456,
              "saved ini reads back");
        DeleteFileW(tmpIni);
        // Start with embedded defaults, then read the saved build without restarting.
        g_iniResolved = TRUE;
        wcscpy(g_iniCachePath, tmpIni);
        wchar_t exe[MAX_PATH] = L"", expected[64], actual[64], hash[80];
        GetModuleFileNameW(GetModuleHandleW(L"kernel32.dll"), exe, MAX_PATH);
        GetExeVersion(exe, expected, ARRAYSIZE(expected));
        check(expected[0] && SaveOffsets(CK_FOREVER, &so, exe), "first cache save");
        check(ReadRecordedBuild(CK_FOREVER, actual, 64, hash, 80) && !wcscmp(actual, expected),
              "read newly saved version without restart");
        check(!g_iniActivePath[0] && !g_savedIniPath[CK_RETAIL], "other sections retain startup source");
        wcscpy(g_iniUserPath, tmpIni);
        g_iniCachePath[0] = 0;
        check(SaveOffsets(CK_FOREVER, &so, exe) &&
              ReadRecordedBuild(CK_FOREVER, actual, 64, hash, 80) && !wcscmp(actual, expected),
              "read user file when cache unavailable");
        g_savedIniPath[CK_FOREVER] = NULL;
        g_iniUserPath[0] = 0;
        g_iniResolved = FALSE;
        DeleteFileW(tmpIni);
    }

    wchar_t dir[MAX_PATH], sub[MAX_PATH], exe[MAX_PATH], ver[64];
    GetTempPathW(MAX_PATH, dir);
    wcscat(dir, L"wowharmonizer_selftest");
    CreateDirectoryW(dir, NULL);
    swprintf(sub, MAX_PATH, L"%ls\\_retail_", dir);
    CreateDirectoryW(sub, NULL);
    swprintf(sub, MAX_PATH, L"%ls\\_classic_era_", dir);
    CreateDirectoryW(sub, NULL);

    wchar_t rootInfo[MAX_PATH];
    swprintf(rootInfo, MAX_PATH, L"%ls\\.build.info", dir);
    const char *bi = "Product!STRING:0||Version!STRING:0\r\n"
                     "wow_classic_era||1.15.9.71313\r\n"
                     "wow||12.1.7.71319\r\n";
    FILE *f = _wfopen(rootInfo, L"wb");
    if (f) {
        fwrite(bi, 1, strlen(bi), f);
        fclose(f);
    }
    swprintf(exe, MAX_PATH, L"%ls\\_retail_\\Wow.exe", dir);
    GetExeVersion(exe, ver, 64);
    check(wcscmp(ver, L"12.1.7.71319") == 0, "ini version comment picks retail row");
    swprintf(exe, MAX_PATH, L"%ls\\_classic_era_\\WowClassic.exe", dir);
    GetExeVersion(exe, ver, 64);
    check(wcscmp(ver, L"1.15.9.71313") == 0, "ini version comment picks classic_era row");

    BYTE obj[0x40];
    memset(obj, 0, sizeof(obj));
    memcpy(obj + 8, "overrideArchive", 16);
    check(ObjHasName(GetCurrentProcess(), obj, sizeof(obj)) == TRUE,
          "ObjHasName finds inline name");
    BYTE decoy[0x40];
    memset(decoy, 0, sizeof(decoy));
    memcpy(decoy + 8, "xoverrideArchive", 17);
    check(ObjHasName(GetCurrentProcess(), decoy, sizeof(decoy)) == FALSE,
          "ObjHasName rejects embedded name");

    BYTE readBuf[0x40];
    SIZE_T got = ReadObjPrefix(GetCurrentProcess(), (ULONGLONG)(ULONG_PTR)obj, readBuf, sizeof(readBuf));
    check(got == sizeof(readBuf) && memcmp(readBuf, obj, sizeof(obj)) == 0,
          "ReadObjPrefix reads object prefix");

    HMODULE base = GetModuleHandleW(NULL);
    size_t rva = (size_t)((BYTE*)&failures - (BYTE*)base);
    check(RvaWritable(GetCurrentProcess(), (BYTE*)base, (DWORD)rva, 4) == 1,
          "RvaWritable finds .data");

    // Process-enumeration cache: own process visible, cache stable, new PID seen same round.
    {
        DWORD fp[64];
        int fn = FindProcesses(MatchSelftestProc, fp, 64);
        BOOL self = FALSE;
        for (int i = 0; i < fn; i++) if (fp[i] == GetCurrentProcessId()) self = TRUE;
        check(fn > 0 && self, "FindProcesses finds own process");
        int fn2 = FindProcesses(MatchSelftestProc, fp, 64);
        check(fn2 == fn, "FindProcesses cache stable");

        wchar_t src[MAX_PATH] = L"", dst[MAX_PATH] = L"";
        GetSystemDirectoryW(src, MAX_PATH);
        wcscat(src, L"\\ping.exe");
        DWORD tn = GetTempPathW(MAX_PATH, dst);
        if (tn && tn < MAX_PATH - 40) wcscat(dst, L"cnwow_selftest_dummy.exe");
        DeleteFileW(dst);
        BOOL copied = dst[0] && CopyFileW(src, dst, FALSE);
        STARTUPINFOW si;
        PROCESS_INFORMATION pi;
        ZeroMemory(&si, sizeof(si));
        si.cb = sizeof(si);
        ZeroMemory(&pi, sizeof(pi));
        wchar_t cmd[MAX_PATH + 64];
        swprintf(cmd, MAX_PATH + 64, L"\"%ls\" -n 10 127.0.0.1", dst);
        BOOL spawned = copied && CreateProcessW(dst, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW,
                                                NULL, NULL, &si, &pi);
        if (spawned) CloseHandle(pi.hThread);
        BOOL found = FALSE;
        if (spawned) {
            ULONGLONG end = GetTickCount64() + 1500;
            do {
                int dn = FindProcesses(MatchDummyProc, fp, 64);
                for (int i = 0; i < dn; i++) if (fp[i] == pi.dwProcessId) found = TRUE;
                if (found) break;
                Sleep(10);
            } while (GetTickCount64() < end);
        }
        check(spawned && found, "FindProcesses detects new pid");
        if (spawned) {
            TerminateProcess(pi.hProcess, 0);
            WaitForSingleObject(pi.hProcess, 1000);
            CloseHandle(pi.hProcess);
        }
        if (copied) DeleteFileW(dst);
    }

    DeleteFileW(rootInfo);
    swprintf(sub, MAX_PATH, L"%ls\\_retail_", dir);
    RemoveDirectoryW(sub);
    swprintf(sub, MAX_PATH, L"%ls\\_classic_era_", dir);
    RemoveDirectoryW(sub);
    RemoveDirectoryW(dir);

    printf("%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
