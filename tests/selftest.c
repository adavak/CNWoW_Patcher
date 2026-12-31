// 纯函数/扫描辅助函数的最小自测。直接包含主源文件，
// 这样不用拆开单文件构建也能访问 static 函数。
#include <stdio.h>
#include <wchar.h>

// 只在自测中统计计算 SHA256 时打开测试文件的次数。
static const wchar_t *trackedExe;
static int exeOpens;
static FILE *SelftestOpen(const wchar_t *path, const wchar_t *mode) {
    if (trackedExe && !wcscmp(path, trackedExe)) exeOpens++;
    return _wfopen(path, mode);
}

#define _wfopen SelftestOpen
#define wWinMain wWinMain_unused
#include "../src/patcher.c"
#undef wWinMain
#undef _wfopen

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

// 每次自测只使用自己创建的目录，不删除 %TEMP% 中的同名文件。
static BOOL CreateTestDir(wchar_t *dir) {
    wchar_t root[MAX_PATH];
    if (!TempDir(root, ARRAYSIZE(root))) return FALSE;
    int n = swprintf(dir, MAX_PATH, L"%lscnwow-%lu-%llu", root, GetCurrentProcessId(), GetTickCount64());
    // 为最长的客户端子路径留出空间。
    return n > 0 && n + ARRAYSIZE(L"\\_classic_era_\\WowClassic.exe") <= MAX_PATH &&
           CreateDirectoryW(dir, NULL);
}
static BOOL TmpIniPath(wchar_t *out, const wchar_t *dir, const wchar_t *leaf) {
    int n = swprintf(out, MAX_PATH, L"%ls\\%ls", dir, leaf);
    return n > 0 && n < MAX_PATH;
}
static BOOL TmpFileWrite(const wchar_t *path, const char *text) {
    FILE *f = _wfopen(path, L"wb");
    if (!f) return FALSE;
    size_t len = strlen(text);
    BOOL ok = fwrite(text, 1, len, f) == len;
    if (fclose(f) != 0) ok = FALSE;
    return ok;
}
static BOOL TmpFileRead(const wchar_t *path, char *buf, size_t cap) {
    if (!buf || cap < 2) return FALSE;
    buf[0] = 0;
    FILE *f = _wfopen(path, L"rb");
    if (!f) return FALSE;
    size_t n = fread(buf, 1, cap, f);
    BOOL ok = n && n < cap && feof(f) && !ferror(f) && !memchr(buf, 0, n);
    if (fclose(f) != 0) ok = FALSE;
    buf[ok ? n : 0] = 0;
    return ok;
}

