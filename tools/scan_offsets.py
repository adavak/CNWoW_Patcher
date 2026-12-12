# -*- coding: utf-8 -*-
"""Auto-detect CN-WoW Patcher offsets for a running WoW client.

Usage:
  python tools/scan_offsets.py                     # auto-detect the running client
  python tools/scan_offsets.py --write             # auto-detect + write ini
  python tools/scan_offsets.py --pid 1234          # pick a pid when several clients run

The client must be running (login screen is enough) so its .text is decrypted.
Read-only on the game process; --write only edits CN-WoW Patcher.ini.

Detection:
  - overrideArchive string -> registration function -> sete bl + store bl
  - svc pointer = uncensor byte - 0xB8 (same CVar block layout in 12.1.7/wowf)
  - svc_value_off: offset inside the service object of the 1.0/1/1 value fields
  - region: tiny getter returning 5 (CN); diagnostic only, never used for writes
"""
import argparse
import ctypes
import ctypes.wintypes as wt
import hashlib
import os
import re
import struct

import pefile

k32 = ctypes.WinDLL("kernel32", use_last_error=True)
ntdll = ctypes.WinDLL("ntdll")
k32.OpenProcess.argtypes = [wt.DWORD, wt.BOOL, wt.DWORD]
k32.OpenProcess.restype = wt.HANDLE
k32.ReadProcessMemory.argtypes = [wt.HANDLE, ctypes.c_void_p, ctypes.c_void_p,
                                  ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
k32.CloseHandle.argtypes = [wt.HANDLE]
k32.QueryFullProcessImageNameW.argtypes = [wt.HANDLE, wt.DWORD, wt.LPWSTR,
                                           ctypes.POINTER(wt.DWORD)]
k32.CreateToolhelp32Snapshot.argtypes = [wt.DWORD, wt.DWORD]
k32.CreateToolhelp32Snapshot.restype = wt.HANDLE
ntdll.NtQueryInformationProcess.argtypes = [wt.HANDLE, wt.UINT, ctypes.c_void_p,
                                            wt.ULONG, ctypes.POINTER(wt.ULONG)]
ntdll.NtQueryInformationProcess.restype = wt.LONG

PROCESS_QUERY_LIMITED_INFORMATION = 0x1000
PROCESS_VM_READ = 0x0010
TH32CS_SNAPPROCESS = 0x00000002


class PROCESSENTRY32W(ctypes.Structure):
    _fields_ = [("dwSize", wt.DWORD), ("cntUsage", wt.DWORD),
                ("th32ProcessID", wt.DWORD), ("th32DefaultHeapID", ctypes.c_void_p),
                ("th32ModuleID", wt.DWORD), ("cntThreads", wt.DWORD),
                ("th32ParentProcessID", wt.DWORD), ("pcPriClassBase", wt.LONG),
                ("dwFlags", wt.DWORD), ("szExeFile", wt.WCHAR * 260)]


class PBI(ctypes.Structure):
    _fields_ = [("ExitStatus", wt.LONG), ("PebBaseAddress", ctypes.c_void_p),
                ("AffinityMask", ctypes.c_size_t), ("BasePriority", wt.LONG),
                ("UniqueProcessId", ctypes.c_size_t),
                ("InheritedFromUniqueProcessId", ctypes.c_size_t)]


def rpm(h, addr, size):
    buf = ctypes.create_string_buffer(size)
    got = ctypes.c_size_t(0)
    if not k32.ReadProcessMemory(h, ctypes.c_void_p(addr), buf, size, ctypes.byref(got)):
        return None
    return buf.raw[:got.value]


def find_module_base(h):
    pbi = PBI()
    if ntdll.NtQueryInformationProcess(h, 0, ctypes.byref(pbi), ctypes.sizeof(pbi), None) != 0:
        return None
    if not pbi.PebBaseAddress:
        return None
    raw = rpm(h, pbi.PebBaseAddress + 0x10, 8)
    return int.from_bytes(raw, "little") if raw else None


def list_processes():
    snap = k32.CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)
    if not snap or snap == ctypes.c_void_p(-1).value:
        return []
    pe = PROCESSENTRY32W()
    pe.dwSize = ctypes.sizeof(pe)
    out = []
    if k32.Process32FirstW(snap, ctypes.byref(pe)):
        while True:
            out.append((pe.th32ProcessID, pe.szExeFile))
            if not k32.Process32NextW(snap, ctypes.byref(pe)):
                break
    k32.CloseHandle(snap)
    return out


def process_path(pid):
    h = k32.OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, False, pid)
    if not h:
        return None
    try:
        buf = ctypes.create_unicode_buffer(2048)
        size = wt.DWORD(2048)
        if k32.QueryFullProcessImageNameW(h, 0, buf, ctypes.byref(size)):
            return buf.value
    finally:
        k32.CloseHandle(h)
    return None


