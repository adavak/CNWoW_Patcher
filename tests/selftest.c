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
    InitializeCriticalSection(&g_pinCS);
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
        ZeroMemory(g_pinPids, sizeof(g_pinPids));
        g_pinN = 0;
        g_pinPids[0].pid = 0x5E7E1003u;
        g_pinN = 1;
        check(!g_pinPids[0].needRestart, "needRestart defaults false");
        PinMarkRestart(0x5E7E1004u);
        check(!g_pinPids[0].needRestart, "needRestart ignores unknown pid");
        PinMarkRestart(g_pinPids[0].pid);
        check(g_pinPids[0].needRestart, "needRestart set/get");
        ZeroMemory(g_pinPids, sizeof(g_pinPids));
        g_pinN = 0;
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
        // An existing but unreadable ini must not be replaced with a partial config.
        FILE *tf = _wfopen(tmpIni, L"wb");
        const char *orig = "[forever]\r\nuncensor_rva = 0x777\r\n";
        if (tf) { fputs(orig, tf); fclose(tf); }
        HANDLE deny = CreateFileW(tmpIni, GENERIC_READ | GENERIC_WRITE, 0, NULL,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        check(deny != INVALID_HANDLE_VALUE, "lock ini against readers");
        check(meta && tmpIni[0] && !SaveOffsetsTo(tmpIni, L"retail", meta, &so, NULL),
              "unreadable ini is not overwritten");
        if (deny != INVALID_HANDLE_VALUE) CloseHandle(deny);
        char rb[256] = "";
        FILE *rf = _wfopen(tmpIni, L"rb");
        if (rf) { size_t n = fread(rb, 1, sizeof(rb) - 1, rf); rb[n] = 0; fclose(rf); }
        check(strcmp(rb, orig) == 0, "unreadable ini unchanged");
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
        g_iniCachePath[0] = 0;
        check(!SaveOffsets(CK_FOREVER, &so, exe), "save fails when cache path unavailable");
        g_savedIniPath[CK_FOREVER] = NULL;
        g_iniResolved = FALSE;
        DeleteFileW(tmpIni);
    }
    {
        // The AppData config folder must be creatable and writable: run a probe
        // file through the same SaveOffsetsTo path without touching the real ini.
        wchar_t dir[MAX_PATH] = L"";
        check(AppDataDir(dir, MAX_PATH), "appdata dir resolves");
        wchar_t probe[1200] = L"";
        if (dir[0]) _snwprintf(probe, 1200, L"%ls\\selftest_probe.ini", dir);
        DeleteFileW(probe);
        ClientOffsets po = { 0x123456, 0x123460, 0x123470, 0x123480, 0x120 };
        const ClientMeta *m = MetaForKind(CK_RETAIL);
        check(m && probe[0] && SaveOffsetsTo(probe, L"retail", m, &po, NULL),
              "appdata ini writable");
        DWORD pv = 0;
        check(IniTryFile(probe, L"retail", L"uncensor_rva", FALSE, &pv) && pv == 0x123456,
              "appdata ini reads back");
        check(DeleteFileW(probe), "appdata probe cleaned up");
        // Startup writability probe: passes for a new or existing ini, fails on
        // a missing directory.
        wcscpy(g_iniCachePath, probe);
        check(IniWriteProbe(), "write probe passes for new file");
        FILE *pf = _wfopen(probe, L"wb");
        if (pf) { fputs("[retail]\r\n", pf); fclose(pf); }
        check(IniWriteProbe(), "write probe passes for existing ini");
        DeleteFileW(probe);
        wchar_t bad[1200] = L"";
        DWORD tn2 = GetTempPathW(1200, bad);
        if (tn2 && tn2 < 1100) wcscat(bad, L"wowharmonizer_no_such_dir_xyz\\x.ini");
        wcscpy(g_iniCachePath, bad);
        check(!IniWriteProbe(), "write probe fails on missing dir");
        g_iniCachePath[0] = 0;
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

    // Incremental process watch: when NtGetNextProcess is available, own
    // process is found and a newly started process shows up on the next poll.
    if (ProcIncrementalReady()) {
        DWORD ip[64];
        ProcIncrementalPoll(MatchSelftestProc);
        int in = ProcIncrementalList(ip, 64);
        BOOL self = FALSE;
        for (int i = 0; i < in; i++) if (ip[i] == GetCurrentProcessId()) self = TRUE;
        check(self, "ProcIncremental finds own process");
        // Switch to dummy matching, advance the cursor to the current tail, then spawn.
        ProcIncrementalPoll(MatchDummyProc);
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
                ProcIncrementalPoll(MatchDummyProc);
                int dn = ProcIncrementalList(ip, 64);
                for (int i = 0; i < dn; i++) if (ip[i] == pi.dwProcessId) found = TRUE;
                if (found) break;
                Sleep(10);
            } while (GetTickCount64() < end);
        }
        check(spawned && found, "ProcIncremental detects new pid");
        if (spawned) {
            TerminateProcess(pi.hProcess, 0);
            WaitForSingleObject(pi.hProcess, 1000);
            CloseHandle(pi.hProcess);
        }
        if (copied) DeleteFileW(dst);
    } else {
        printf("skip: NtGetNextProcess unavailable\n");
    }
    check(wcscmp(SkipText(8), L"unknown region") == 0, "skip text: unknown region");
    check(wcscmp(SkipText(9), L"object not found") == 0, "skip text: object not found");
    check(wcscmp(SkipText(10), L"object name mismatch") == 0, "skip text: object name mismatch");
    check(wcscmp(SkipText(11), L"bool pair mismatch") == 0, "skip text: bool pair mismatch");
    check(wcscmp(SkipText(12), L"triple mismatch") == 0, "skip text: triple mismatch");
    check(wcscmp(SkipText(13), L"object read failed") == 0, "skip text: object read failed");
    check(wcscmp(SkipText(14), L"default byte mismatch") == 0, "skip text: default byte mismatch");
    check(wcscmp(SkipText(15), L"cvar value mismatch") == 0, "skip text: cvar value mismatch");
    {
        BYTE o[0x400];
        ULONGLONG oneStr = 0;
        memset(o, 0, sizeof(o));
        memcpy(o + 0x20, "overrideArchive", 16);
        check(SvcNormalizeObject(GetCurrentProcess(), 0, 0x120, &oneStr, FALSE) == ANTI_DETAIL_NO_OBJECT,
              "SvcNormalizeObject reports missing object");
        check(SvcNormalizeObject(GetCurrentProcess(), (ULONGLONG)(ULONG_PTR)o, 0x120, &oneStr, FALSE) == 0,
              "SvcNormalizeObject accepts named object");
        check(*(DWORD*)(o + 0x120) == 0x3F800000 && *(DWORD*)(o + 0x124) == 1 && *(DWORD*)(o + 0x128) == 1,
              "SvcNormalizeObject writes value triple");
        *(DWORD*)(o + 0x120) = 7;
        check(SvcNormalizeObject(GetCurrentProcess(), (ULONGLONG)(ULONG_PTR)o, 0x120, &oneStr, FALSE) == ANTI_DETAIL_TRIPLE,
              "SvcNormalizeObject reports bad triple");
        // RealSvcPtrEx validates the object name and reports why a lookup failed.
        struct { BYTE pad[8]; ULONGLONG ptr; BYTE obj[0x400]; } b;
        int why = 0;
        memset(&b, 0, sizeof(b));
        b.ptr = (ULONGLONG)(ULONG_PTR)b.obj;
        memcpy(b.obj + 0x20, "overrideArchive", 16);
        check(RealSvcPtrEx(GetCurrentProcess(), (BYTE*)&b, 8, &why) == b.ptr && why == 0,
              "RealSvcPtrEx accepts named object");
        memcpy(b.obj + 0x20, "notTheName", 10);
        check(RealSvcPtrEx(GetCurrentProcess(), (BYTE*)&b, 8, &why) == 0 && why == ANTI_DETAIL_NAME,
              "RealSvcPtrEx reports name mismatch");
        check(RealSvcPtrEx(GetCurrentProcess(), (BYTE*)0x10, 0x20, &why) == 0 && why == ANTI_DETAIL_READ,
              "RealSvcPtrEx reports read failure");
        check(RealSvcPtrEx(GetCurrentProcess(), (BYTE*)&b, 0, &why) == 0 && why == ANTI_DETAIL_NO_OBJECT,
              "RealSvcPtrEx reports bad rva");
    }
    {
        // Fake voff (neighbouring look-alike triple at 0x230): the layout check
        // rejects it, falls back to the default 0x120 and leaves 0x230 alone.
        unsigned char *arena = (unsigned char *)VirtualAlloc(
            NULL, 0x4000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        check(arena != NULL, "svc voff test alloc");
        if (arena) {
            memset(arena, 0, 0x4000);
            unsigned char *obj = arena + 0x1000;
            unsigned char *oneLit = arena + 0x800;
            oneLit[0] = '1';
            memcpy(obj + 0x88, "overrideArchive", 16);
            *(ULONGLONG *)(obj + 0x08) = (ULONGLONG)(ULONG_PTR)oneLit;
            *(ULONGLONG *)(obj + 0x50) = (ULONGLONG)(ULONG_PTR)oneLit;
            *(ULONGLONG *)(obj + 0x118) = (ULONGLONG)(ULONG_PTR)oneLit;
            *(ULONGLONG *)(obj + 0x160) = (ULONGLONG)(ULONG_PTR)oneLit;
            *(unsigned int *)(obj + 0x120) = 0x3F800000;
            *(unsigned int *)(obj + 0x124) = 1;
            *(unsigned int *)(obj + 0x128) = 1;
            *(unsigned int *)(obj + 0x230) = 0x12345678;
            *(unsigned int *)(obj + 0x234) = 5;
            HANDLE self = GetCurrentProcess();
            check(!SvcValueOffUsable(self, (ULONG_PTR)obj, 0x230), "fake voff rejected");
            check(!SvcValueOffUsable(self, (ULONG_PTR)obj, 0x121), "misaligned voff rejected");
            check(SvcValueOffUsable(self, (ULONG_PTR)obj, 0x120), "real voff accepted");
            check(SvcEffectiveValueOff(self, (ULONG_PTR)obj, 0x230, TRUE) == 0x120,
                  "fake voff falls back to default");
            ULONGLONG oneStr = 0;
            int detail = SvcNormalizeObject(self, (ULONG_PTR)obj, 0x230, &oneStr, TRUE);
            check(detail == 0 &&
                  *(unsigned int *)(obj + 0x10) == 0x3F800000 &&
                  *(unsigned int *)(obj + 0x120) == 0x3F800000 &&
                  *(unsigned int *)(obj + 0x230) == 0x12345678 &&
                  *(unsigned int *)(obj + 0x234) == 5,
                  "normalize ignores fake voff and writes the default triple");
            VirtualFree(arena, 0, MEM_RELEASE);
        }
    }
    {
        // Configured-offset consistency: synthetic minimal PE32+ (.text/.rdata/.data).
        // sig lives in .text with a RIP-relative LEA to "overrideArchive" in
        // .rdata within the preceding 0x400 bytes; the mov [rip+disp32],bl within
        // the next 0x200 bytes must target the default byte in .data and svc_rva
        // must pair with it.
        unsigned char *img = (unsigned char *)VirtualAlloc(
            NULL, 0x4000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        check(img != NULL, "config verify test alloc");
        if (img) {
            memset(img, 0, 0x4000);
            IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER*)img;
            dos->e_magic = IMAGE_DOS_SIGNATURE;
            dos->e_lfanew = 0x100;
            *(DWORD*)(img + 0x100) = IMAGE_NT_SIGNATURE;
            IMAGE_FILE_HEADER *fh = (IMAGE_FILE_HEADER*)(img + 0x104);
            fh->Machine = IMAGE_FILE_MACHINE_AMD64;
            fh->NumberOfSections = 3;
            fh->SizeOfOptionalHeader = sizeof(IMAGE_OPTIONAL_HEADER64);
            IMAGE_OPTIONAL_HEADER64 *opt = (IMAGE_OPTIONAL_HEADER64*)(img + 0x118);
            opt->Magic = IMAGE_NT_OPTIONAL_HDR64_MAGIC;
            opt->SizeOfImage = 0x4000;
            opt->SizeOfHeaders = 0x1000;
            IMAGE_SECTION_HEADER *sec = (IMAGE_SECTION_HEADER*)(img + 0x118 + sizeof(IMAGE_OPTIONAL_HEADER64));
            memcpy(sec[0].Name, ".text", 6);
            sec[0].VirtualAddress = 0x1000;
            sec[0].Misc.VirtualSize = 0x1000;
            sec[0].Characteristics = IMAGE_SCN_CNT_CODE | IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ;
            memcpy(sec[1].Name, ".rdata", 7);
            sec[1].VirtualAddress = 0x2000;
            sec[1].Misc.VirtualSize = 0x1000;
            sec[1].Characteristics = IMAGE_SCN_CNT_INITIALIZED_DATA | IMAGE_SCN_MEM_READ;
            memcpy(sec[2].Name, ".data", 6);
            sec[2].VirtualAddress = 0x3000;
            sec[2].Misc.VirtualSize = 0x1000;
            sec[2].Characteristics = IMAGE_SCN_CNT_INITIALIZED_DATA | IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE;
            DWORD sigRva = 0x1100, uncRva = 0x3100, svcRva = uncRva - 0xB8;
            memcpy(img + 0x2010, "overrideArchive", 16);
            DWORD leaRva = sigRva - 0x10;
            img[leaRva] = 0x48; img[leaRva + 1] = 0x8D; img[leaRva + 2] = 0x05;
            int ld = (int)(0x2010 - (leaRva + 7));
            memcpy(img + leaRva + 3, &ld, 4);
            unsigned char *sig = img + sigRva;
            sig[0] = 0x0F; sig[1] = 0x94; sig[2] = 0xC3;
            const SIZE_T st = 8;
            sig[st] = 0x88; sig[st + 1] = 0x1D;
            int disp = (int)(uncRva - (sigRva + (DWORD)st + 6));
            memcpy(sig + st + 2, &disp, 4);
            HANDLE self = GetCurrentProcess();
            BOOL sigOk = FALSE;
            check(VerifyConfiguredOffsets(self, img, sigRva, uncRva, svcRva, &sigOk, NULL) && sigOk,
                  "config verify accepts consistent offsets");
            check(!VerifyConfiguredOffsets(self, img, sigRva, uncRva + 8, svcRva + 8, &sigOk, NULL) && sigOk,
                  "config verify rejects wrong destination");
            check(!VerifyConfiguredOffsets(self, img, sigRva, uncRva, svcRva + 8, &sigOk, NULL) && sigOk,
                  "config verify rejects unpaired svc");
            img[uncRva] = 2;
            check(!VerifyConfiguredOffsets(self, img, sigRva, uncRva, svcRva, &sigOk, NULL) && sigOk,
                  "config verify rejects invalid default byte");
            img[uncRva] = 0;
            BYTE savedLea[7];
            memcpy(savedLea, img + leaRva, 7);
            memset(img + leaRva, 0x90, 7);
            check(!VerifyConfiguredOffsets(self, img, sigRva, uncRva, svcRva, &sigOk, NULL) && sigOk,
                  "config verify requires overrideArchive reference");
            memcpy(img + leaRva, savedLea, 7);
            PeLayout a, b;
            check(PeLoadMem(self, img, &a), "PeLoadMem parses synthetic image");
            b = a;
            check(PeSameImage(&a, &b), "PeSameImage identical");
            b.timeDateStamp ^= 1;
            check(!PeSameImage(&a, &b), "PeSameImage rejects timestamp change");
            b = a;
            b.secs[0].VirtualAddress += 0x1000;
            check(!PeSameImage(&a, &b), "PeSameImage rejects section move");
            sig[2] = 0x90;
            check(!VerifyConfiguredOffsets(self, img, sigRva, uncRva, svcRva, &sigOk, NULL) && !sigOk,
                  "config verify rejects broken signature");
            sig[2] = 0xC3;
            VirtualFree(img, 0, MEM_RELEASE);
        }
    }
    {
        wchar_t *diag = BuildDiagnosticText();
        check(diag && wcsstr(diag, L"WoW Harmonizer") && wcsstr(diag, L"offsets:"),
              "diagnostic text includes header and offsets");
        free(diag);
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
