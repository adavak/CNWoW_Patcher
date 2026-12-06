# -*- coding: utf-8 -*-

import ctypes
import ctypes.wintypes as wt
import concurrent.futures
import threading
import time
import subprocess
import os
import re
import random
import string
import tkinter as tk
from tkinter import messagebox
import pystray
from PIL import Image, ImageDraw, ImageFont

k32 = ctypes.windll.kernel32
k32.OpenProcess.argtypes = [wt.DWORD, wt.BOOL, wt.DWORD]
k32.OpenProcess.restype = wt.HANDLE
k32.CloseHandle.argtypes = [wt.HANDLE]
k32.CloseHandle.restype = wt.BOOL
k32.CreateToolhelp32Snapshot.restype = wt.HANDLE
k32.VirtualQueryEx.argtypes = [wt.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t]
k32.VirtualQueryEx.restype = ctypes.c_size_t
k32.ReadProcessMemory.argtypes = [wt.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
k32.ReadProcessMemory.restype = wt.BOOL
k32.WriteProcessMemory.argtypes = [wt.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
k32.VirtualAllocEx.restype = ctypes.c_void_p
k32.VirtualAllocEx.argtypes = [wt.HANDLE, ctypes.c_void_p, ctypes.c_size_t, wt.DWORD, wt.DWORD]
k32.WriteProcessMemory.restype = wt.BOOL
k32.Process32FirstW.argtypes = [wt.HANDLE, ctypes.c_void_p]
k32.Process32NextW.argtypes = [wt.HANDLE, ctypes.c_void_p]
k32.QueryFullProcessImageNameW.argtypes = [wt.HANDLE, wt.DWORD, ctypes.c_wchar_p, ctypes.POINTER(wt.DWORD)]
k32.QueryFullProcessImageNameW.restype = wt.BOOL

class FILETIME(ctypes.Structure):
    _fields_ = [("dwLowDateTime", wt.DWORD), ("dwHighDateTime", wt.DWORD)]

k32.GetProcessTimes.argtypes = [wt.HANDLE, ctypes.POINTER(FILETIME), ctypes.POINTER(FILETIME), ctypes.POINTER(FILETIME), ctypes.POINTER(FILETIME)]
k32.GetProcessTimes.restype = wt.BOOL

_SCAN_EXECUTOR = concurrent.futures.ThreadPoolExecutor(max_workers=8)

PROCESS_QUERY_INFORMATION = 0x0400
PROCESS_QUERY_LIMITED_INFORMATION = 0x1000
PROCESS_VM_READ = 0x0010
PROCESS_VM_WRITE = 0x0020
PROCESS_VM_OPERATION = 0x0008
MEM_COMMIT = 0x1000
MEM_PRIVATE = 0x20000
BATTLE_NET_NAMES = ("battle.net.exe", "battle.net")

BG = "#16171d"
PANEL = "#1e2026"
TEXT = "#f8f8f8"
MUTED = "#8f96a3"
ACCENT = "#0074e0"
ACCENT_H = "#44a4fc"
ACCENT_HV = "#1f8af0"
GREEN = "#35c47a"
ORANGE = "#e8943a"
GRAY = "#5c6470"
GOLD = "#ffd700"
FONT = "Microsoft YaHei UI"
_FONT_PATH = os.path.join(os.environ["WINDIR"], "Fonts", "segoeuib.ttf")
APP_VER = "v1.18.0"
APP_AUTHOR = "Adavak"
PREFIX = b"\x64\x62\x96"
RAW_CDE = b"\x06\x00\x00\x00\x06\x00\x00\x00\x09\x00\x00\x00\x01\x00\x00\x00\x10\x00\x00\x00\x01\x00\x00\x00"
PAIR_6 = b"\x06\x00\x00\x00"
PAIR_65 = b"\x06\x00\x00\x00\x05\x00\x00\x00"
PAIR_84 = b"\x08\x00\x00\x00\x04\x00\x00\x00"
SENTINEL = b"\xFE\xFF\xFF\xFF"
KEY_SEQ = ("up", "up", "down", "down", "left", "right", "left", "right", "b", "a")
WORD_WANT = "whosyourdaddy"

class MEMORY_BASIC_INFORMATION(ctypes.Structure):
    _fields_ = [
        ("BaseAddress", ctypes.c_void_p), ("AllocationBase", ctypes.c_void_p),
        ("AllocationProtect", wt.DWORD), ("PartitionId", wt.WORD),
        ("RegionSize", ctypes.c_size_t), ("State", wt.DWORD),
        ("Protect", wt.DWORD), ("Type", wt.DWORD),
    ]

class PROCESSENTRY32(ctypes.Structure):
    _fields_ = [("dwSize", wt.DWORD), ("cntUsage", wt.DWORD), ("th32ProcessID", wt.DWORD),
                ("th32DefaultHeapID", ctypes.c_void_p), ("th32ModuleID", wt.DWORD),
                ("cntThreads", wt.DWORD), ("th32ParentProcessID", wt.DWORD),
                ("pcPriClassBase", ctypes.c_long), ("dwFlags", wt.DWORD),
                ("szExeFile", ctypes.c_wchar * 260)]

def find_processes(names):
    pids = []
    snap = k32.CreateToolhelp32Snapshot(0x00000002, 0)
    if snap in (0, -1):
        return pids
    pe = PROCESSENTRY32()
    pe.dwSize = ctypes.sizeof(PROCESSENTRY32)
    if k32.Process32FirstW(snap, ctypes.byref(pe)):
        while True:
            if pe.szExeFile.lower() in names:
                pids.append(pe.th32ProcessID)
            if not k32.Process32NextW(snap, ctypes.byref(pe)):
                break
    k32.CloseHandle(snap)
    return pids

def get_process_path(pid):
    h = k32.OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, False, pid)
    if not h:
        return None
    try:
        buf = ctypes.create_unicode_buffer(1024)
        sz = wt.DWORD(1024)
        if k32.QueryFullProcessImageNameW(h, 0, buf, ctypes.byref(sz)):
            return buf.value
    finally:
        k32.CloseHandle(h)
    return None

def battle_net_running():
    return bool(find_processes(BATTLE_NET_NAMES))

def _try_wow_under(d, product, exe="Wow.exe"):
    p = os.path.join(d, product, exe)
    return p if os.path.isfile(p) else None

def _scan_installed_keys(product, exe="Wow.exe"):
    import winreg
    roots = [
        (winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall"),
        (winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall"),
        (winreg.HKEY_CURRENT_USER, r"SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall"),
        (winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\WOW6432Node\Blizzard Entertainment"),
        (winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\Blizzard Entertainment"),
    ]
    for hive, path in roots:
        try:
            k = winreg.OpenKey(hive, path, 0, winreg.KEY_READ)
        except OSError:
            continue
        i = 0
        try:
            while True:
                try:
                    name = winreg.EnumKey(k, i)
                except OSError:
                    break
                i += 1
                try:
                    sk = winreg.OpenKey(k, name, 0, winreg.KEY_READ)
                except OSError:
                    continue
                try:
                    for val in ("InstallLocation", "InstallPath"):
                        try:
                            inst, _ = winreg.QueryValueEx(sk, val)
                        except OSError:
                            continue
                        if inst:
                            p = _try_wow_under(inst, product, exe)
                            if p:
                                return p
                finally:
                    winreg.CloseKey(sk)
        finally:
            winreg.CloseKey(k)
    return None

def _scan_siblings(known_path, product, exe="Wow.exe"):
    d = os.path.dirname(os.path.dirname(os.path.dirname(known_path)))
    try:
        for name in os.listdir(d):
            p = os.path.join(d, name)
            if os.path.isdir(p):
                cand = os.path.join(p, product, exe)
                if os.path.isfile(cand):
                    return cand
    except OSError:
        pass
    return None

def detect_wow_path(no_fallback=False):
    for pid in find_processes(WOW_EXE_NAMES):
        h = k32.OpenProcess(PROCESS_QUERY_INFORMATION, False, pid)
        if not h:
            continue
        try:
            buf = ctypes.create_unicode_buffer(1024)
            size = wt.DWORD(1024)
            if k32.QueryFullProcessImageNameW(h, 0, buf, ctypes.byref(size)):
                p = buf.value
                if client_kind(p) == "retail" and os.path.isfile(p):
                    return p
        finally:
            k32.CloseHandle(h)
    p = _scan_installed_keys("_retail_")
    if p:
        return p
    if not no_fallback:
        f = detect_wow_path_forever(True)
        if f:
            return _scan_siblings(f, "_retail_")
    return None

def detect_wow_path_forever(no_fallback=False):
    for pid in find_processes(WOW_EXE_NAMES):
        h = k32.OpenProcess(PROCESS_QUERY_INFORMATION, False, pid)
        if not h:
            continue
        try:
            buf = ctypes.create_unicode_buffer(1024)
            size = wt.DWORD(1024)
            if k32.QueryFullProcessImageNameW(h, 0, buf, ctypes.byref(size)):
                p = buf.value
                if client_kind(p) == "forever" and os.path.isfile(p):
                    return p
        finally:
            k32.CloseHandle(h)
    p = _scan_installed_keys("_forever_")
    if p:
        return p
    if not no_fallback:
        r = detect_wow_path(True)
        if r:
            return _scan_siblings(r, "_forever_")
    return None

def get_proc_start_time(pid):
    h = k32.OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, False, pid)
    if not h:
        return 0
    try:
        ct, et, kt, ut = FILETIME(), FILETIME(), FILETIME(), FILETIME()
        if k32.GetProcessTimes(h, ctypes.byref(ct), ctypes.byref(et), ctypes.byref(kt), ctypes.byref(ut)):
            return (ct.dwHighDateTime << 32) | ct.dwLowDateTime
        return 0
    finally:
        k32.CloseHandle(h)

def get_private_regions(h):
    regions = []
    addr = 0
    mbi = MEMORY_BASIC_INFORMATION()
    while True:
        r = k32.VirtualQueryEx(h, ctypes.c_void_p(addr), ctypes.byref(mbi), ctypes.sizeof(mbi))
        if r == 0:
            break
        base = mbi.BaseAddress or 0
        size = mbi.RegionSize
        addr = base + size
        if mbi.State != MEM_COMMIT or size > 0x80000000:
            continue
        if mbi.Type != MEM_PRIVATE:
            continue
        if not (mbi.Protect & (0x04 | 0x40 | 0x08)):
            continue
        regions.append((base, size))
    return regions

def scan_region(h, base, size, target):
    patched = 0
    want = 0x40 + target * 2
    off = 0
    while off < size:
        chunk = min(4 * 1024 * 1024, size - off)
        read_len = min(chunk + 0x220, size - off)
        buf = ctypes.create_string_buffer(read_len)
        br = ctypes.c_size_t(0)
        ok = k32.ReadProcessMemory(h, ctypes.c_void_p(base + off), buf, read_len, ctypes.byref(br))
        if ok and br.value:
            data = bytes(buf.raw[:br.value])
            idx = 0
            while True:
                i = data.find(PREFIX, idx)
                if i < 0 or i >= chunk:
                    break
                if i + 4 < len(data) and data[i + 4] == 0x01:
                    tgt = base + off + i + 3
                    if data[i + 3] != want:
                        val = ctypes.c_ubyte(want)
                        bw = ctypes.c_size_t(0)
                        if k32.WriteProcessMemory(h, ctypes.c_void_p(tgt), ctypes.byref(val), 1, ctypes.byref(bw)):
                            patched += 1
                idx = i + 1
            # 12.1.7+: the zhCN Locale row is 8 bytes = 4-byte Name_lang +
            # packed ID | WowLocale<<6 | FontFileDataID<<10. ClientDisplayExpansion
            # lives in the DB2 common_data map. Patch the raw common_data copy
            # first, then the parsed runtime map; the row ID and WowLocale stay
            # untouched. Match the key (6) and Locale tail, not the value, so
            # chaos mode can rewrite an arbitrary expansion value.
            tail = RAW_CDE[8:]
            idx = 0
            while True:
                i = data.find(tail, idx)
                if i < 0 or i >= chunk:
                    break
                idx = i + 1
                if i < 8 or data[i - 8:i - 4] != PAIR_6:
                    continue
                if i + len(tail) > len(data):
                    continue
                val = ctypes.c_uint32(target)
                bw = ctypes.c_size_t(0)
                if k32.WriteProcessMemory(h, ctypes.c_void_p(base + off + i - 4), ctypes.byref(val), 4, ctypes.byref(bw)):
                    patched += 1
            # Parsed common_data map entry for record 6: key 6 followed by the
            # 0xFFFFFFFE sentinel, with the Locale Cfg pairs (6,5) and (8,4)
            # nearby. Patch only the value.
            idx = 0
            while True:
                i = data.find(SENTINEL, idx)
                if i < 0 or i >= chunk:
                    break
                idx = i + 1
                if i < 8:
                    continue
                j = i - 8
                if data[j:j + 4] != PAIR_6:
                    continue
                win = data[max(0, j - 0x100):min(len(data), j + 0x100)]
                if PAIR_65 not in win or PAIR_84 not in win:
                    continue
                val = ctypes.c_uint32(target)
                bw = ctypes.c_size_t(0)
                if k32.WriteProcessMemory(h, ctypes.c_void_p(base + off + j + 4), ctypes.byref(val), 4, ctypes.byref(bw)):
                    patched += 1
        off += chunk
    return patched

def patch_all(targets):
    results = []
    for pid in find_processes(WOW_EXE_NAMES):
        if pid not in targets:
            continue
        path = get_process_path(pid)
        if not path or client_kind(path) != "retail":
            continue
        # 载入界面跟着语言走：只修 zhCN；非 zhCN 正式服只做反和谐
        tl = read_wtf_value(path, "SET textLocale")
        if tl is None or tl.upper() != "ZHCN":
            continue
        portal = read_wtf_portal(path)
        if portal and portal.upper() != "CN":
            continue
        h = k32.OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION, False, pid)
        if not h:
            continue
        try:
            regions = get_private_regions(h)
            target = targets[pid]
            results_scans = list(_SCAN_EXECUTOR.map(lambda r: scan_region(h, r[0], r[1], target), regions))
            s = sum(results_scans)
            results.append((pid, s, target))
        finally:
            k32.CloseHandle(h)
    return results

# ---- 反和谐: overrideArchive 默认值锁定 ----
# 12.1.7 启动 ~759ms 时注册代码按 region==5 把 CVar 默认值写成 1，
# StartupService 初始化立即读走；代码段受保护不可写，只能在该窗口内盲写 .data。
# 版本相关偏移。默认值对应当前适配的客户端；脚本同目录的
# "CN-WoW Patcher.ini" 可以覆盖，客户端更新后只改 ini 即可。
DEFAULT_OFFSETS = {
    "retail":  {"uncensor_rva": 0x8651C98, "svc_rva": 0x8651BE0, "region_rva": 0x5E5F014, "sig_rva": 0x313853},
    "forever": {"uncensor_rva": 0x84A3608, "svc_rva": 0x84A3550, "region_rva": 0x5D34014, "sig_rva": 0x30E9B3},
    # 其他国服客户端：未适配，ini 填好 4 个 RVA 后启用
    "classic_era":   {"uncensor_rva": 0, "svc_rva": 0, "region_rva": 0, "sig_rva": 0},
    "anniversary":   {"uncensor_rva": 0, "svc_rva": 0, "region_rva": 0, "sig_rva": 0},
    "classic_titan": {"uncensor_rva": 0, "svc_rva": 0, "region_rva": 0, "sig_rva": 0},
    "classic":       {"uncensor_rva": 0, "svc_rva": 0, "region_rva": 0, "sig_rva": 0},
}

CLIENT_DIRS = (
    ("_forever_", "forever"),
    ("_classic_era", "classic_era"),
    ("_anniversary_", "anniversary"),
    ("_classic_titan_", "classic_titan"),
    ("_classic_", "classic"),
    ("_retail_", "retail"),
)

def client_kind(path):
    for needle, kind in CLIENT_DIRS:
        if needle in path:
            return kind
    return None

def offsets_ready(off):
    return bool(off and off.get("uncensor_rva") and off.get("svc_rva")
                and off.get("region_rva") and off.get("sig_rva"))

def load_offsets():
    import configparser
    offs = {k: dict(v) for k, v in DEFAULT_OFFSETS.items()}
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "CN-WoW Patcher.ini")
    try:
        raw = open(path, "rb").read()
        enc = "utf-16" if raw.startswith((b"\xff\xfe", b"\xfe\xff")) else "utf-8-sig"
        cp = configparser.ConfigParser()
        cp.read_string(raw.decode(enc))
    except Exception:
        return offs
    for sec in offs:
        for key in offs[sec]:
            try:
                v = int(cp.get(sec, key).strip(), 0)
            except Exception:
                continue
            if v == 0 or 0x10000 <= v < 0x80000000:
                offs[sec][key] = v
    return offs

OFFSETS = load_offsets()
# 补丁窗口：进程启动 2 分钟后注册/登录窗口结束，完全放手，只监视新进程
PATCH_ACTIVE_SEC = 120.0
# 只在注册瞬间压 region；太早压会被游戏早期初始化缓存并上报给战网。
# 太晚 attach（注册已结束）则完全不压。
REGION_PRESS_DELAY_SEC = 0.65
REGION_PRESS_MAX_AGE_SEC = 1.5
# 正式服/无限服进程是 Wow.exe，经典系（经典旧世/周年服/时光服/怀旧服）是 WowClassic.exe
WOW_EXE_NAMES = ("wow.exe", "wow", "wowclassic.exe", "wowclassic")
CLIENT_META = {
    "retail":        {"dir": "_retail_",        "exe": "Wow.exe",        "label": "正式服",     "product": "wow"},
    "forever":       {"dir": "_forever_",       "exe": "Wow.exe",        "label": "无限服",     "product": "wowf"},
    "classic_era":   {"dir": "_classic_era_",   "exe": "WowClassic.exe", "label": "经典旧世",   "product": "wow_classic_era"},
    "anniversary":   {"dir": "_anniversary_",   "exe": "WowClassic.exe", "label": "周年服",     "product": "wow_anniversary"},
    "classic_titan": {"dir": "_classic_titan_", "exe": "WowClassic.exe", "label": "时光服",     "product": "wow_classic_titan"},
    "classic":       {"dir": "_classic_",       "exe": "WowClassic.exe", "label": "熊猫人怀旧", "product": "wow_classic"},
}
CLIENT_ALWAYS = ("retail", "forever")

def detect_client_path(kind):
    meta = CLIENT_META.get(kind)
    if not meta:
        return None
    for pid in find_processes(WOW_EXE_NAMES):
        path = get_process_path(pid)
        if path and client_kind(path) == kind and os.path.isfile(path):
            return path
    p = _scan_installed_keys(meta["dir"], meta["exe"])
    if p:
        return p
    base = detect_wow_path(True) or detect_wow_path_forever(True)
    if base:
        return _scan_siblings(base, meta["dir"], meta["exe"])
    return None

def proc_age(pid):
    ct = get_proc_start_time(pid)
    if not ct:
        return None
    return time.time() - (ct / 1e7 - 11644473600.0)

class MODULEENTRY32W(ctypes.Structure):
    _fields_ = [("dwSize", wt.DWORD), ("th32ModuleID", wt.DWORD),
                ("th32ProcessID", wt.DWORD), ("GlblcntUsage", wt.DWORD),
                ("ProccntUsage", wt.DWORD), ("modBaseAddr", ctypes.c_void_p),
                ("modBaseSize", wt.DWORD), ("hModule", wt.HMODULE),
                ("szModule", wt.WCHAR * 256), ("szExePath", wt.WCHAR * 260)]

k32.Module32FirstW.argtypes = [wt.HANDLE, ctypes.c_void_p]
k32.Module32NextW.argtypes = [wt.HANDLE, ctypes.c_void_p]

def find_wow_module_base(pid):
    snap = k32.CreateToolhelp32Snapshot(0x18, pid)  # SNAPMODULE | SNAPMODULE32
    if not snap or snap == ctypes.c_void_p(-1).value:
        return None
    me = MODULEENTRY32W()
    me.dwSize = ctypes.sizeof(me)
    base = None
    try:
        ok = k32.Module32FirstW(snap, ctypes.byref(me))
        while ok:
            if me.szModule.lower() in ("wow.exe", "wowclassic.exe"):
                base = me.modBaseAddr
                break
            ok = k32.Module32NextW(snap, ctypes.byref(me))
    finally:
        k32.CloseHandle(snap)
    return base

def rpm(h, addr, size):
    buf = ctypes.create_string_buffer(size)
    got = ctypes.c_size_t(0)
    if not k32.ReadProcessMemory(h, ctypes.c_void_p(addr), buf, size, ctypes.byref(got)):
        return None
    return buf.raw[:got.value]

def _pin_writer(pid, base, rva):
    h = k32.OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION, False, pid)
    if not h:
        return
    try:
        zero = ctypes.c_byte(0)
        bw = ctypes.c_size_t(0)
        addr = ctypes.c_void_p(base + rva)
        end = time.time() + 10.0
        while time.time() < end:
            if not k32.WriteProcessMemory(h, addr, ctypes.byref(zero), 1, ctypes.byref(bw)):
                break
            if not k32.WaitForSingleObject(h, 0):
                break
            time.sleep(0.001)
    finally:
        k32.CloseHandle(h)

def read_wtf_value(exe_path, key):
    if not exe_path:
        return None
    path = os.path.join(os.path.dirname(exe_path), "WTF", "Config.wtf")
    try:
        data = open(path, "rb").read(65536).decode("latin1", "ignore")
    except OSError:
        return None
    i = data.find(key)
    if i < 0:
        return None
    q = data.find('"', i)
    e = data.find('"', q + 1) if q >= 0 else -1
    if q < 0 or e < 0:
        return None
    return data[q + 1:e]

def read_wtf_portal(exe_path):
    return read_wtf_value(exe_path, "SET portal")

def running_portal():
    # 返回 (是否需要反和谐, portal 名)；与 uncensor_pin 的区域门控一致：读不到按国服处理
    name = ""
    for pid in find_processes(WOW_EXE_NAMES):
        path = get_process_path(pid)
        if not path:
            continue
        if client_kind(path) not in ("retail", "forever"):
            continue  # 未适配客户端不参与状态判断
        portal = read_wtf_portal(path)
        if portal is None:
            return True, name
        if not name:
            name = portal
        if portal.upper() == "CN":
            return True, name
    return False, name

def uncensor_pin(pid, log):
    age = proc_age(pid)
    if age is not None and age >= PATCH_ACTIVE_SEC:
        log("pid %d: 启动已 %.0f 秒，反和谐窗口已过，跳过" % (pid, age))
        return
    base = None
    deadline = time.time() + 5.0
    while not base and time.time() < deadline:
        base = find_wow_module_base(pid)
        if not base:
            time.sleep(0.005)
    if not base:
        return
    h = k32.OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION, False, pid)
    if not h:
        return
    exe_path = ""
    pbuf = ctypes.create_unicode_buffer(1024)
    psz = wt.DWORD(1024)
    if k32.QueryFullProcessImageNameW(h, 0, pbuf, ctypes.byref(psz)):
        exe_path = pbuf.value
    kind = client_kind(exe_path) if exe_path else "retail"
    off = OFFSETS.get(kind or "")
    if not offsets_ready(off):
        log("pid %d: 该客户端版本尚未适配，已跳过" % pid)
        k32.CloseHandle(h)
        return
    rva = off["uncensor_rva"]
    portal = read_wtf_portal(exe_path)
    if portal and portal.upper() != "CN":
        log("pid %d: 客户端区域为 %s（非国服），反和谐无需处理" % (pid, portal))
        k32.CloseHandle(h)
        return
    sig_rva = off["sig_rva"]
    # .text 启动早期是加密的（约 190ms 才解密），轮询到解密后再校验
    sig_ok = False
    sig_end = time.time() + 2.5
    while time.time() < sig_end:
        sig = rpm(h, base + sig_rva, 3)
        if sig == bytes([0x0F, 0x94, 0xC3]):
            sig_ok = True
            break
        if k32.WaitForSingleObject(h, 10) == 0:
            break
    if not sig_ok:
        log("pid %d: 未适配的客户端版本，已跳过反和谐" % pid)
        k32.CloseHandle(h)
        return
    # 运行时区域参考：启动早期可能是临时默认值（实测 forever CN 构建 ~800ms 读到 1），
    # 不能据此判定非国服；门控仍以 WTF 的 portal 为准。
    # 到压 region 的时机再读当前值：已经是非 0 非 5 就不压（注册本来就会写 0）。
    press_at = 0.0
    press_allowed = True
    if age is not None and age >= REGION_PRESS_MAX_AGE_SEC:
        press_allowed = False
    elif age is not None and age < REGION_PRESS_DELAY_SEC:
        press_at = time.time() + (REGION_PRESS_DELAY_SEC - age)
    for _ in range(3):
        threading.Thread(target=_pin_writer, args=(pid, base, rva), daemon=True).start()
    n = 0
    region_done = True
    try:
        zero = ctypes.c_byte(0)
        bw = ctypes.c_size_t(0)
        addr = ctypes.c_void_p(base + rva)
        svc_rva = off["svc_rva"]
        region_addr = ctypes.c_void_p(base + off["region_rva"])
        region_val = ctypes.c_uint32(0)
        five = ctypes.c_uint32(5)
        region_done = not press_allowed
        press_decided = False
        burst_end = time.time() + 10.0
        pin_end = time.time() + (PATCH_ACTIVE_SEC - (age or 0))
        fails = 0
        # 一直写到进程启动满 2 分钟：注册窗口和登录重新注册都在这段时间内。
        # 启动窗口全速，之后降到 50ms，避免空转吃满 CPU。
        while time.time() < pin_end:
            if not k32.WriteProcessMemory(h, addr, ctypes.byref(zero), 1, ctypes.byref(bw)):
                fails += 1
                if fails > 64:
                    break
            else:
                fails = 0
            n += 1
            if not region_done:
                due = (press_at == 0.0 or time.time() >= press_at)
                # 到点先读一次当前 region：已经是非 0 非 5，注册本来就会写 0，不再压。
                if due and not press_decided:
                    press_decided = True
                    cur = rpm(h, base + off["region_rva"], 4)
                    if cur and struct.unpack("<I", cur)[0] not in (0, 5):
                        region_done = True
                # 与 C 版一致：每 8 轮压一次 region、每 64 轮检查服务对象。
                # 不能每轮检查：服务对象指针短暂非零会导致 region 过早还原。
                if not region_done and due and (n & 7) == 0:
                    k32.WriteProcessMemory(h, region_addr, ctypes.byref(region_val), 4, ctypes.byref(bw))
                if not region_done and (n & 0x3F) == 0:
                    sp = rpm(h, base + svc_rva, 8)
                    if sp and struct.unpack("<Q", sp)[0]:
                        k32.WriteProcessMemory(h, region_addr, ctypes.byref(five), 4, ctypes.byref(bw))
                        region_done = True
            if not k32.WaitForSingleObject(h, 0):
                break
            # 启动窗口全速（同 C/v1.16），之后 50ms
            if time.time() >= burst_end:
                time.sleep(0.05)

    finally:
        # 兜底：窗口结束或线程退出时若 region 还没还原，写回 5（失败无害）。
        if not region_done:
            k32.WriteProcessMemory(h, region_addr, ctypes.byref(five), 4, ctypes.byref(bw))
        k32.CloseHandle(h)
    log("反和谐: overrideArchive 默认值已锁定 (pid %d, %d 次, rva 0x%X)" % (pid, n, rva))