static void TestPinState(void) {
    {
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
    }
    {
        // 已抓取偏移/版本变化后须重启游戏：标记后看门狗不得重试本进程。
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
}

static void TestClientData(void) {
    {
        // 注入 stub：合法形态才清零各视图和字符串槽；错误形态绝不碰对象。
        unsigned char *page = (unsigned char *)VirtualAlloc(
            NULL, 0x4000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        check(page != NULL, "inject stub test alloc");
        if (page) {
            memset(page, 0, 0x4000);
            unsigned char *obj = page + 0x2000;
            void *slot = obj;
            unsigned char defVal = 1;
            unsigned char *stop = page + 0x1000;
            unsigned char *zeroStr = page + 0x1100;
            stop[0] = 1;
            zeroStr[0] = '0'; zeroStr[1] = 0;
            memcpy(obj + 0x88, "overrideArchive", 16);
            *(unsigned int *)(obj + 0x10) = 0x3F800000;
            *(unsigned int *)(obj + 0x14) = 1;
            *(unsigned int *)(obj + 0x18) = 1;
            *(unsigned int *)(obj + 0x120) = 0x3F800000;
            *(unsigned int *)(obj + 0x124) = 1;
            *(unsigned int *)(obj + 0x128) = 1;
            int n = BuildInjectStub(page, 0x1000, (ULONGLONG)(ULONG_PTR)&slot,
                                    (ULONGLONG)(ULONG_PTR)&defVal,
                                    (ULONGLONG)(ULONG_PTR)stop,
                                    (ULONGLONG)(ULONG_PTR)zeroStr, 0x120, TRUE);
            check(n > 0, "inject stub builds");
            if (n > 0) {
                ((void (*)(void))(void *)page)();
                check(defVal == 0 &&
                      *(unsigned int *)(obj + 0x10) == 0 &&
                      *(unsigned int *)(obj + 0x14) == 0 &&
                      *(unsigned int *)(obj + 0x18) == 0 &&
                      *(unsigned int *)(obj + 0x120) == 0 &&
                      *(unsigned int *)(obj + 0x124) == 0 &&
                      *(unsigned int *)(obj + 0x128) == 0,
                      "inject stub zeroes validated numeric views");
                check(*(ULONGLONG *)(obj + 0x08) == (ULONGLONG)(ULONG_PTR)zeroStr &&
                      *(ULONGLONG *)(obj + 0x50) == (ULONGLONG)(ULONG_PTR)zeroStr &&
                      *(ULONGLONG *)(obj + 0x118) == (ULONGLONG)(ULONG_PTR)zeroStr &&
                      *(ULONGLONG *)(obj + 0x160) == (ULONGLONG)(ULONG_PTR)zeroStr,
                      "inject stub zeroes validated string views");

                // fullViews 以 bool 对为主判据；三元组不合法时仍清主视图，只跳过三元组。
                memset(obj, 0, 0x400);
                memcpy(obj + 0x88, "overrideArchive", 16);
                *(unsigned int *)(obj + 0x10) = 0x3F800000;
                *(unsigned int *)(obj + 0x14) = 1;
                *(unsigned int *)(obj + 0x18) = 1;
                *(unsigned int *)(obj + 0x120) = 0x12345678;
                *(unsigned int *)(obj + 0x124) = 5;
                *(unsigned int *)(obj + 0x128) = 6;
                defVal = 1;
                ((void (*)(void))(void *)page)();
                check(defVal == 0 &&
                      *(unsigned int *)(obj + 0x10) == 0 &&
                      *(unsigned int *)(obj + 0x14) == 0 &&
                      *(unsigned int *)(obj + 0x18) == 0 &&
                      *(unsigned int *)(obj + 0x120) == 0x12345678 &&
                      *(unsigned int *)(obj + 0x124) == 5 &&
                      *(unsigned int *)(obj + 0x128) == 6 &&
                      *(ULONGLONG *)(obj + 0x08) == (ULONGLONG)(ULONG_PTR)zeroStr,
                      "inject stub mismatched triple keeps main views");

                memset(obj, 0, 0x400);
                memcpy(obj + 0x88, "overrideArchive", 16);
                *(unsigned int *)(obj + 0x10) = 2;
                *(unsigned int *)(obj + 0x150) = 0x12345678;
                defVal = 1;
                ((void (*)(void))(void *)page)();
                check(defVal == 0 &&
                      *(unsigned int *)(obj + 0x10) == 2 &&
                      *(unsigned int *)(obj + 0x150) == 0x12345678,
                      "inject stub rejects invalid object shape");
            }
            VirtualFree(page, 0, MEM_RELEASE);
        }
    }
    {
        // 注入整条路径回归：stub 写入游戏对象的字符串槽不能指向随后被释放的代码页。
        // 构造假服务对象，注入返回并等待片刻后槽指针仍须可读且内容为 "0"。
        unsigned char *arena = (unsigned char *)VirtualAlloc(
            NULL, 0x4000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        check(arena != NULL, "inject writer test alloc");
        if (arena) {
            memset(arena, 0, 0x4000);
            unsigned char *obj = arena + 0x1000;
            DWORD svcRva = 0x100, defRva = 0x200, voff = 0x120;
            *(ULONGLONG *)(arena + svcRva) = (ULONGLONG)(ULONG_PTR)obj;
            arena[defRva] = 1;
            memcpy(obj + 0x88, "overrideArchive", 16);
            *(unsigned int *)(obj + 0x10) = 0x3F800000;
            *(unsigned int *)(obj + 0x14) = 1;
            *(unsigned int *)(obj + 0x18) = 1;
            *(unsigned int *)(obj + voff) = 0x3F800000;
            *(unsigned int *)(obj + voff + 4) = 1;
            *(unsigned int *)(obj + voff + 8) = 1;
            BOOL ok = InjectSvcWriter(GetCurrentProcessId(), arena, svcRva, defRva,
                                      voff, TRUE, 200);
            Sleep(30);
            ULONGLONG p0 = *(volatile ULONGLONG *)(obj + 0x08);
            char z[2] = { '?', '?' };
            SIZE_T zg = 0;
            BOOL readable = p0 && ReadProcessMemory(GetCurrentProcess(), (LPCVOID)(ULONG_PTR)p0,
                                                    z, 2, &zg) && zg == 2;
            check(ok && arena[defRva] == 0 &&
                  *(unsigned int *)(obj + 0x10) == 0 &&
                  *(unsigned int *)(obj + 0x14) == 0 &&
                  *(unsigned int *)(obj + 0x18) == 0,
                  "inject writer zeroes views and default byte");
            check(*(ULONGLONG *)(obj + 0x08) == p0 &&
                  *(ULONGLONG *)(obj + 0x50) == p0 &&
                  *(ULONGLONG *)(obj + 0x118) == p0 &&
                  *(ULONGLONG *)(obj + 0x160) == p0 &&
                  readable && z[0] == '0' && z[1] == 0,
                  "inject writer string slots stay readable");
            VirtualFree(arena, 0, MEM_RELEASE);
        }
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
}

static void TestHelpers(void) {
    {
        g_chaosOn = FALSE;
        g_chaosFixed = 0;
        check(TargetForProcess(0) == CURRENT_EXPANSION, "expansion default is current expansion");
        g_chaosOn = TRUE;
        g_chaosFixed = 1;
        check(TargetForProcess(0) == 0, "expansion fixed lower bound");
        g_chaosFixed = EXPANSION_COUNT;
        check(TargetForProcess(0) == EXPANSION_COUNT - 1, "expansion fixed upper bound");
        g_chaosFixed = 0;
        int rr = TargetForProcess(0);
        check(rr >= 0 && rr < EXPANSION_COUNT, "expansion random in range");
        g_chaosOn = FALSE;
        g_chaosFixed = 0;
    }
    {
        wchar_t *diag = BuildDiagnosticText();
        check(diag && wcsstr(diag, L"CN-WoW Patcher") && wcsstr(diag, L"offsets:"),
              "diagnostic text includes header and offsets");
        free(diag);
    }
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
        g_logCount = g_logHead = 0;
    }
    unsigned char hay[] = { 1, 2, 3, 4, 5 };
    unsigned char needle[] = { 3, 4 };
    unsigned char absent[] = { 4, 9 };
    check(ContainsBytes(hay, sizeof(hay), needle, sizeof(needle)) == 1, "ContainsBytes hit");
    check(ContainsBytes(hay, sizeof(hay), absent, sizeof(absent)) == 0, "ContainsBytes miss");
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
        static const char fakeIni[] = "[retail]\r\nuncensor_rva = 0x123456\r\n";
        char vb[64];
        g_resIni = (const BYTE*)fakeIni;
        g_resIniSize = (DWORD)(sizeof(fakeIni) - 1);
        check(ResIniString("retail", "uncensor_rva", vb, sizeof(vb)) && strcmp(vb, "0x123456") == 0,
              "embedded ini parse");
        g_resIni = NULL;
        g_resIniSize = 0;
    }
}

static void TestSavedOffsets(const wchar_t *dir) {
    {
        ClientOffsets so = { .uncensor_rva = 0x123456, .svc_rva = 0x123460,
                             .region_rva = 0x123470, .sig_rva = 0x123480,
                             .svc_value_off = 0x120 };
        const ClientMeta *meta = MetaForKind(CK_RETAIL);
        wchar_t tmpIni[MAX_PATH];
        check(TmpIniPath(tmpIni, dir, L"ini.tmp"), "temp ini path");
        check(meta && tmpIni[0] && SaveOffsetsTo(tmpIni, L"retail", meta, &so, NULL), "save offsets writes ini");
        DWORD rv = 0;
        check(IniTryU32(tmpIni, L"retail", L"uncensor_rva", FALSE, &rv) && rv == 0x123456,
              "saved ini reads back");
        check(!IniTryU32(tmpIni, L"retail", L"svc_value_off", TRUE, &rv),
              "saved ini omits default svc_value_off");
        {
            char rbuf[1024];
            check(TmpFileRead(tmpIni, rbuf, sizeof(rbuf)), "read temp ini");
            check(strstr(rbuf, "\r\nlocale_db_rva =") != NULL &&
                  strstr(rbuf, "\r\n locale_db_rva") == NULL,
                  "saved ini locale line clean");
            check(strstr(rbuf, "expan_pairs") == NULL,
                  "invalid expan_pairs not written");
        }
        // 非默认值才写，且排在该段最后（violence_rva 之后、段尾空行之前）。
        so.svc_value_off = 0x140;
        check(SaveOffsetsTo(tmpIni, L"retail", meta, &so, NULL),
              "save offsets writes non-default svc_value_off");
        {
            char rbuf[1024];
            check(TmpFileRead(tmpIni, rbuf, sizeof(rbuf)), "read temp ini");
            const char *pv = strstr(rbuf, "violence_rva = 0x");
            const char *po = strstr(rbuf, "svc_value_off = 0x140");
            check(pv && po && pv < po &&
                  strncmp(po + strlen("svc_value_off = 0x140"), "\r\n\r\n", 4) == 0,
                  "non-default svc_value_off at section end");
        }
        // 更新目标段时去掉同名旧段，保留缩进的相邻段和相似段名。
        const char *mixed = "\xEF\xBB\xBF \t[ ReTaIl ] \nregion_rva=0x20000\n"
                            " \t[forever]\nversion=1.2.3.4\n[RETAIL]\nregion_rva=0x30000\n"
                            "[retail_extra]\nkeep=1";
        char buf[1024];
        check(TmpFileWrite(tmpIni, mixed) && SaveOffsetsTo(tmpIni, L"retail", meta, &so, NULL) &&
              TmpFileRead(tmpIni, buf, sizeof(buf)) && !strstr(buf, "region_rva=0x") &&
              !strchr(buf, '\r') && IniTryU32(tmpIni, L"retail", L"region_rva", FALSE, &rv) &&
              rv == so.region_rva && strstr(buf, " \t[forever]\nversion=1.2.3.4\n[retail_extra]\nkeep=1"),
              "replace mixed-case sections without losing neighbors or LF");
        DeleteFileW(tmpIni);
    }
    {
        // 载入界面锚点只用于正式服：其它客户端保存时不应写 locale_db_rva。
        ClientOffsets fo = { .uncensor_rva = 0x123456, .svc_rva = 0x123460, .region_rva = 0x123470,
                             .sig_rva = 0x123480, .locale_db_rva = 0x63BE818, .svc_value_off = 0x120 };
        const ClientMeta *fm = MetaForKind(CK_FOREVER);
        wchar_t tmpIni[MAX_PATH];
        check(TmpIniPath(tmpIni, dir, L"locale.tmp"), "temp ini path");
        check(fm && SaveOffsetsTo(tmpIni, L"forever", fm, &fo, NULL), "save non-retail section");
        wchar_t lv[64] = L"";
        check(!IniGetString(tmpIni, L"forever", L"locale_db_rva", lv, 64),
              "non-retail save omits locale_db_rva");
        DeleteFileW(tmpIni);
        // 启动时没有缓存 ini，首次保存后不重启也能读到新版本；只写 AppData 缓存。
        g_iniResolved = TRUE;
        wcscpy(g_iniCachePath, tmpIni);
        wchar_t exe[MAX_PATH] = L"", expected[64], actual[64], hash[80];
        GetModuleFileNameW(GetModuleHandleW(L"kernel32.dll"), exe, MAX_PATH);
        GetExeVersion(exe, expected, ARRAYSIZE(expected));
        trackedExe = exe;
        check(expected[0] && SaveOffsets(CK_FOREVER, &fo, exe), "first cache save");
        trackedExe = NULL;
        check(exeOpens > 0, "normal save opens client for hashing");
        check(ReadRecordedBuild(CK_FOREVER, actual, 64, hash, 80) && !wcscmp(actual, expected) &&
              wcslen(hash) == 64 && wcsspn(hash, L"0123456789ABCDEFabcdef") == 64,
              "read newly saved version and hash without restart");
        check(IniGetString(tmpIni, L"settings", L"app_ver", lv, 64) && !wcscmp(lv, APP_VER) &&
              !IniGetString(tmpIni, L"settings", L"inject_ver", lv, 64),
              "first save includes settings without binding default choice");
        check(!g_iniActivePath[0] && !g_savedIniPath[CK_RETAIL], "other sections retain startup source");
        g_iniCachePath[0] = 0;
        check(!SaveOffsets(CK_FOREVER, &fo, exe), "save fails when cache path unavailable");
        g_savedIniPath[CK_FOREVER] = NULL;
        g_iniResolved = FALSE;
        DeleteFileW(tmpIni);
    }
}

static void TestWriteProbe(const wchar_t *dir) {
    // 在实际配置目录保留系统分配的唯一文件名，不覆盖用户文件或其他自测的探针。
    wchar_t base[MAX_PATH], probe[MAX_PATH];
    BOOL ready = AppDataDir(base, ARRAYSIZE(base)) && GetTempFileNameW(base, L"cwp", 0, probe);
    check(ready, "appdata dir resolves");
    if (ready) {
        const ClientMeta *m = MetaForKind(CK_RETAIL);
        ClientOffsets po = { .uncensor_rva = 0x123456, .svc_rva = 0x123460,
                             .region_rva = 0x123470, .sig_rva = 0x123480, .svc_value_off = 0x120 };
        check(m && SaveOffsetsTo(probe, L"retail", m, &po, NULL),
              "appdata ini writable");
        DWORD pv = 0;
        check(IniTryU32(probe, L"retail", L"uncensor_rva", FALSE, &pv) && pv == 0x123456,
              "appdata ini reads back");
        g_injectAllowed = TRUE;
        check(IniWriteSettings(probe), "appdata settings writable");
        g_injectAllowed = FALSE;
        check(IniTryU32(probe, L"settings", L"inject", TRUE, &pv) && pv == 1,
              "appdata settings reads back");
        check(DeleteFileW(probe), "appdata probe cleaned up");
    }
    // 可写性探测还会创建 .probe.tmp，在本次自测的目录内检查。
    TmpIniPath(g_iniCachePath, dir, L"probe.ini");
    check(IniWriteProbe(), "write probe passes for new file");
    check(TmpFileWrite(g_iniCachePath, "[settings]\r\n"), "write probe ini");
    check(IniWriteProbe(), "write probe passes for existing ini");
    DeleteFileW(g_iniCachePath);
    TmpIniPath(g_iniCachePath, dir, L"missing\\x.ini");
    check(!IniWriteProbe(), "write probe fails on missing dir");
    g_iniCachePath[0] = 0;
}

static void TestSettings(const wchar_t *dir) {
    {
        // 共用设置统一写到最上端 [settings]；旧格式散落在各段的键被清掉，
        // 注释与其余键保留；文件不存在时创建只含 [settings] 的最小段。
        wchar_t tmpIni[MAX_PATH];
        check(TmpIniPath(tmpIni, dir, L"inject.tmp"), "temp ini path");
        const char *src = "; note\r\n[retail]\r\nuncensor_rva = 0x55\r\ninject = 1\r\ninject_ver = old\r\n\r\n[forever]\r\ninject = 1\r\n";
        check(TmpFileWrite(tmpIni, src), "write temp ini");
        g_injectManualOff = g_exitAfterGame = TRUE;
        check(IniWriteSettings(tmpIni), "settings write saves ini");
        DWORD iv = 1;
        wchar_t ivs[64] = L"";
        check(IniTryU32(tmpIni, L"settings", L"inject", TRUE, &iv) && iv == 0,
              "settings write inject in [settings]");
        check(IniTryU32(tmpIni, L"settings", L"exit_after_game", TRUE, &iv) && iv == 1,
              "settings write exit in [settings]");
        check(IniGetString(tmpIni, L"settings", L"inject_ver", ivs, 64) &&
              wcscmp(ivs, APP_VER) == 0, "settings write version in [settings]");
        wchar_t lv[64] = L"";
        check(!IniTryU32(tmpIni, L"retail", L"inject", TRUE, &iv) &&
              !IniGetString(tmpIni, L"retail", L"inject_ver", lv, 64) &&
              !IniTryU32(tmpIni, L"forever", L"inject", TRUE, &iv),
              "settings write removes legacy keys");
        {
            char buf[512];
            check(TmpFileRead(tmpIni, buf, sizeof(buf)), "read temp ini");
            const char *ps = strstr(buf, "[settings]");
            const char *pr = strstr(buf, "[retail]");
            check(strstr(buf, "; note\r\n") != NULL &&
                  strstr(buf, "uncensor_rva = 0x55\r\n") != NULL,
                  "settings write keeps other lines");
            check(ps == buf && pr && ps < pr, "settings section before preamble and client");
        }
        DeleteFileW(tmpIni);
        g_injectManualOff = FALSE;
        g_injectAllowed = TRUE;
        check(IniWriteSettings(tmpIni), "settings write creates minimal ini");
        g_injectAllowed = g_exitAfterGame = FALSE;
        iv = 0;
        check(IniTryU32(tmpIni, L"settings", L"inject", TRUE, &iv) && iv == 1 &&
              IniTryU32(tmpIni, L"settings", L"exit_after_game", TRUE, &iv) && iv == 1,
              "settings write reads back minimal ini");
        DeleteFileW(tmpIni);
    }
    {
        wchar_t tmpIni[MAX_PATH];
        check(TmpIniPath(tmpIni, dir, L"bom.tmp"), "temp ini path");
        const char *src = "\xEF\xBB\xBF[settings]\nexit_after_game=1\n; first\n# second\n";
        const char *prefix = "\xEF\xBB\xBF\n[settings]\n";
        char before[256], after[256];
        DWORD v;
        check(TmpFileWrite(tmpIni, src) && IniReconcileOnUpdate(tmpIni) == INI_READY &&
              IniTryU32(tmpIni, L"settings", L"exit_after_game", TRUE, &v) && v == 1,
              "startup recovers settings attached to UTF-8 BOM");
        check(TmpFileRead(tmpIni, before, sizeof(before)) && !strncmp(before, prefix, strlen(prefix)) &&
              strstr(before, "; first\n# second\n") && !strchr(before, '\r') &&
              IniWriteSettings(tmpIni) && TmpFileRead(tmpIni, after, sizeof(after)) && !strcmp(before, after),
              "BOM, comments and LF stay stable across saves");
        DeleteFileW(tmpIni);
    }
    {
        // 文件允许读写但不允许替换。升级后只保存自动退出，不能丢失原来的选择。
        wchar_t tmpIni[MAX_PATH], ver[64];
        check(TmpIniPath(tmpIni, dir, L"locked.tmp"), "temp ini path");
        g_iniResolved = TRUE;
        wcscpy(g_iniCachePath, tmpIni);
        wcscpy(g_iniActivePath, tmpIni);
        ClientOffsets old = g_offRetail;
        ClientOffsets so = { .uncensor_rva = 0x123456, .svc_rva = 0x123460, .sig_rva = 0x123480 };
        for (int choice = 0; choice < 3; choice++) {
            char src[512], buf[512];
            snprintf(src, sizeof(src), "[settings]\napp_ver=v1.44.0\ninject=%d\n%sexit_after_game=0\n"
                     "[retail]\nversion=bad\nsig_rva=0x30000\nexpan_pairs=0x0600,0x403F\n",
                     choice == 2, choice ? "inject_ver=v1.44.0\n" : "");
            check(TmpFileWrite(tmpIni, src), "write locked upgrade fixture");
            HANDLE h = CreateFileW(tmpIni, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                   NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
            check(h != INVALID_HANDLE_VALUE, "block INI replacement");
            if (h == INVALID_HANDLE_VALUE) break;
            g_injectAllowed = g_injectManualOff = g_exitAfterGame = FALSE;
            check(IniWriteProbe() && LoadOffsets() == INI_RETRY &&
                  g_injectAllowed == (choice == 2) && g_injectManualOff == (choice == 1),
                  "blocked upgrade loads saved choice and reports failure");
            LoadExpanPairs();
            check(!g_expanPairsValid && g_offRetail.sig_rva == old.sig_rva &&
                  !ReadRecordedKey(CK_RETAIL, L"version", ver, 64), "ignore rejected section while locked");
            check(!SaveOffsets(CK_RETAIL, &so, NULL) && !g_savedIniPath[CK_RETAIL],
                  "failed automatic save does not publish new source");
            CloseHandle(h);
            check(TmpFileRead(tmpIni, buf, sizeof(buf)) && !strcmp(src, buf), "original bytes intact");
            g_exitAfterGame = TRUE;
            check(IniWriteSettings(tmpIni) && !IniGetString(tmpIni, L"retail", L"version", ver, 64),
                  "next save finishes pending cleanup");
            g_injectAllowed = g_injectManualOff = g_exitAfterGame = FALSE;
            check(LoadOffsets() == INI_READY && g_exitAfterGame && g_injectAllowed == (choice == 2) &&
                  g_injectManualOff == (choice == 1), "exit setting preserves choice after restart");
        }
        // 整理失败后用户还原了完整备份。保存设置或其它客户端时都应保留已修复的段。
        const char *restored = "[settings]\napp_ver=v1.44.0\nexit_after_game=0\n[retail]\nversion=12.1.7.71423\n"
                               "uncensor_rva=0x123456\nsvc_rva=0x123460\nsig_rva=0x123480\n";
        for (int automatic = 0; automatic < 2; automatic++) {
            check(TmpFileWrite(tmpIni, "[retail]\nversion=12.1.7.71423\n"), "write incomplete section");
            HANDLE h = CreateFileW(tmpIni, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                   NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
            check(h != INVALID_HANDLE_VALUE, "block cleanup before restoring backup");
            if (h == INVALID_HANDLE_VALUE) break;
            check(LoadOffsets() == INI_RETRY && g_iniRejected[CK_RETAIL],
                  "incomplete section pending cleanup");
            CloseHandle(h);
            check(TmpFileWrite(tmpIni, restored), "restore valid backup");
            g_exitAfterGame = TRUE;
            BOOL saved = automatic ? SaveOffsets(CK_FOREVER, &so, NULL) : IniWriteSettings(tmpIni);
            DWORD v;
            check(saved && IniSectionComplete(tmpIni, L"retail") &&
                  IniTryU32(tmpIni, L"settings", L"exit_after_game", TRUE, &v) && v == 1,
                  automatic ? "client save keeps restored section" : "settings save keeps restored section");
            g_savedIniPath[CK_FOREVER] = NULL;
        }
        // 完全读不到旧设置时，即使随后解锁也不能用默认值覆盖原文件。
        g_injectAllowed = g_injectManualOff = g_exitAfterGame = FALSE;
        const char *locked = "[settings]\nexit_after_game=1\n";
        check(TmpFileWrite(tmpIni, locked), "write unreadable fixture");
        HANDLE h = CreateFileW(tmpIni, GENERIC_READ, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        check(h != INVALID_HANDLE_VALUE, "block INI reads");
        if (h != INVALID_HANDLE_VALUE) {
            check(LoadOffsets() == INI_UNREADABLE && !g_iniActivePath[0] && !g_exitAfterGame,
                  "unreadable cache uses embedded defaults");
            CloseHandle(h);
            wchar_t exe[MAX_PATH] = L"";
            GetModuleFileNameW(GetModuleHandleW(L"kernel32.dll"), exe, ARRAYSIZE(exe));
            trackedExe = exe;
            exeOpens = 0;
            check(exe[0] && !SaveOffsets(CK_RETAIL, &so, exe) && !exeOpens && !g_savedIniPath[CK_RETAIL],
                  "unreadable cache skips client hashing and automatic save");
            trackedExe = NULL;
            char buf[128];
            check(!IniWriteSettings(tmpIni) && TmpFileRead(tmpIni, buf, sizeof(buf)) && !strcmp(buf, locked),
                  "cannot overwrite unreadable settings with defaults");
            wcscpy(g_iniActivePath, tmpIni);
            check(LoadOffsets() == INI_READY && g_exitAfterGame, "restart recovers original settings");
        }
        g_iniResolved = FALSE;
        g_iniCachePath[0] = g_iniActivePath[0] = 0;
        g_injectAllowed = g_injectManualOff = g_exitAfterGame = FALSE;
        DeleteFileW(tmpIni);
    }
}

static void TestReconcile(const wchar_t *dir) {
    {
        // 无 app_ver 且内置无客户端版本时：设置保留，完整段保留，缺键的段丢弃。
        wchar_t tmpIni[MAX_PATH];
        check(TmpIniPath(tmpIni, dir, L"reconcile.tmp"), "temp ini path");
        const char *src =
            "[settings]\r\ninject = 1\r\ninject_ver = v1.0.0\r\nexit_after_game = 1\r\n\r\n"
            "[retail]\r\nversion = 12.1.7.71423\r\nsha256 = ABCDEF\r\n"
            "uncensor_rva = 0x123456\r\nsvc_rva = 0x123460\r\nsig_rva = 0x123470\r\nsvc_value_off = 0x120\r\n\r\n"
            "[forever]\r\nversion = 1.60.1.71346\r\nuncensor_rva = 0x123456\r\n";
        check(TmpFileWrite(tmpIni, src), "write temp ini");
        IniReconcileOnUpdate(tmpIni);
        DWORD iv = 0;
        wchar_t sv[64] = L"";
        check(IniTryU32(tmpIni, L"settings", L"inject", TRUE, &iv) && iv == 1,
              "reconcile keeps inject");
        check(IniTryU32(tmpIni, L"settings", L"exit_after_game", TRUE, &iv) && iv == 1,
              "reconcile keeps exit");
        check(IniGetString(tmpIni, L"settings", L"inject_ver", sv, 64) &&
              wcscmp(sv, APP_VER) == 0, "reconcile updates inject_ver");
        check(IniGetString(tmpIni, L"settings", L"app_ver", sv, 64) &&
              wcscmp(sv, APP_VER) == 0, "reconcile writes app_ver");
        check(IniGetString(tmpIni, L"retail", L"version", sv, 64) &&
              wcscmp(sv, L"12.1.7.71423") == 0 &&
              IniTryU32(tmpIni, L"retail", L"sig_rva", FALSE, &iv) && iv == 0x123470,
              "reconcile keeps complete section");
        check(!IniGetString(tmpIni, L"forever", L"version", sv, 64),
              "reconcile drops incomplete section");
        DeleteFileW(tmpIni);
    }
    {
        // 版本标记匹配时也要查缺项：缺必需键的段同样丢弃。
        wchar_t tmpIni[MAX_PATH];
        check(TmpIniPath(tmpIni, dir, L"reconcile2.tmp"), "temp ini path");
        char verA[32] = "";
        WideCharToMultiByte(CP_UTF8, 0, APP_VER, -1, verA, sizeof(verA), NULL, NULL);
        char src[1024];
        _snprintf(src, sizeof(src),
            "[settings]\r\ninject = 0\r\nexit_after_game = 0\r\napp_ver = %s\r\n\r\n"
            "[retail]\r\nversion = 12.1.7.71423\r\nuncensor_rva = 0x123456\r\nsvc_rva = 0x123460\r\nsvc_value_off = 0x120\r\n",
            verA);
        check(TmpFileWrite(tmpIni, src), "write temp ini");
        IniReconcileOnUpdate(tmpIni);
        wchar_t sv[64] = L"";
        check(!IniGetString(tmpIni, L"retail", L"version", sv, 64),
              "reconcile drops incomplete section with current marker");
        check(IniGetString(tmpIni, L"settings", L"app_ver", sv, 64) &&
              wcscmp(sv, APP_VER) == 0, "reconcile keeps app_ver");
        snprintf(src, sizeof(src), "[settings]\napp_ver=%s\n[forever]\nregion_rva=0x12000\n", verA);
        check(TmpFileWrite(tmpIni, src) && IniReconcileOnUpdate(tmpIni) == INI_READY &&
              !IniGetString(tmpIni, L"forever", L"region_rva", sv, 64),
              "drop partial section without version or primary key");
        DeleteFileW(tmpIni);
    }
    {
        // 重建段时非默认 svc_value_off 同样排在段末。
        wchar_t tmpIni[MAX_PATH];
        check(TmpIniPath(tmpIni, dir, L"reconcile3.tmp"), "temp ini path");
        const char *src =
            "[settings]\r\ninject = 0\r\nexit_after_game = 0\r\napp_ver = old\r\n\r\n"
            "[retail]\r\nversion = 99.0.0.0\r\nuncensor_rva = 0x123456\r\nsvc_rva = 0x123460\r\n"
            "sig_rva = 0x123470\r\nsvc_value_off = 0x140\r\n";
        check(TmpFileWrite(tmpIni, src), "write temp ini");
        IniReconcileOnUpdate(tmpIni);
        {
            char rbuf[1024];
            check(TmpFileRead(tmpIni, rbuf, sizeof(rbuf)), "read temp ini");
            const char *pv = strstr(rbuf, "violence_rva = 0x");
            const char *po = strstr(rbuf, "svc_value_off = 0x140");
            check(pv && po && pv < po &&
                  strncmp(po + strlen("svc_value_off = 0x140"), "\r\n\r\n", 4) == 0,
                  "reconcile writes svc_value_off at section end");
        }
        DeleteFileW(tmpIni);
    }
}

static void TestVersions(const wchar_t *dir) {
    {
        // 版本号严格解析：超高段、尾巴、缺段都算无效。
        int v[4] = {0};
        check(ParseClientVersion(L"12.1.7.71423", v) &&
              v[0] == 12 && v[1] == 1 && v[2] == 7 && v[3] == 71423,
              "parse client version");
        check(!ParseClientVersion(L"9999999999.0.0.0", v), "parse rejects oversized version");
        check(!ParseClientVersion(L"12.1.7.71423x", v), "parse rejects trailing junk");
        check(!ParseClientVersion(L"12.1.7", v), "parse rejects missing component");
        check(ClientVersionSame(L"12.1.7.71423", L"12.1.7.071423"),
              "client version numeric compare");
        check(!ClientVersionSame(L"12.1.7.71423", L"12.1.8.71423"),
              "client version mismatch");
        check(!ClientVersionSame(L"12.1.7.71423", L"12.1.7.71423x"),
              "client version invalid falls back");
        int av[3] = {0};
        check(ParseAppVersion(APP_VER, av), "parse app version");
        check(ParseAppVersion(L"1.0.0", av) && av[0] == 1 && av[2] == 0,
              "parse app version without v");
        check(!ParseAppVersion(L"v9999999999.0.0", av), "parse rejects oversized app version");
        check(!ParseAppVersion(L"v9999.0.0", av), "parse rejects 4-digit app version");
        check(!ParseAppVersion(L"v1.37", av), "parse rejects short app version");
        check(!ParseAppVersion(L"v1.37.0x", av), "parse rejects app version junk");
    }
    {
        // 回退到更旧客户端：段版本与内置不同（更旧）也要保留。
        wchar_t tmpIni[MAX_PATH];
        check(TmpIniPath(tmpIni, dir, L"rollback.tmp"), "temp ini path");
        const char *src =
            "[settings]\r\ninject = 0\r\nexit_after_game = 0\r\napp_ver = old\r\n\r\n"
            "[retail]\r\nversion = 12.1.5.70000\r\nuncensor_rva = 0x123456\r\nsvc_rva = 0x123460\r\n"
            "sig_rva = 0x123470\r\n";
        check(TmpFileWrite(tmpIni, src), "write temp ini");
        static const char fakeRes[] = "[retail]\r\nversion = 12.1.7.71423\r\n";
        g_resIni = (const BYTE*)fakeRes;
        g_resIniSize = (DWORD)(sizeof(fakeRes) - 1);
        IniReconcileOnUpdate(tmpIni);
        g_resIni = NULL;
        g_resIniSize = 0;
        wchar_t sv[64] = L"";
        check(IniGetString(tmpIni, L"retail", L"version", sv, 64) &&
              wcscmp(sv, L"12.1.5.70000") == 0,
              "reconcile keeps older client section");
        DeleteFileW(tmpIni);
    }
    {
        // app_ver 匹配但段内版本号溢出范围时仍属无效，整个段会被丢弃。
        wchar_t tmpIni[MAX_PATH];
        check(TmpIniPath(tmpIni, dir, L"badver.tmp"), "temp ini path");
        char verA[32] = "";
        WideCharToMultiByte(CP_UTF8, 0, APP_VER, -1, verA, sizeof(verA), NULL, NULL);
        char src[1024];
        _snprintf(src, sizeof(src),
            "[settings]\r\ninject = 0\r\nexit_after_game = 0\r\napp_ver = %s\r\n\r\n"
            "[retail]\r\nversion = 9999999999.0.0.0\r\nuncensor_rva = 0x123456\r\nsvc_rva = 0x123460\r\n"
            "sig_rva = 0x123470\r\n",
            verA);
        check(TmpFileWrite(tmpIni, src), "write temp ini");
        IniReconcileOnUpdate(tmpIni);
        wchar_t sv[64] = L"";
        check(!IniGetString(tmpIni, L"retail", L"version", sv, 64),
              "reconcile drops absurd client version");
        DeleteFileW(tmpIni);
    }
    {
        // patcher 回退（app_ver 比当前新）：不能当旧 ini 重置客户端段。
        wchar_t tmpIni[MAX_PATH];
        check(TmpIniPath(tmpIni, dir, L"approll.tmp"), "temp ini path");
        const char *src =
            "[settings]\r\ninject = 0\r\nexit_after_game = 0\r\napp_ver = v1.99.0\r\n\r\n"
            "[retail]\r\nversion = 12.1.7.71423\r\nuncensor_rva = 0x123456\r\nsvc_rva = 0x123460\r\n"
            "sig_rva = 0x123470\r\n";
        check(TmpFileWrite(tmpIni, src), "write temp ini");
        static const char fakeRes[] = "[retail]\r\nversion = 12.1.7.71423\r\n";
        g_resIni = (const BYTE*)fakeRes;
        g_resIniSize = (DWORD)(sizeof(fakeRes) - 1);
        IniReconcileOnUpdate(tmpIni);
        g_resIni = NULL;
        g_resIniSize = 0;
        wchar_t sv[64] = L"";
        check(IniGetString(tmpIni, L"retail", L"version", sv, 64) &&
              wcscmp(sv, L"12.1.7.71423") == 0,
              "reconcile keeps section on app rollback");
        check(IniGetString(tmpIni, L"settings", L"app_ver", sv, 64) &&
              wcscmp(sv, APP_VER) == 0,
              "reconcile normalizes app_ver on rollback");
        DeleteFileW(tmpIni);
    }
    {
        // 正常升级（app_ver 比当前旧）：与内置相同的客户端段按内置重置。
        wchar_t tmpIni[MAX_PATH];
        check(TmpIniPath(tmpIni, dir, L"appupd.tmp"), "temp ini path");
        const char *src =
            "[settings]\r\ninject = 0\r\nexit_after_game = 0\r\napp_ver = v1.0.0\r\n\r\n"
            "[retail]\r\nversion = 12.1.7.71423\r\nuncensor_rva = 0x123456\r\nsvc_rva = 0x123460\r\n"
            "sig_rva = 0x123470\r\n";
        check(TmpFileWrite(tmpIni, src), "write temp ini");
        static const char fakeRes[] = "[retail]\r\nversion = 12.1.7.71423\r\n";
        g_resIni = (const BYTE*)fakeRes;
        g_resIniSize = (DWORD)(sizeof(fakeRes) - 1);
        IniReconcileOnUpdate(tmpIni);
        g_resIni = NULL;
        g_resIniSize = 0;
        wchar_t sv[64] = L"";
        check(!IniGetString(tmpIni, L"retail", L"version", sv, 64),
              "reconcile resets section on app update");
        DeleteFileW(tmpIni);
    }
    {
        // inject_ver 乱填：不信任 inject，重置为 0 并清掉该键。
        wchar_t tmpIni[MAX_PATH];
        check(TmpIniPath(tmpIni, dir, L"badinjver.tmp"), "temp ini path");
        char verA[32] = "";
        WideCharToMultiByte(CP_UTF8, 0, APP_VER, -1, verA, sizeof(verA), NULL, NULL);
        char src[1024];
        _snprintf(src, sizeof(src),
            "[settings]\r\ninject = 1\r\ninject_ver = v9999999999.0.0\r\nexit_after_game = 0\r\napp_ver = %s\r\n\r\n"
            "[retail]\r\nversion = 12.1.7.71423\r\nuncensor_rva = 0x123456\r\nsvc_rva = 0x123460\r\n"
            "sig_rva = 0x123470\r\n",
            verA);
        check(TmpFileWrite(tmpIni, src), "write temp ini");
        IniReconcileOnUpdate(tmpIni);
        DWORD iv = 1;
        wchar_t sv[64] = L"";
        check(IniTryU32(tmpIni, L"settings", L"inject", TRUE, &iv) && iv == 0,
              "reconcile zeroes inject on bad inject_ver");
        check(!IniGetString(tmpIni, L"settings", L"inject_ver", sv, 64),
              "reconcile drops bad inject_ver");
        DeleteFileW(tmpIni);
    }
    {
        // reconcile 重建非正式服段时也不写 locale_db_rva。
        wchar_t tmpIni[MAX_PATH];
        check(TmpIniPath(tmpIni, dir, L"reclocale.tmp"), "temp ini path");
        const char *src =
            "[settings]\r\ninject = 0\r\nexit_after_game = 0\r\napp_ver = old\r\n\r\n"
            "[forever]\r\nversion = 1.60.1.71346\r\nuncensor_rva = 0x123456\r\nsvc_rva = 0x123460\r\n"
            "sig_rva = 0x123470\r\nlocale_db_rva = 0x63BE818\r\n";
        check(TmpFileWrite(tmpIni, src), "write temp ini");
        IniReconcileOnUpdate(tmpIni);
        wchar_t lv[64] = L"";
        check(IniGetString(tmpIni, L"forever", L"version", lv, 64) &&
              !IniGetString(tmpIni, L"forever", L"locale_db_rva", lv, 64),
              "reconcile drops non-retail locale_db_rva");
        DeleteFileW(tmpIni);
    }
    {
        // 旧缓存里非正式服段残留的 locale_db_rva：版本标记匹配时也清掉，段保留。
        wchar_t tmpIni[MAX_PATH];
        check(TmpIniPath(tmpIni, dir, L"reclocale2.tmp"), "temp ini path");
        char verA[32] = "";
        WideCharToMultiByte(CP_UTF8, 0, APP_VER, -1, verA, sizeof(verA), NULL, NULL);
        char src[1024];
        _snprintf(src, sizeof(src),
            "[settings]\r\ninject = 0\r\nexit_after_game = 0\r\napp_ver = %s\r\n\r\n"
            "[forever]\r\nversion = 1.60.1.71346\r\nuncensor_rva = 0x123456\r\nsvc_rva = 0x123460\r\n"
            "sig_rva = 0x123470\r\nlocale_db_rva = 0x63BE818\r\n",
            verA);
        check(TmpFileWrite(tmpIni, src), "write temp ini");
        IniReconcileOnUpdate(tmpIni);
        wchar_t lv[64] = L"";
        check(IniGetString(tmpIni, L"forever", L"version", lv, 64) &&
              !IniGetString(tmpIni, L"forever", L"locale_db_rva", lv, 64),
              "reconcile cleans stale non-retail locale key");
        DeleteFileW(tmpIni);
    }
    {
        // version / sha256 以字符串键保存在 ini 里；sig 通过时日志直接引用。
        wchar_t tmpIni[MAX_PATH];
        check(TmpIniPath(tmpIni, dir, L"build.tmp"), "temp ini path");
        check(TmpFileWrite(tmpIni, "[retail]\nversion = 12.1.7.71401\nsha256  = ABCDEF\n"
                                   "[forever]\nversion = 1.60.1.71346\n"
                                   "[classic_era]\nversion = 1.15.9.71313\nsha256 =\n"
                                   "[classic]\nsha256 = ABCDEF\n"), "write build ini");
        wchar_t bv[64] = L"", bs[80] = L"";
        check(IniGetString(tmpIni, L"retail", L"version", bv, 64) &&
              wcscmp(bv, L"12.1.7.71401") == 0, "ini version string");
        check(IniGetString(tmpIni, L"retail", L"sha256", bs, 80) &&
              wcscmp(bs, L"ABCDEF") == 0, "ini sha256 string");
        // 版本比对只读 version（sha256 缺失/为空/只有 sha 都按实际情况处理）；
        // 构建日志仍要求两键齐全。
        wcscpy(g_iniActivePath, tmpIni);
        check(ReadRecordedKey(CK_RETAIL, L"version", bv, 64) && wcscmp(bv, L"12.1.7.71401") == 0,
              "recorded version with sha256");
        check(ReadRecordedKey(CK_FOREVER, L"version", bv, 64) && wcscmp(bv, L"1.60.1.71346") == 0,
              "recorded version without sha256");
        check(ReadRecordedKey(CK_CLASSIC_ERA, L"version", bv, 64) && wcscmp(bv, L"1.15.9.71313") == 0,
              "recorded version with empty sha256");
        check(!ReadRecordedKey(CK_CLASSIC, L"version", bv, 64), "sha256 alone is not a recorded version");
        check(ReadRecordedKey(CK_FOREVER, L"version", bv, 64) && !ClientVersionSame(bv, L"1.60.1.71347"),
              "version change detected without sha256");
        check(ReadRecordedKey(CK_FOREVER, L"version", bv, 64) && ClientVersionSame(bv, L"1.60.1.71346"),
              "same version without sha256");
        check(ReadRecordedBuild(CK_RETAIL, bv, 64, bs, 80), "build record needs both fields");
        check(!ReadRecordedBuild(CK_FOREVER, bv, 64, bs, 80) &&
              !ReadRecordedBuild(CK_CLASSIC_ERA, bv, 64, bs, 80),
              "build log still requires sha256");
        g_iniActivePath[0] = 0;
        DeleteFileW(tmpIni);
    }
}

static void TestScanHelpers(const wchar_t *dir) {
    ClientOffsets off = { .uncensor_rva = 1, .svc_rva = 2, .sig_rva = 3, .svc_value_off = 4 };
    check(OffReady(&off) == TRUE, "OffReady ignores diagnostic region");
    ClientOffsets off2 = { .uncensor_rva = 1, .svc_rva = 2, .sig_rva = 3 };
    check(OffReady(&off2) == TRUE, "OffReady defaults svc_value_off");
    // expan_pairs 不再内置：缺失时退回单字节扫描；手工填了仍走两字节预筛。
    g_iniResolved = TRUE;
    g_iniCachePath[0] = 0;
    wchar_t expanIni[MAX_PATH];
    {
        check(TmpIniPath(expanIni, dir, L"expan.tmp"), "temp ini path");
        wcscpy(g_iniActivePath, expanIni);
        LoadExpanPairs();
        check(!g_expanPairsValid, "expan_pairs missing falls back to byte scan");
        check(TmpFileWrite(expanIni, "[retail]\r\nexpan_pairs = 0x0600, 0x403F\r\n"), "write expan ini");
        LoadExpanPairs();
        check(g_expanPairsValid &&
              g_expanPairs[0][0] == 0x06 && g_expanPairs[0][1] == 0x00 &&
              g_expanPairs[1][0] == 0x40 && g_expanPairs[1][1] == 0x3F,
              "expan_pairs loaded from ini");
    }
    check(wcscmp(VerifySkipText(2), L"已抓取，重启游戏") == 0, "skip text: saved");
    check(wcscmp(VerifySkipText(6), L"抓取失败") == 0, "skip text: scan failed");
    check(wcscmp(VerifySkipText(8), L"区域未知") == 0, "skip text: unknown region");
    check(wcscmp(VerifySkipText(10), L"对象名不符") == 0, "skip text: object name mismatch");
    check(wcscmp(VerifySkipText(11), L" bool 对不符") == 0, "skip text: bool pair mismatch");
    check(wcscmp(VerifySkipText(12), L"三元组不符") == 0, "skip text: triple mismatch");
    check(wcscmp(VerifySkipText(13), L"对象读取失败") == 0, "skip text: object read failed");
    check(wcscmp(VerifySkipText(14), L"默认字节未归零") == 0, "skip text: default not zero");
    check(wcscmp(VerifySkipText(15), L" CVar 值未归零") == 0, "skip text: cvar not zero");

    unsigned char table[64];
    for (int i = 0; i < 8; i++) memcpy(table + i * 8, EMPTY8, 8);
    unsigned char entry[8] = { 6, 0, 0, 0, 11, 0, 0, 0 };
    memcpy(table + 3 * 8, entry, 8);
    check(ExactB1TableAt(table, sizeof(table), 3 * 8) == 1, "ExactB1TableAt hit");
    check(HasHashPairCluster(table, 0, sizeof(table), PAIR_65, PAIR_84) == 0,
          "HasHashPairCluster miss");

    // violenceLevel 回调签名：应能从 mov eax,[rip+disp] 取出档位全局偏移。
    {
        BYTE vcode[0x140];
        memset(vcode, 0xCC, sizeof(vcode));
        static const BYTE vpat[] = {
            0x83,0xF8,0x04,0x74,0x0A,0xB9,0x02,0x00,0x00,0x00,
            0x83,0xF8,0x01,0x75,0x05,0xB9,0x01,0x00,0x00,0x00,
            0x8B,0x05
        };
        memcpy(vcode + 0x20, vpat, sizeof(vpat));
        int vd = 0x100;
        memcpy(vcode + 0x20 + 22, &vd, 4);
        check(FindViolenceRva(vcode, sizeof(vcode)) == 0x20 + 26 + 0x100,
              "violence signature finds global");
        vcode[0x20 + 13] = 0x74;  // jne 改 je，分支不再跳过 mov ecx,1
        check(FindViolenceRva(vcode, sizeof(vcode)) == 0,
              "violence signature rejects broken branch");
    }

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
    LoadExpanPairs();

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
    DeleteFileW(expanIni);
    g_iniActivePath[0] = 0;
    g_iniResolved = FALSE;
}

static void TestClientFiles(const wchar_t *dir) {
    wchar_t exe[MAX_PATH], wtf[MAX_PATH];
    swprintf(wtf, MAX_PATH, L"%ls\\WTF", dir);
    if (!CreateDirectoryW(wtf, NULL)) {
        check(FALSE, "create WTF directory");
        return;
    }
    swprintf(exe, MAX_PATH, L"%ls\\Wow.exe", dir);
    swprintf(wtf, MAX_PATH, L"%ls\\WTF\\Config.wtf", dir);

    const char *cfg = "; SET portal \"US\"\r\nSET portal \"US\"\r\nSET portal \"CN\"\r\n"
                      "; SET textLocale \"enUS\"\r\nSET textLocale \"enUS\"\r\n"
                      "SET textLocale \"zhCN\"\r\n";
    check(TmpFileWrite(wtf, cfg), "write wtf config");
    wchar_t out[32] = L"";
    check(ReadWtfValue(exe, "portal", out, 32) && _wcsicmp(out, L"CN") == 0,
          "WTF last portal wins");
    check(ReadWtfValue(exe, "textLocale", out, 32) && _wcsicmp(out, L"zhCN") == 0,
          "WTF last textLocale wins");

    cfg = "SET portal \"CN\"\r\nSET textLocale \"zhCN\"\r\nSET textLocale \"enUS\r\n";
    check(TmpFileWrite(wtf, cfg), "write wtf config");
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
    check(TmpFileWrite(rootInfo, bi), "write build.info");
    swprintf(exe2, MAX_PATH, L"%ls\\_retail_\\Wow.exe", dir);
    GetExeVersion(exe2, ver, 64);
    check(wcscmp(ver, L"12.1.7.71319") == 0, "ini version comment picks retail row");
    swprintf(exe2, MAX_PATH, L"%ls\\_classic_era_\\WowClassic.exe", dir);
    GetExeVersion(exe2, ver, 64);
    check(wcscmp(ver, L"1.15.9.71313") == 0, "ini version comment picks classic_era row");

    _wremove(wtf);
    swprintf(wtf, MAX_PATH, L"%ls\\WTF", dir);
    _wrmdir(wtf);
    _wremove(rootInfo);
    swprintf(sub, MAX_PATH, L"%ls\\_retail_", dir);
    _wrmdir(sub);
    swprintf(sub, MAX_PATH, L"%ls\\_classic_era_", dir);
    _wrmdir(sub);
}

static BOOL HasTestPid(const DWORD *pids, int n, DWORD pid) {
    int count = 0;
    for (int i = 0; i < n; i++) if (pids[i] == pid) count++;
    return count == 1;
}

// 两种枚举方式使用同一个测试程序，每次启动新的 PID。
static BOOL DetectNewPid(const wchar_t *exe, BOOL incremental) {
    wchar_t cmd[MAX_PATH + 64];
    swprintf(cmd, ARRAYSIZE(cmd), L"\"%ls\" -n 10 127.0.0.1", exe);
    STARTUPINFOW si = {0};
    PROCESS_INFORMATION pi;
    si.cb = sizeof(si);
    if (!CreateProcessW(exe, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi))
        return FALSE;
    CloseHandle(pi.hThread);
    BOOL found = FALSE;
    ULONGLONG end = GetTickCount64() + 1500;
    do {
        DWORD pids[64];
        int n;
        if (incremental) {
            ProcIncrementalPoll(MatchDummyProc);
            n = ProcIncrementalList(pids, ARRAYSIZE(pids));
        } else {
            n = FindProcesses(MatchDummyProc, pids, ARRAYSIZE(pids));
        }
        found = HasTestPid(pids, n, pi.dwProcessId);
        if (found) break;
        Sleep(10);
    } while (GetTickCount64() < end);
    TerminateProcess(pi.hProcess, 0);
    WaitForSingleObject(pi.hProcess, 1000);
    CloseHandle(pi.hProcess);
    return found;
}

static void TestProcesses(const wchar_t *dir) {
    HMODULE base = GetModuleHandleW(NULL);
    size_t rva = (size_t)((BYTE*)&failures - (BYTE*)base);
    check(RvaWritable(GetCurrentProcess(), (BYTE*)base, (DWORD)rva, 4) == 1,
          "RvaWritable finds .data");

    // 并行自测时同名进程数会变，只核对本次自测的 PID。
    DWORD pids[64], self = GetCurrentProcessId();
    int n = FindProcesses(MatchSelftestProc, pids, ARRAYSIZE(pids));
    check(HasTestPid(pids, n, self), "FindProcesses finds own process");
    n = FindProcesses(MatchSelftestProc, pids, ARRAYSIZE(pids));
    check(HasTestPid(pids, n, self), "FindProcesses cache stable");

    wchar_t src[MAX_PATH], dst[MAX_PATH];
    UINT len = GetSystemDirectoryW(src, ARRAYSIZE(src));
    if (!len || len + ARRAYSIZE(L"\\ping.exe") > ARRAYSIZE(src)) {
        check(FALSE, "resolve system ping path");
        return;
    }
    wcscat(src, L"\\ping.exe");
    swprintf(dst, ARRAYSIZE(dst), L"%ls\\cnwow_selftest_dummy.exe", dir);
    BOOL copied = CopyFileW(src, dst, TRUE);
    check(copied && DetectNewPid(dst, FALSE), "FindProcesses detects new pid");
    if (ProcIncrementalReady()) {
        ProcIncrementalPoll(MatchSelftestProc);
        n = ProcIncrementalList(pids, ARRAYSIZE(pids));
        check(HasTestPid(pids, n, self), "ProcIncremental finds own process");
        // 切到 dummy 匹配后先空跑一轮把游标推到当前尾部，再启动新进程。
        ProcIncrementalPoll(MatchDummyProc);
        check(copied && DetectNewPid(dst, TRUE), "ProcIncremental detects new pid");
    } else {
        printf("skip: NtGetNextProcess unavailable\n");
    }
    if (copied) DeleteFileW(dst);
}

int main(void) {
    // 自测不写真实用户日志（也不触发 TrimPinLog）。
    g_pinLog = _wfopen(L"NUL", L"w");
    if (!g_pinLog) {
        check(FALSE, "open NUL log");
        return 1;
    }
    InitializeCriticalSection(&g_logCS);
    InitializeCriticalSection(&g_patchCS);
    InitializeCriticalSection(&g_pinCS);
    TestPinState();
    TestClientData();
    TestHelpers();

    wchar_t dir[MAX_PATH];
    if (CreateTestDir(dir)) {
        TestSavedOffsets(dir);
        TestWriteProbe(dir);
        TestSettings(dir);
        TestReconcile(dir);
        TestVersions(dir);
        TestScanHelpers(dir);
        TestClientFiles(dir);
        TestProcesses(dir);
        if (!RemoveDirectoryW(dir)) check(FALSE, "remove selftest directory");
    } else {
        check(FALSE, "create selftest directory");
    }
    fclose(g_pinLog);

    printf("%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