def find_pid(exe_path):
    want = os.path.normcase(os.path.abspath(exe_path))
    for pid, name in list_processes():
        if name.lower() not in WOW_NAMES:
            continue
        p = process_path(pid)
        if p and os.path.normcase(os.path.abspath(p)) == want:
            return pid
    return None


def read_section(h, base, va, size, chunk=4 * 1024 * 1024):
    out = bytearray()
    off = 0
    while off < size:
        n = min(chunk, size - off)
        raw = rpm(h, base + va + off, n)
        if raw is None or len(raw) != n:
            out.extend(b"\x00" * n)
        else:
            out.extend(raw)
        off += n
    return bytes(out)


def file_version(path):
    try:
        pe = pefile.PE(path, fast_load=False)
        for fi in pe.FileInfo:
            for e in fi:
                if hasattr(e, "StringTable"):
                    for st in e.StringTable:
                        for k, v in st.entries.items():
                            if k.lower() == b"fileversion":
                                return v.decode("latin1").strip()
    except Exception:
        pass
    return ""


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest().upper()


def scan_offsets(exe_path, pid=None):
    pe = pefile.PE(exe_path, fast_load=True)
    if pid is None:
        pid = find_pid(exe_path)
    if pid is None:
        raise SystemExit("client is not running; start it to the login screen first")
    h = k32.OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_LIMITED_INFORMATION, False, pid)
    if not h:
        raise SystemExit(f"OpenProcess failed: {ctypes.get_last_error()}")
    try:
        base = find_module_base(h)
        if not base:
            raise SystemExit("failed to read module base")
        secs = {}
        for s in pe.sections:
            name = s.Name.rstrip(b"\x00").decode("latin1")
            secs[name] = (s.VirtualAddress, s.Misc_VirtualSize)
        if ".text" not in secs or ".rdata" not in secs:
            raise SystemExit("unexpected PE layout")

        # 1) 在只读数据节中查找 "overrideArchive\0"
        needle = b"overrideArchive\x00"
        str_rva = None
        for name, (va, size) in secs.items():
            if name not in (".rdata", ".data", ".rodata"):
                continue
            blob = read_section(h, base, va, size)
            pos = blob.find(needle)
            if pos >= 0:
                str_rva = va + pos
                break
        if str_rva is None:
            raise SystemExit("overrideArchive string not found (is the client running?)")

        # 2) 在 .text 中查找指向该字符串的 lea reg, [rip+disp]
        text_va, text_size = secs[".text"]
        text = read_section(h, base, text_va, text_size)
        refs = []
        n = len(text)
        for i in range(n - 7):
            if (text[i] & 0xF8) != 0x48:
                continue
            if text[i + 1] != 0x8D or (text[i + 2] & 0xC7) != 0x05:
                continue
            disp = struct.unpack_from("<i", text, i + 3)[0]
            if text_va + i + 7 + disp == str_rva:
                refs.append(text_va + i)
        if not refs:
            raise SystemExit("no code reference to overrideArchive found")

        sig_rva = uncensor_rva = None
        for ref in refs:
            win_start = ref - text_va
            win = text[win_start: win_start + 0x400]
            sig_off = win.find(b"\x0f\x94\xc3")
            while sig_off >= 0:
                after = win[sig_off: sig_off + 0x200]
                j = after.find(b"\x88\x1d")
                if 0 <= j <= len(after) - 6:
                    ins = ref + sig_off + j
                    disp = struct.unpack_from("<i", after, j + 2)[0]
                    sig_rva = ref + sig_off
                    uncensor_rva = ins + 6 + disp
                    break
                sig_off = win.find(b"\x0f\x94\xc3", sig_off + 1)
            if sig_rva:
                break
        if not sig_rva:
            raise SystemExit("registration signature (sete bl + store) not found")

        # 2.5) violenceLevel 回调：zhCN/koKR 把档位上限写成 1（绿血）。
        #      cmp eax,4; je L1; mov ecx,2; cmp eax,1; jne L2; L1: mov ecx,1;
        #      L2: mov eax,[rip+disp]  -> 运行时 violenceLevel 全局。
        violence_rva = None
        for i in range(n - 26):
            if text[i:i + 3] != b"\x83\xf8\x04" or text[i + 3] != 0x74:
                continue
            if text[i + 5] != 0xB9 or struct.unpack_from("<I", text, i + 6)[0] != 2:
                continue
            if text[i + 10:i + 13] != b"\x83\xf8\x01" or text[i + 13] != 0x75:
                continue
            if text[i + 15] != 0xB9 or struct.unpack_from("<I", text, i + 16)[0] != 1:
                continue
            if text[i + 20:i + 22] != b"\x8b\x05":
                continue
            if i + 5 + struct.unpack_from("<b", text, i + 4)[0] != i + 15:
                continue
            if i + 15 + struct.unpack_from("<b", text, i + 14)[0] != i + 20:
                continue
            disp = struct.unpack_from("<i", text, i + 22)[0]
            violence_rva = text_va + i + 26 + disp
            break

        # 3) svc 指针：同一个 CVar 块内，默认值字节前 0xB8。
        #    服务对象在 +0x88 处保存 overrideArchive 名字，紧随其后是
        #    1.0/1/1 三元组；svc_value_off 就是这个偏移。
        svc_rva = uncensor_rva - 0xB8
        svc_value_off = 0
        raw = rpm(h, base + svc_rva, 8)
        svc_ptr = int.from_bytes(raw, "little") if raw and len(raw) == 8 else 0
        if svc_ptr:
            obj = rpm(h, svc_ptr, 0x400)
            name_pos = obj.find(b"overrideArchive") if obj else -1
            if name_pos >= 0:
                for k in range(name_pos, len(obj) - 12 + 1):
                    if struct.unpack_from("<III", obj, k) == (0x3F800000, 1, 1):
                        svc_value_off = k
                        break

        # 4) region getter：极小的 "mov eax,[rip]; ret"，返回 5 (CN)，并结合调用方确认
        call_targets = {}
        for i in range(n - 5):
            if text[i] == 0xE8:
                rel = struct.unpack_from("<i", text, i + 1)[0]
                t = text_va + i + 5 + rel
                if text_va <= t < text_va + text_size:
                    call_targets[t] = call_targets.get(t, 0) + 1
        region_cands = []
        for i in range(n - 10):
            if text[i] != 0x8B or text[i + 1] != 0x05:
                continue
            tail = text[i + 6:i + 12]
            if b"\xc3" not in tail[:6]:
                continue
            disp = struct.unpack_from("<i", text, i + 2)[0]
            target = text_va + i + 6 + disp
            raw = rpm(h, base + target, 4)
            if not raw or int.from_bytes(raw, "little") != 5:
                continue
            getter = text_va + i
            region_cands.append((getter, target, call_targets.get(getter, 0)))
        region_cands.sort(key=lambda x: -x[2])
        region_rva = region_cands[0][1] if region_cands else None

        return {
            "pid": pid, "base": base,
            "str_rva": str_rva, "refs": refs,
            "sig_rva": sig_rva, "uncensor_rva": uncensor_rva,
            "svc_rva": svc_rva, "svc_value_off": svc_value_off,
            "violence_rva": violence_rva,
            "region_rva": region_rva, "region_cands": region_cands,
        }
    finally:
        k32.CloseHandle(h)


