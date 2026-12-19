// 纯函数/扫描辅助函数的最小自测。直接包含主源文件，
// 这样不用拆开单文件构建也能访问 static 函数。
#define wWinMain wWinMain_unused
#include "../src/patcher.c"
#undef wWinMain

#include <direct.h>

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
    {
        InitializeCriticalSection(&g_pinCS);
        ZeroMemory(g_pinPids, sizeof(g_pinPids));
        g_pinN = 0;
        g_pinPids[0].pid = 0x5E7E1001u;
        g_pinPids[0].antiSettled = FALSE;
        g_pinN = 1;
        check(!PinGetAntiSettled(g_pinPids[0].pid), "antiSettled defaults false");
        check(!PinGetAntiSettled(0x5E7E1002u), "antiSettled unknown pid false");
        PinSetAntiSettled(g_pinPids[0].pid);
        check(PinGetAntiSettled(g_pinPids[0].pid), "antiSettled set/get");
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
        DeleteCriticalSection(&g_pinCS);
    }
    unsigned char hay[] = { 1, 2, 3, 4, 5 };
    unsigned char needle[] = { 3, 4 };
    check(ContainsBytes(hay, 5, needle, 2) == 1, "ContainsBytes hit");
    check(ContainsBytes(hay, 5, needle + 1, 2) == 0, "ContainsBytes miss");
    {
        DbRecord recs[DB_MAX_REC];
        memset(recs, 0, sizeof(recs));
        strcpy(recs[0].name, "retail");
        recs[0].uncensor_rva = 0x123456;
        recs[0].svc_rva = 0x123460;
        recs[0].sig_rva = 0x123470;
        recs[0].svc_value_off = 0x120;
        recs[0].locale_db_rva = 0x63BE818;
        recs[0].violence_rva = 0x87616B4;
        wchar_t tmpDb[512] = L"";
        DWORD tn = GetTempPathW(512, tmpDb);
        if (tn && tn < 500) wcscat(tmpDb, L"cnwow_selftest_db.tmp");
        DeleteFileW(tmpDb);
        check(tmpDb[0] && DbWrite(tmpDb, recs, 1), "db write");
        DbRecord back[DB_MAX_REC];
        int bn = 0;
        check(DbRead(tmpDb, back, &bn) && bn == 1 && strcmp(back[0].name, "retail") == 0 &&
              back[0].uncensor_rva == 0x123456 && back[0].locale_db_rva == 0x63BE818 &&
              back[0].violence_rva == 0x87616B4, "db readback");
        DeleteFileW(tmpDb);
        g_dbCount = 0;
        DbMerge(recs, 1);
        check(g_dbCount == 1 && strcmp(g_dbRecs[0].name, "retail") == 0, "db merge");
        // 首次保存后从磁盘重载，确认没有退回内置记录。
        g_dbResolved = TRUE;
        wcscpy(g_dbCachePath, tmpDb);
        ClientOffsets saved = {0};
        wchar_t exePath[MAX_PATH] = L"";
        GetModuleFileNameW(GetModuleHandleW(L"kernel32.dll"), exePath, MAX_PATH);
        check(SaveOffsets(CK_RETAIL, &saved, exePath), "first db cache save");
        DbRecord expected = g_dbRecs[0];
        DbLoadRecords();
        check(g_dbCount && expected.version[0] != '?' && !memcmp(&expected, &g_dbRecs[0], sizeof(expected)),
              "reload saved db without restart");
        g_dbCachePath[0] = 0;
        check(!SaveOffsets(CK_RETAIL, &saved, NULL), "save fails when cache path unavailable");
        g_savedDbPath = NULL;
        g_dbResolved = FALSE;
        g_dbCount = 0;
        DeleteFileW(tmpDb);
    }
    {
        // AppData 配置目录真实可建、可写：用独立探针 db 走同一套 DbWrite/DbRead 落盘路径，
        // 不碰真实缓存 db。
        wchar_t dir[MAX_PATH] = L"";
        check(CliDataDir(dir, MAX_PATH), "appdata dir resolves");
        wchar_t probe[1200] = L"";
        if (dir[0]) _snwprintf(probe, 1200, L"%ls\\selftest_probe.db", dir);
        DeleteFileW(probe);
        DbRecord pr;
        memset(&pr, 0, sizeof(pr));
        strcpy(pr.name, "retail");
        pr.uncensor_rva = 0x123456;
        check(probe[0] && DbWrite(probe, &pr, 1), "appdata db writable");
        DbRecord back[DB_MAX_REC];
        int bn = 0;
        check(DbRead(probe, back, &bn) && bn == 1 && strcmp(back[0].name, "retail") == 0 &&
              back[0].uncensor_rva == 0x123456, "appdata db reads back");
        check(DeleteFileW(probe), "appdata probe cleaned up");
    }

    ClientOffsets off = { 1, 2, 0, 3, 4 };
    check(OffReady(&off) == TRUE, "OffReady ignores diagnostic region");
    g_expanPairs[0][0] = 0x06; g_expanPairs[0][1] = 0x00;
    g_expanPairs[1][0] = 0x40; g_expanPairs[1][1] = 0x3F;
    g_expanPairsValid = TRUE;
    check(g_expanPairsValid &&
          g_expanPairs[0][0] == 0x06 && g_expanPairs[0][1] == 0x00 &&
          g_expanPairs[1][0] == 0x40 && g_expanPairs[1][1] == 0x3F,
          "expan_pairs fixed values");

    unsigned char table[64];
    for (int i = 0; i < 8; i++) memcpy(table + i * 8, EMPTY8, 8);
    unsigned char entry[8] = { 6, 0, 0, 0, 11, 0, 0, 0 };
    memcpy(table + 3 * 8, entry, 8);
    check(ExactB1TableAt(table, sizeof(table), 3 * 8) == 1, "ExactB1TableAt hit");
    check(HasHashPairCluster(table, 0, sizeof(table), PAIR_65, PAIR_84) == 0,
          "HasHashPairCluster miss");

    BYTE *b0 = (BYTE*)VirtualAlloc(NULL, 64, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    BYTE *b1 = (BYTE*)VirtualAlloc(NULL, 64, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    BYTE *b2 = (BYTE*)VirtualAlloc(NULL, 64, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (b0 && b1 && b2) {
        for (int i = 0; i < 8; i++) {
            memcpy(b0 + i * 8, EMPTY8, 8);
            memcpy(b1 + i * 8, EMPTY8, 8);
            memcpy(b2 + i * 8, EMPTY8, 8);
        }
        unsigned char key6[8] = { 6, 0, 0, 0, 6, 0, 0, 0 };
        memcpy(b0, key6, 8);
        memcpy(b1, PAIR_161, 8);
        memcpy(b1 + 8, PAIR_91, 8);
        memcpy(b2, PAIR_84, 8);
        memcpy(b2 + 8, PAIR_65, 8);
        unsigned char desc[0x70];
        memset(desc, 0, sizeof(desc));
        DWORD lf = 0x3F400000;
        memcpy(desc, &lf, 4);
        memcpy(desc + 0x28, &lf, 4);
        memcpy(desc + 0x50, &lf, 4);
        ULONGLONG cap = 8, c0 = 1, c1 = 2, c2 = 2;
        ULONGLONG p0 = (ULONGLONG)(ULONG_PTR)b0;
        ULONGLONG p1 = (ULONGLONG)(ULONG_PTR)b1;
        ULONGLONG p2 = (ULONGLONG)(ULONG_PTR)b2;
        memcpy(desc + 0x08, &cap, 8); memcpy(desc + 0x10, &p0, 8); memcpy(desc + 0x18, &c0, 8);
        memcpy(desc + 0x30, &cap, 8); memcpy(desc + 0x38, &p1, 8); memcpy(desc + 0x40, &c1, 8);
        memcpy(desc + 0x58, &cap, 8); memcpy(desc + 0x60, &p2, 8); memcpy(desc + 0x68, &c2, 8);
        int pw = 0, pv = 0, pwf = 0, pun = 0;
        int wr = CheckRetailDescAt(GetCurrentProcess(), desc, sizeof(desc), 7, 0, &pw, &pv, &pwf, &pun, FALSE);
        DWORD after = 0;
        memcpy(&after, b0 + 4, 4);
        check(wr == 1 && pw == 1 && pv == 1 && after == 7,
              "descriptor path writes key 6");
    } else {
        check(0, "descriptor path allocation");
    }
    if (b0) VirtualFree(b0, 0, MEM_RELEASE);
    if (b1) VirtualFree(b1, 0, MEM_RELEASE);
    if (b2) VirtualFree(b2, 0, MEM_RELEASE);

    unsigned char scanbuf[0x100];
    memset(scanbuf, 0, sizeof(scanbuf));
    SIZE_T sj = 0x20;
    scanbuf[sj] = 0x06;
    unsigned int v0 = 0;
    memcpy(scanbuf + sj + 4, &v0, 4);
    memcpy(scanbuf + sj + 8, RAW_CDE + 8, 16);
    int sw = 0, sv = 0, swf = 0, sun = 0;
    int sr = ScanRegion(GetCurrentProcess(), scanbuf, sizeof(scanbuf), (SIZE_T)(ULONG_PTR)scanbuf,
                        7, sizeof(scanbuf), &sw, &sv, &swf, &sun, NULL, NULL, 0, 0, FALSE);
    unsigned int afterScan = 0;
    memcpy(&afterScan, scanbuf + sj + 4, 4);
    check(sr >= 1 && afterScan == 7, "ScanRegion pair filter patches raw CDE row");

    v0 = 0;
    memcpy(scanbuf + sj + 4, &v0, 4);
    int bw = 0, bv = 0, bwf = 0, bun = 0;
    int br = ScanRegion(GetCurrentProcess(), scanbuf, sizeof(scanbuf), (SIZE_T)(ULONG_PTR)scanbuf,
                        7, sizeof(scanbuf), &bw, &bv, &bwf, &bun, NULL, NULL, 0, 1, FALSE);
    unsigned int afterByte = 0;
    memcpy(&afterByte, scanbuf + sj + 4, 4);
    check(br >= 1 && afterByte == 7, "ScanRegion byte fallback patches raw CDE row");

    g_expanPairsValid = FALSE;
    v0 = 0;
    memcpy(scanbuf + sj + 4, &v0, 4);
    int iw = 0, iv = 0, iwf = 0, iun = 0;
    int ir = ScanRegion(GetCurrentProcess(), scanbuf, sizeof(scanbuf), (SIZE_T)(ULONG_PTR)scanbuf,
                        7, sizeof(scanbuf), &iw, &iv, &iwf, &iun, NULL, NULL, 0, 0, FALSE);
    unsigned int afterInvalid = 0;
    memcpy(&afterInvalid, scanbuf + sj + 4, 4);
    check(ir >= 1 && afterInvalid == 7, "ScanRegion falls back when expan_pairs invalid");
    g_expanPairs[0][0] = 0x06; g_expanPairs[0][1] = 0x00;
    g_expanPairs[1][0] = 0x40; g_expanPairs[1][1] = 0x3F;
    g_expanPairsValid = TRUE;

    ScanJob qjobs[2];
    memset(qjobs, 0, sizeof(qjobs));
    for (int qi = 0; qi < 2; qi++) {
        qjobs[qi].h = GetCurrentProcess();
        qjobs[qi].size = 0;
        qjobs[qi].scan = 0;
    }
    int qidx[2] = { 0, 1 };
    int qr = RunScanJobs(qjobs, qidx, 2);
    check(qr == 0 && qjobs[0].result == 0 && qjobs[1].result == 0,
          "RunScanJobs queue has no underrun");

    wchar_t dir[MAX_PATH], exe[MAX_PATH], wtf[MAX_PATH];
    GetTempPathW(MAX_PATH, dir);
    wcscat(dir, L"cnwow_selftest");
    CreateDirectoryW(dir, NULL);
    swprintf(wtf, MAX_PATH, L"%ls\\WTF", dir);
    CreateDirectoryW(wtf, NULL);
    swprintf(exe, MAX_PATH, L"%ls\\Wow.exe", dir);
    swprintf(wtf, MAX_PATH, L"%ls\\WTF\\Config.wtf", dir);

    const char *cfg = "; SET portal \"US\"\r\nSET portal \"US\"\r\nSET portal \"CN\"\r\n"
                      "; SET textLocale \"enUS\"\r\nSET textLocale \"enUS\"\r\n"
                      "SET textLocale \"zhCN\"\r\n";
    FILE *f = _wfopen(wtf, L"wb");
    if (f) {
        fwrite(cfg, 1, strlen(cfg), f);
        fclose(f);
    }
    wchar_t out[32] = L"";
    check(ReadWtfValue(exe, "portal", out, 32) && _wcsicmp(out, L"CN") == 0,
          "WTF last portal wins");
    check(ReadWtfValue(exe, "textLocale", out, 32) && _wcsicmp(out, L"zhCN") == 0,
          "WTF last textLocale wins");

    cfg = "SET portal \"CN\"\r\nSET textLocale \"zhCN\"\r\nSET textLocale \"enUS\r\n";
    f = _wfopen(wtf, L"wb");
    if (f) {
        fwrite(cfg, 1, strlen(cfg), f);
        fclose(f);
    }
    check(!ReadWtfValue(exe, "textLocale", out, 32),
          "WTF malformed last invalidates");

    // .build.info 多产品行：必须按客户端类型选对应 Product 行，不能只取第一行。
    wchar_t rootInfo[MAX_PATH], sub[MAX_PATH], exe2[MAX_PATH], ver[64];
    swprintf(sub, MAX_PATH, L"%ls\\_retail_", dir);
    CreateDirectoryW(sub, NULL);
    swprintf(sub, MAX_PATH, L"%ls\\_classic_era_", dir);
    CreateDirectoryW(sub, NULL);
    swprintf(rootInfo, MAX_PATH, L"%ls\\.build.info", dir);
    const char *bi = "Product!STRING:0||Version!STRING:0\r\n"
                     "wow_classic_era||1.15.9.71313\r\n"
                     "wow||12.1.7.71319\r\n";
    f = _wfopen(rootInfo, L"wb");
    if (f) {
        fwrite(bi, 1, strlen(bi), f);
        fclose(f);
    }
    swprintf(exe2, MAX_PATH, L"%ls\\_retail_\\Wow.exe", dir);
    GetExeVersion(exe2, ver, 64);
    check(wcscmp(ver, L"12.1.7.71319") == 0, "build info picks retail row");
    swprintf(exe2, MAX_PATH, L"%ls\\_classic_era_\\WowClassic.exe", dir);
    GetExeVersion(exe2, ver, 64);
    check(wcscmp(ver, L"1.15.9.71313") == 0, "build info picks classic_era row");

    HMODULE base = GetModuleHandleW(NULL);
    size_t rva = (size_t)((BYTE*)&failures - (BYTE*)base);
    check(RvaWritable(GetCurrentProcess(), (BYTE*)base, (DWORD)rva, 4) == 1,
          "RvaWritable finds .data");

    // 进程枚举缓存：本进程可见、缓存复用稳定、新出现的 PID 当轮即可发现。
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

    _wremove(wtf);
    swprintf(wtf, MAX_PATH, L"%ls\\WTF", dir);
    _wrmdir(wtf);
    _wremove(rootInfo);
    swprintf(sub, MAX_PATH, L"%ls\\_retail_", dir);
    _wrmdir(sub);
    swprintf(sub, MAX_PATH, L"%ls\\_classic_era_", dir);
    _wrmdir(sub);
    _wrmdir(dir);

    printf("%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