def find_battlenet_path():
    for pid in find_processes(("battle.net.exe", "battle.net")):
        p = get_process_path(pid)
        if p and os.path.isfile(p):
            return p
    for p in ("C:/Program Files (x86)/Battle.net/Battle.net.exe", "C:/Program Files/Battle.net/Battle.net.exe"):
        if os.path.isfile(p):
            return p
    return None

def _enum_new_wow(seen):
    # 轻量新进程检测：K32EnumProcesses 只取 pid 数组，只对首次出现的 pid 查路径
    k32.K32EnumProcesses.argtypes = [ctypes.POINTER(wt.DWORD), wt.DWORD,
                                     ctypes.POINTER(wt.DWORD)]
    arr = (wt.DWORD * 1024)()
    need = wt.DWORD(0)
    if not k32.K32EnumProcesses(arr, ctypes.sizeof(arr), ctypes.byref(need)):
        return []
    n = min(need.value // 4, 1024)
    out = []
    new_seen = set()
    for i in range(n):
        pid = arr[i]
        new_seen.add(pid)
        if pid in seen:
            continue
        path = get_process_path(pid)
        if path and os.path.basename(path).lower() in ("wow.exe", "wowclassic.exe"):
            out.append(pid)
    seen.clear()
    seen.update(new_seen)
    return out

class App:
    def __init__(self, root):
        self.root = root
        root.title("CN-WoW Patcher   " + APP_VER + "   Author: " + APP_AUTHOR)
        root.resizable(False, False)
        root.tk.call("tk", "scaling", root.winfo_fpixels("1i") / 72.0)
        root.configure(bg=BG)

        self.game_running = False
        self.last_pids = set()
        self.last_value = 11
        self.retail_running = False
        self.retail_zhcn = False
        self.launch_target = "retail"
        self.targets = {}
        self.pending_targets = {}
        self.mode_history = []
        self.log_open = False
        self.log_data = []
        self.key_buf = []
        self.word_buf = []
        self.patched_pids = set()
        self.patch_deadline = {}
        self.scan_deadline = {}
        self.proc_start = {}
        self.client_cache = {}
        self.locale_cache = {}
        self.patch_expired = set()
        self.other_running = False
        self._probe_time = 0.0
        self._probe_bnet = False
        self._probe_portal = (True, "")
        self.last_bnet = None
        self.last_status = None
        self.last_status_color = None

        root.geometry("714x360")

        tk.Label(root, text="通过战网或点击下面按钮启动游戏", font=(FONT, -18),
                 bg=BG, fg=MUTED).place(relx=0.5, y=21, anchor="n", width=720, height=30)

        self.bnet_dot = tk.Canvas(root, width=18, height=18, bg=BG, highlightthickness=0)
        self.bnet_dot.place(x=30, y=75)
        self.bnet_dot_id = self.bnet_dot.create_oval(2, 2, 17, 17, fill=GRAY, outline="")
        self.bnet_var = tk.StringVar(value="战网：检测中…")
        tk.Label(root, textvariable=self.bnet_var, font=(FONT, -21),
                 bg=BG, fg=TEXT, anchor="w").place(x=60, y=69, width=300, height=30)

        self.start_btn = tk.Button(root, text="▶  进入游戏（正式服）",
                                   font=(FONT, -24, "bold"),
                                   bg=ACCENT, fg="white", activebackground=ACCENT_H,
                                   activeforeground="white", relief="flat", bd=0,
                                   cursor="hand2", padx=15, pady=18)
        self.start_btn.place(x=60, y=114, width=600, height=69)
        self.start_btn.bind("<Enter>", lambda e: self.start_btn.config(bg=ACCENT_HV))
        self.start_btn.bind("<Leave>", lambda e: self.start_btn.config(bg=ACCENT))
        self.start_btn.config(command=self.launch_selected)
        self.start_btn.bind("<Button-3>", self.show_launch_menu)

        self.status_dot = tk.Canvas(root, width=18, height=18, bg=BG, highlightthickness=0)
        self.status_dot.place(x=30, y=207)
        self.status_dot_id = self.status_dot.create_oval(2, 2, 17, 17, fill=GRAY, outline="")
        self.status_var = tk.StringVar(value="等待游戏启动…")
        tk.Label(root, textvariable=self.status_var, font=(FONT, -21),
                 bg=BG, fg=TEXT, anchor="w").place(x=60, y=201, width=600, height=30)

        self.chaos_fixed = 0
        self.chaos_var = tk.BooleanVar(value=False)
        self.chaos_cb = tk.Checkbutton(root, text="混乱模式", variable=self.chaos_var,
                                       command=self.on_chaos_toggle,
                                       bg=BG, fg=TEXT, activebackground=BG, activeforeground=ACCENT_H,
                                       selectcolor=PANEL, font=(FONT, -21), cursor="hand2")
        self.chaos_cb.bind("<Button-3>", self.show_chaos_menu)
        self.chaos_cb.update_idletasks()
        cw = self.chaos_cb.winfo_reqwidth()
        self.chaos_cb.place(x=660 - cw, y=292, width=cw, height=33)
        self.record_mode()

        self.hint_lbl = tk.Label(root, text="", font=(FONT, -21), bg=BG, fg=GOLD, anchor="w")
        self.hint_lbl.place(x=30, y=296, width=496, height=26)

        self.log_text = None
        self.log_win = None
        for k in ("<Up>", "<Down>", "<Left>", "<Right>"):
            root.bind_all(k, lambda e, kk=k[1:-1]: self.on_key(kk))
        for ch in string.ascii_lowercase:
            root.bind_all("<Key-%s>" % ch, lambda e, c=ch: self.on_key(c))
            root.bind_all("<Key-%s>" % ch.upper(), lambda e, c=ch: self.on_key(c))

        self.tray_icon = self._make_tray_icon()
        threading.Thread(target=self.tray_icon.run, daemon=True).start()
        root.protocol("WM_DELETE_WINDOW", self.hide_to_tray)

        threading.Thread(target=self.patcher_loop, daemon=True).start()
        threading.Thread(target=self._uncensor_watch, daemon=True).start()
        self.root.after(200, self.refresh_ui)

    def _make_tray_icon(self):
        try:
            img = Image.open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "CNWoW.ico")).convert("RGBA")
        except Exception:
            img = Image.new("RGBA", (64, 64), (0, 0, 0, 0))
            d = ImageDraw.Draw(img)
            d.rounded_rectangle([2, 2, 62, 62], radius=10, fill=(0, 116, 224, 255))
            d.text((14, 8), "12", font=ImageFont.truetype(_FONT_PATH, 40),
                   fill=(255, 255, 255, 255))
        return pystray.Icon(
            "wow_locale_patcher", img, "CN-WoW Patcher   " + APP_VER + "   Author: " + APP_AUTHOR,
            pystray.Menu(
                pystray.MenuItem("显示窗口", self.show_window, default=True),
                pystray.MenuItem("彻底退出", self.quit_app),
            ))

    def hide_to_tray(self):
        self.root.withdraw()
        self.tray_icon.visible = True
        self.tray_icon.notify("CN-WoW Patcher 仍在后台运行\n右键托盘图标可彻底退出")

    def show_window(self, icon=None, item=None):
        self.root.after(0, self._show)

    def _show(self):
        self.tray_icon.visible = False
        self.root.deiconify()
        self.root.lift()
        self.root.focus_force()

    def quit_app(self, icon=None, item=None):
        self.tray_icon.stop()
        self.root.after(0, self.root.destroy)

    def launch_game(self):
        path = detect_wow_path()
        if not path or not os.path.isfile(path):
            messagebox.showwarning("错误", "找不到游戏，请先启动一次游戏。\n（未检测到运行中的游戏进程，注册表也无安装记录）")
            return
        try:
            target = self.target_for_mode()
            bn = find_battlenet_path()
            if bn:
                subprocess.Popen([bn, "--exec=launch WoW"])
                self.append_log("已通过战网启动正式服")
            else:
                proc = subprocess.Popen([path, "-launcherlogin", "-uid", "wow"], cwd=os.path.dirname(path))
                self.pending_targets[proc.pid] = (target, time.time())
                self.append_log("启动正式服: %s" % path)
        except Exception as e:
            messagebox.showerror("错误", "启动失败: " + str(e))

    def show_launch_menu(self, event):
        m = tk.Menu(self.root, tearoff=0)
        for kind, meta in CLIENT_META.items():
            # 已适配的始终显示；其余只在 ini 填好 4 个 RVA 后出现
            if kind not in CLIENT_ALWAYS and not offsets_ready(OFFSETS.get(kind)):
                continue
            m.add_command(label=meta["label"], command=lambda k=kind: self.set_launch_target(k))
        try:
            m.tk_popup(event.x_root, event.y_root)
        finally:
            m.grab_release()

    def set_launch_target(self, target):
        self.launch_target = target
        meta = CLIENT_META.get(target, CLIENT_META["retail"])
        self.start_btn.config(text="▶  进入游戏（%s）" % meta["label"])
        if target != "retail":
            self.chaos_cb.place_forget()
        else:
            self.chaos_cb.update_idletasks()
            cw = self.chaos_cb.winfo_reqwidth()
            self.chaos_cb.place(x=660 - cw, y=292, width=cw, height=33)

    def launch_selected(self):
        if self.launch_target == "retail":
            self.launch_game()
        elif self.launch_target == "forever":
            self.launch_game_forever()
        else:
            self.launch_client(self.launch_target)

    def launch_client(self, kind):
        meta = CLIENT_META[kind]
        path = detect_client_path(kind)
        if not path or not os.path.isfile(path):
            messagebox.showwarning("错误", "找不到%s，请先启动一次游戏。" % meta["label"])
            return
        try:
            target = self.target_for_mode()
            proc = subprocess.Popen([path, "-launcherlogin", "-uid", meta["product"]], cwd=os.path.dirname(path))
            self.pending_targets[proc.pid] = (target, time.time())
            self.append_log("启动%s: %s" % (meta["label"], path))
        except Exception as e:
            messagebox.showerror("错误", "启动失败: " + str(e))

    def launch_game_forever(self):
        path = detect_wow_path_forever()
        if not path or not os.path.isfile(path):
            messagebox.showwarning("错误", "找不到无限服，请先启动一次游戏。")
            return
        try:
            target = self.target_for_mode()
            proc = subprocess.Popen([path, "-launcherlogin", "-uid", "wowf"], cwd=os.path.dirname(path))
            self.pending_targets[proc.pid] = (target, time.time())
            self.append_log("启动无限服: %s" % path)
        except Exception as e:
            messagebox.showerror("错误", "启动失败: " + str(e))

    def on_key(self, k):
        if self.log_open:
            return
        k = k.lower()
        if k in ("up", "down", "left", "right"):
            self.key_buf.append(k)
            if len(self.key_buf) > 10:
                self.key_buf.pop(0)
            if "".join(self.key_buf) != KEY_SEQ[:len(self.key_buf)]:
                self.key_buf = []
            if tuple(self.key_buf) == KEY_SEQ:
                self.key_buf, self.word_buf = [], []
                self.open_log_mode()
            self.word_buf = []
        else:
            if k in ("a", "b"):
                self.key_buf.append(k)
                if len(self.key_buf) > 10:
                    self.key_buf.pop(0)
                if "".join(self.key_buf) != KEY_SEQ[:len(self.key_buf)]:
                    self.key_buf = []
                if tuple(self.key_buf) == KEY_SEQ:
                    self.key_buf, self.word_buf = [], []
                    self.open_log_mode()
                    return
            else:
                self.key_buf = []
            self.word_buf.append(k)
            if len(self.word_buf) > 13:
                self.word_buf.pop(0)
            if "".join(self.word_buf) != WORD_WANT[:len(self.word_buf)]:
                self.word_buf = []
            if "".join(self.word_buf) == WORD_WANT:
                self.key_buf, self.word_buf = [], []
                self.open_log_mode()

    def open_log_mode(self):
        self.log_open = True
        self.log_win = tk.Toplevel(self.root)
        self.log_win.title("CN-WoW Patcher · Log")
        self.log_win.configure(bg=PANEL)
        self.log_win.protocol("WM_DELETE_WINDOW", self.close_log_win)
        self.log_text = tk.Text(self.log_win, width=60, height=20, bg=PANEL, fg=TEXT,
                                font=(FONT, -21), state="disabled", relief="flat", bd=0)
        self.log_text.pack(fill="both", expand=True)
        self.append_log("秘籍生效！Log 模式开启")

    def close_log_win(self):
        self.log_open = False
        self.log_win.destroy()
        self.log_win = None

    def append_log(self, msg):
        ts = time.strftime("%H:%M:%S")
        self.log_data.append("[%s] %s" % (ts, msg))
        if len(self.log_data) > 200:
            self.log_data.pop(0)
        if self.log_open and self.log_text:
            self.log_text.config(state="normal")
            self.log_text.delete("1.0", "end")
            self.log_text.insert("end", "\n".join(self.log_data))
            self.log_text.see("end")
            self.log_text.config(state="disabled")

    def record_mode(self):
        t = time.time_ns() // 100 + 116444736000000000
        self.mode_history.append((t, self.chaos_var.get(), self.chaos_fixed))
        if len(self.mode_history) > 64:
            self.mode_history.pop(0)

    def target_for_mode_state(self, chaos, fixed):
        if not chaos:
            return 11
        if fixed:
            return fixed - 1
        return random.randint(0, 11)

    def target_for_mode(self):
        return self.target_for_mode_state(self.chaos_var.get(), self.chaos_fixed)

    def update_chaos_label(self):
        if self.chaos_var.get() and self.chaos_fixed:
            self.chaos_cb.config(text="%d.0" % self.chaos_fixed)
        else:
            self.chaos_cb.config(text="混乱模式")

    def on_chaos_toggle(self):
        self.update_chaos_label()
        self.record_mode()

    def apply_chaos_selection(self, version):
        self.chaos_fixed = version
        self.chaos_var.set(True)
        self.update_chaos_label()
        self.record_mode()

    def show_chaos_menu(self, event):
        menu = tk.Menu(self.root, tearoff=0)
        menu.add_command(label="混乱模式",
                         command=lambda: self.apply_chaos_selection(0))
        menu.add_separator()
        for n in range(1, 13):
            menu.add_command(label="%d.0" % n,
                             command=lambda n=n: self.apply_chaos_selection(n))
        try:
            menu.tk_popup(event.x_root, event.y_root)
        finally:
            menu.grab_release()
            menu.destroy()

    def refresh_ui(self):
        # 进程快照 + WTF 读取每 5 秒一次即可（与 C 版一致），窗口刷新仍 200ms
        now = time.time()
        if now - self._probe_time >= 5.0:
            self._probe_time = now
            self._probe_bnet = battle_net_running()
            self._probe_portal = running_portal()
        bnet = self._probe_bnet
        if bnet != self.last_bnet:
            self.last_bnet = bnet
            if bnet:
                self.bnet_var.set("战网：运行中")
                self.bnet_dot.itemconfig(self.bnet_dot_id, fill=GREEN)
                self.hint_lbl.config(text="多开/重开后若未生效，请反馈", fg=GOLD)
            else:
                self.bnet_var.set("战网：未运行")
                self.bnet_dot.itemconfig(self.bnet_dot_id, fill=GRAY)
                self.hint_lbl.config(text="⚠ 战网未运行，仅可查看登录界面", fg=ORANGE)

        if self.game_running:
            anti, portal = self._probe_portal
            no_anti = ("%s 服无需反和谐" % portal) if portal else "非国服无需反和谐"
            if self.retail_zhcn:
                if not self.chaos_var.get():
                    if anti:
                        status = "已生效 · 载入界面版本 → %d.0 · 反和谐" % (self.last_value + 1)
                    else:
                        status = "已生效 · 载入界面版本 → %d.0 · %s" % (self.last_value + 1, no_anti)
                else:
                    if anti:
                        status = "已生效 · 混乱模式 → %d.0 · 反和谐" % (self.last_value + 1)
                    else:
                        status = "已生效 · 混乱模式 → %d.0 · %s" % (self.last_value + 1, no_anti)
                color = GREEN
            elif self.retail_running:
                # 正式服但 textLocale 不是 zhCN：只做反和谐
                status = "已生效 · 反和谐（正式服）" if anti else "游戏运行中 · 无需处理"
                color = GREEN if anti else GRAY
            elif self.other_running:
                status = "游戏运行中 · 该客户端尚未适配"
                color = GRAY
            else:
                status = "已生效 · 反和谐（无限服）" if anti else "游戏运行中 · %s（无限服）" % no_anti
                color = GREEN if anti else GRAY
        else:
            status, color = "等待游戏启动…", GRAY
        if status != self.last_status:
            self.last_status = status
            self.status_var.set(status)
        if color != self.last_status_color:
            self.last_status_color = color
            self.status_dot.itemconfig(self.status_dot_id, fill=color)
        self.root.after(200, self.refresh_ui)

    def tick(self):
        all_pids = set(find_processes(WOW_EXE_NAMES))
        pids = set()
        other_running = False
        for pid in all_pids:
            # 路径/WTF 只读一次：之后只监视有没有新的客户端启动
            if pid not in self.client_cache:
                path = get_process_path(pid)
                kind = client_kind(path) if path else "retail"
                self.client_cache[pid] = kind
                if kind == "retail" and pid not in self.locale_cache:
                    self.locale_cache[pid] = read_wtf_value(path, "SET textLocale") if path else None
            kind = self.client_cache[pid]
            if kind != "retail":
                if kind not in ("forever", None):
                    other_running = True
                continue
            pids.add(pid)
        self.other_running = other_running
        self.game_running = bool(all_pids)
        self.retail_running = bool(pids)
        self.retail_zhcn = False
        for pid in pids:
            tl = self.locale_cache.get(pid)
            if tl and tl.upper() == "ZHCN":
                self.retail_zhcn = True
                break
        new_pids = pids - self.last_pids
        for pid in new_pids:
            self.append_log("检测到游戏进程 (pid %d)" % pid)
        if pids:
            for pid in pids:
                st = get_proc_start_time(pid)
                if pid in self.proc_start and self.proc_start[pid] != st:
                    self.patched_pids.discard(pid)
                    self.targets.pop(pid, None)
                    self.patch_deadline.pop(pid, None)
                    self.scan_deadline.pop(pid, None)
                    self.client_cache.pop(pid, None)
                    self.locale_cache.pop(pid, None)
                    self.patch_expired.discard(pid)
                self.proc_start[pid] = st
            now = time.time()
            self.pending_targets = {p: (t, ts) for p, (t, ts) in self.pending_targets.items() if now - ts < 60}
            for pid in pids:
                if pid in self.patch_expired:
                    continue
                if pid not in self.targets:
                    age = proc_age(pid)
                    if age is not None and age >= PATCH_ACTIVE_SEC:
                        # 重启 patcher 时已在运行的客户端：窗口已过，不再扫描/写入
                        self.patch_expired.add(pid)
                        continue
                    if pid in self.pending_targets:
                        self.targets[pid] = self.pending_targets.pop(pid)[0]
                    else:
                        st = self.proc_start.get(pid, 0)
                        target = None
                        for t, ch, fx in reversed(self.mode_history):
                            if t <= st:
                                target = self.target_for_mode_state(ch, fx)
                                break
                        if target is None:
                            target = self.target_for_mode()
                        self.targets[pid] = target
            self.targets = {p: t for p, t in self.targets.items() if p in pids}
            now = time.time()
            for pid in pids:
                # 与 C 版一致：窗口从进程启动时刻算，不是从 patcher 发现它算
                age = proc_age(pid) or 0.0
                remain = max(0.0, PATCH_ACTIVE_SEC - age)
                if pid not in self.patch_deadline:
                    self.patch_deadline[pid] = now + min(15.0, remain)
                if pid not in self.scan_deadline:
                    self.scan_deadline[pid] = now + remain
            # 命中过：patch_deadline 后不再扫；从未命中：最多扫 2 分钟就放弃，
            # 避免每个 tick（0.4s）都对整个进程做一次全量私有内存扫描。
            need = any(now < self.scan_deadline.get(pid, 0) and
                       (pid not in self.patched_pids or now < self.patch_deadline.get(pid, 0))
                       for pid in pids)
            if need:
                res = patch_all(self.targets)
                if res:
                    for pid, cnt, val in res:
                        if cnt:
                            self.append_log("pid %d: 已修改 %d 处 → 值 %d" % (pid, cnt, val))
                            self.patched_pids.add(pid)
                    self.last_value = res[-1][2]
                    jackpot = 0
                    for pid, cnt, val in res:
                        if val == 6:
                            jackpot = 1
                        elif val == 2:
                            jackpot = 2
                        elif val == 1:
                            jackpot = 3
                    if jackpot == 1:
                        self.append_log("你中奖了！扎昆守护着你！")
                    elif jackpot == 2:
                        self.append_log("龙飞走了，堡垒化了…")
                    elif jackpot == 3:
                        self.append_log("光源远征了…")
            self.last_pids = pids
        else:
            if self.last_pids:
                self.append_log("游戏进程已退出")
            self.last_pids = set()
            self.targets = {}
            self.patched_pids = set()
            self.patch_deadline = {}
            self.scan_deadline = {}
            self.proc_start = {}
            self.client_cache = {}
            self.locale_cache = {}
            self.patch_expired = set()

    def _start_pin(self, pid):
        def run():
            uncensor_pin(pid, lambda m: self.root.after(0, self.append_log, m))
        threading.Thread(target=run, daemon=True).start()

    def _uncensor_watch(self):
        seen = set()
        while True:
            try:
                for pid in _enum_new_wow(seen):
                    self._start_pin(pid)
            except Exception:
                pass
            time.sleep(0.1)  # 与 C 版一致：100ms 轮询，Wow 启动 ~759ms 就要注册

    def patcher_loop(self):
        # 只做轮询：C 版已去掉 WMI（空闲也占 CPU），Python 版保持一致
        while True:
            try:
                self.tick()
                time.sleep(0.4 if self.game_running else 0.1)
            except Exception:
                time.sleep(1)

def main():
    try:
        ctypes.windll.shcore.SetProcessDpiAwareness(2)
    except Exception:
        try:
            ctypes.windll.user32.SetProcessDPIAware()
        except Exception:
            pass
    root = tk.Tk()
    App(root)
    root.mainloop()

if __name__ == "__main__":
    main()