def ini_section_for(exe_path):
    low = exe_path.lower()
    if "_forever_" in low:
        return "forever"
    if "_classic_era" in low:
        return "classic_era"
    if "_anniversary_" in low:
        return "anniversary"
    if "_classic_titan_" in low:
        return "classic_titan"
    if "_classic_" in low:
        return "classic"
    return "retail"


def write_ini(path, section, values, version, sha):
    raw = open(path, "rb").read()
    if raw.startswith((b"\xff\xfe", b"\xfe\xff")):
        enc = "utf-16"
    elif raw.startswith(b"\xef\xbb\xbf"):
        enc = "utf-8-sig"
    else:
        enc = "utf-8"
    text = raw.decode(enc)
    lines = text.splitlines(keepends=True)
    cur = None
    found = False
    seen_svc = False
    out = []
    eol_default = "\r\n" if b"\r\n" in raw else "\n"
    keys = {"uncensor_rva": "0x%X", "svc_rva": "0x%X",
            "region_rva": "0x%X", "sig_rva": "0x%X",
            "svc_value_off": "0x%X", "violence_rva": "0x%X"}
    seen_viol = False
    for line in lines:
        s = line.strip()
        eol = "\r\n" if line.endswith("\r\n") else "\n"
        m = re.match(r"^\[(.+?)\]$", s)
        if m:
            # 旧 ini 没有 svc_value_off / violence_rva 行时，在节末尾补上
            if cur == section and not seen_svc:
                out.append(f"svc_value_off = {keys['svc_value_off'] % values['svc_value_off']}{eol_default}")
                seen_svc = True
            if cur == section and not seen_viol:
                out.append(f"violence_rva = {keys['violence_rva'] % values['violence_rva']}{eol_default}")
                seen_viol = True
            cur = m.group(1)
        if cur == section:
            found = True
            m2 = re.match(r"^(\s*)(uncensor_rva|svc_rva|region_rva|sig_rva|svc_value_off|violence_rva)(\s*=\s*)(\S+)", line)
            if m2:
                key = m2.group(2)
                if key == "svc_value_off":
                    seen_svc = True
                elif key == "violence_rva":
                    seen_viol = True
                line = f"{m2.group(1)}{key}{m2.group(3)}{keys[key] % values[key]}{eol}"
            elif re.match(r"^\s*;?\s*version\s*=", line):
                line = f"version = {version}{eol}"
            elif re.match(r"^\s*;?\s*sha256\s*=", line):
                line = f"sha256  = {sha}{eol}"
        out.append(line)
    if cur == section and not seen_svc:
        out.append(f"svc_value_off = {keys['svc_value_off'] % values['svc_value_off']}{eol_default}")
    if cur == section and not seen_viol:
        out.append(f"violence_rva = {keys['violence_rva'] % values['violence_rva']}{eol_default}")
    if not found:
        raise SystemExit(f"section [{section}] not found in {path}")
    open(path, "wb").write("".join(out).encode(enc))


