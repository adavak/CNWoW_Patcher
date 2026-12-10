// Minimal self-test for pure/shared helpers. Includes the main source so the
// static functions are reachable without splitting the single-file build.
#define wWinMain wWinMain_unused
#include "../src/patcher.c"
#undef wWinMain

static int failures;

static void check(int cond, const char *name) {
    if (cond) {
        printf("ok: %s\n", name);
    } else {
        printf("FAIL: %s\n", name);
        failures++;
    }
}

int main(void) {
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

    DeleteFileW(rootInfo);
    swprintf(sub, MAX_PATH, L"%ls\\_retail_", dir);
    RemoveDirectoryW(sub);
    swprintf(sub, MAX_PATH, L"%ls\\_classic_era_", dir);
    RemoveDirectoryW(sub);
    RemoveDirectoryW(dir);

    printf("%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
