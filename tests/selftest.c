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
    unsigned char absent[] = { 4, 9 };
    check(ContainsBytes(hay, sizeof(hay), needle, sizeof(needle)) == 1, "ContainsBytes hit");
    check(ContainsBytes(hay, sizeof(hay), absent, sizeof(absent)) == 0, "ContainsBytes miss");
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
    // 模拟复用的堆内存：未执行（被跳过）的任务在汇总时不能带出垃圾计数。
    memset(qjobs, 1, sizeof(qjobs));
    for (int qi = 0; qi < 2; qi++) InitScanJob(&qjobs[qi], GetCurrentProcess());
    check(qjobs[1].result == 0 && qjobs[1].parsedWritten == 0 && qjobs[1].parsedVerified == 0 &&
          qjobs[1].parsedWriteFailed == 0 && qjobs[1].parsedUnread == 0 && qjobs[1].t2n == 0,
          "InitScanJob zeroes results of skipped job");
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

    {
        // 假 voff（邻堆同形三元组 0x230）：结构校验应拒绝并回退默认 0x120，
        // 归一化只清真正的默认值三元组，不碰 0x230 的数据。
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
            *(unsigned int *)(obj + 0x10) = 0x3F800000;
            *(unsigned int *)(obj + 0x14) = 1;
            *(unsigned int *)(obj + 0x18) = 1;
            *(unsigned int *)(obj + 0x120) = 0x3F800000;
            *(unsigned int *)(obj + 0x124) = 1;
            *(unsigned int *)(obj + 0x128) = 1;
            *(unsigned int *)(obj + 0x230) = 0x3F800000;
            *(unsigned int *)(obj + 0x234) = 1;
            *(unsigned int *)(obj + 0x238) = 1;
            HANDLE self = GetCurrentProcess();
            check(!SvcValueOffUsable(self, (ULONG_PTR)obj, 0x230), "fake voff rejected");
            check(!SvcValueOffUsable(self, (ULONG_PTR)obj, 0x121), "misaligned voff rejected");
            check(SvcValueOffUsable(self, (ULONG_PTR)obj, 0x120), "real voff accepted");
            check(SvcEffectiveValueOff(self, (ULONG_PTR)obj, 0x230, TRUE) == 0x120,
                  "fake voff falls back to default");
            ULONGLONG zeroStr = 0;
            int detail = SvcNormalizeObject(self, (ULONG_PTR)obj, 0x230, &zeroStr, TRUE);
            check(detail == 0 &&
                  *(unsigned int *)(obj + 0x10) == 0 &&
                  *(unsigned int *)(obj + 0x14) == 0 &&
                  *(unsigned int *)(obj + 0x120) == 0 &&
                  *(unsigned int *)(obj + 0x124) == 0 &&
                  *(unsigned int *)(obj + 0x230) == 0x3F800000 &&
                  *(unsigned int *)(obj + 0x234) == 1,
                  "normalize ignores fake voff and zeroes default triple");
            VirtualFree(arena, 0, MEM_RELEASE);
        }
    }
    {
        // 配置偏移一致性：合成最小 PE32+（.text/.rdata/.data 三节）。sig 位于 .text，
        // 之前 0x400 内有一条引用 .rdata 中 "overrideArchive" 的 LEA；其后 0x200 内的
        // mov [rip+disp32],bl 必须写到 .data 里的默认值字节，svc_rva 须与之配对。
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

    // 增量进程监视：NtGetNextProcess 可用时，自身可被发现，新启动的进程下一轮即出现。
    if (ProcIncrementalReady()) {
        DWORD ip[64];
        ProcIncrementalPoll(MatchSelftestProc);
        int in = ProcIncrementalList(ip, 64);
        BOOL self = FALSE;
        for (int i = 0; i < in; i++) if (ip[i] == GetCurrentProcessId()) self = TRUE;
        check(self, "ProcIncremental finds own process");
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