WOW_NAMES = ("wow.exe", "wowclassic.exe")


def running_clients():
    out = []
    for pid, name in list_processes():
        if name.lower() not in WOW_NAMES:
            continue
        p = process_path(pid)
        if p:
            out.append((pid, p))
    return out


def pick_client(exe_arg, pid_arg):
    if exe_arg:
        return os.path.abspath(exe_arg), pid_arg
    if pid_arg is not None:
        p = process_path(pid_arg)
        if not p:
            raise SystemExit(f"pid {pid_arg} is not a running process")
        if os.path.basename(p).lower() not in WOW_NAMES:
            raise SystemExit(f"pid {pid_arg} is {p}, not Wow.exe / WowClassic.exe")
        return os.path.abspath(p), pid_arg
    cands = running_clients()
    if not cands:
        raise SystemExit("no running Wow.exe / WowClassic.exe found; start the client to the login screen, or pass the exe path")
    if len(cands) > 1:
        msg = ["multiple clients are running; specify --pid or the exe path:"]
        msg += [f"  {pid}  {p}" for pid, p in cands]
        raise SystemExit("\n".join(msg))
    pid, p = cands[0]
    return os.path.abspath(p), pid


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("exe", nargs="?", help="path to Wow.exe / WowClassic.exe; omit to auto-detect the running client")
    ap.add_argument("--pid", type=int, default=None)
    ap.add_argument("--ini", default="CN-WoW Patcher.ini")
    ap.add_argument("--section", default=None)
    ap.add_argument("--write", action="store_true", help="write values into the ini")
    args = ap.parse_args()

    exe, pid = pick_client(args.exe, args.pid)
    r = scan_offsets(exe, pid)
    section = args.section or ini_section_for(exe)
    print(f"client   : {exe}")
    print(f"pid      : {r['pid']}  base=0x{r['base']:X}")
    print(f"section  : [{section}]")
    print(f"version  : {file_version(exe) or '?'}")
    print(f"sha256   : {sha256(exe)}")
    print(f"sig_rva      = 0x{r['sig_rva']:X}")
    print(f"uncensor_rva = 0x{r['uncensor_rva']:X}")
    print(f"svc_rva      = 0x{r['svc_rva']:X}  (uncensor - 0xB8)")
    print(f"svc_value_off = 0x{r['svc_value_off']:X}" if r["svc_value_off"] else "svc_value_off = ? (pattern not found)")
    print(f"violence_rva = 0x{r['violence_rva']:X}" if r["violence_rva"] else "violence_rva = ? (pattern not found)")
    if r["region_cands"]:
        print("region candidates (getter, data rva, direct callers):")
        for g, d, c in r["region_cands"][:6]:
            print(f"  0x{g:X} -> data 0x{d:X}  callers={c}")
        print(f"region_rva   = 0x{r['region_rva']:X}  (best)")
    else:
        print("region_rva   = ? (no candidate returning 5)")
    print()
    print("python dict:")
    print("  " + repr({k: (hex(v) if isinstance(v, int) else v)
                      for k, v in r.items() if k in
                      ("sig_rva", "uncensor_rva", "svc_rva", "svc_value_off", "violence_rva", "region_rva")}))

    if args.write:
        if not r["svc_value_off"]:
            raise SystemExit("refusing to write: svc_value_off not found")
        if r["region_rva"] is None:
            print("note: no region candidate; writing region_rva = 0 (diagnostic only)")
        elif not r["region_cands"] or r["region_cands"][0][2] == 0:
            print("note: region candidate has no direct callers; region_rva is diagnostic only")
        write_ini(args.ini, section, {
            "uncensor_rva": r["uncensor_rva"], "svc_rva": r["svc_rva"],
            "region_rva": r["region_rva"] or 0, "sig_rva": r["sig_rva"],
            "svc_value_off": r["svc_value_off"],
            "violence_rva": r["violence_rva"] or 0,
        }, file_version(exe) or "?", sha256(exe))
        print(f"\nwritten to {args.ini} [{section}]")


if __name__ == "__main__":
    main()
