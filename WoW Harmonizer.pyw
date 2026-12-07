# -*- coding: utf-8 -*-
"""WoW Harmonizer - Python/tkinter reference implementation.

Uses the CN client's censored ("archive") models on any client by forcing the
overrideArchive default to 1 during the startup registration window.
Read/write only during the first 2 minutes after the game starts.
"""

import ctypes
import ctypes.wintypes as wt
import threading
import time
import subprocess
import os
import string
import struct
import tkinter as tk
from tkinter import messagebox
import pystray
from PIL import Image, ImageDraw

k32 = ctypes.windll.kernel32
k32.OpenProcess.argtypes = [wt.DWORD, wt.BOOL, wt.DWORD]
k32.OpenProcess.restype = wt.HANDLE
k32.CloseHandle.argtypes = [wt.HANDLE]
k32.CloseHandle.restype = wt.BOOL
k32.CreateToolhelp32Snapshot.argtypes = [wt.DWORD, wt.DWORD]
k32.CreateToolhelp32Snapshot.restype = wt.HANDLE
k32.ReadProcessMemory.argtypes = [wt.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
k32.ReadProcessMemory.restype = wt.BOOL
k32.WriteProcessMemory.argtypes = [wt.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
k32.WriteProcessMemory.restype = wt.BOOL
k32.Process32FirstW.argtypes = [wt.HANDLE, ctypes.c_void_p]
k32.Process32NextW.argtypes = [wt.HANDLE, ctypes.c_void_p]
k32.QueryFullProcessImageNameW.argtypes = [wt.HANDLE, wt.DWORD, ctypes.c_wchar_p, ctypes.POINTER(wt.DWORD)]
k32.QueryFullProcessImageNameW.restype = wt.BOOL
k32.K32EnumProcesses.argtypes = [ctypes.POINTER(wt.DWORD), wt.DWORD, ctypes.POINTER(wt.DWORD)]
k32.K32EnumProcesses.restype = wt.BOOL

class FILETIME(ctypes.Structure):
    _fields_ = [("dwLowDateTime", wt.DWORD), ("dwHighDateTime", wt.DWORD)]

k32.GetProcessTimes.argtypes = [wt.HANDLE, ctypes.POINTER(FILETIME), ctypes.POINTER(FILETIME), ctypes.POINTER(FILETIME), ctypes.POINTER(FILETIME)]
k32.GetProcessTimes.restype = wt.BOOL

PROCESS_QUERY_INFORMATION = 0x0400
PROCESS_QUERY_LIMITED_INFORMATION = 0x1000
PROCESS_VM_READ = 0x0010
PROCESS_VM_WRITE = 0x0020
PROCESS_VM_OPERATION = 0x0008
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
APP_VER = "v1.0.0"
APP_AUTHOR = "Adavak"
KEY_SEQ = ("up", "up", "down", "down", "left", "right", "left", "right", "b", "a")
WORD_WANT = "whosyourdaddy"

class PROCESSENTRY32(ctypes.Structure):
    _fields_ = [("dwSize", wt.DWORD), ("cntUsage", wt.DWORD), ("th32ProcessID", wt.DWORD),
                ("th32DefaultHeapID", ctypes.c_void_p), ("th32ModuleID", wt.DWORD),
                ("cntThreads", wt.DWORD), ("th32ParentProcessID", wt.DWORD),
                ("pcPriClassBase", ctypes.c_long), ("dwFlags", wt.DWORD),
                ("szExeFile", ctypes.c_wchar * 260)]

class MODULEENTRY32W(ctypes.Structure):
    _fields_ = [("dwSize", wt.DWORD), ("th32ModuleID", wt.DWORD),
                ("th32ProcessID", wt.DWORD), ("GlblcntUsage", wt.DWORD),
                ("ProccntUsage", wt.DWORD), ("modBaseAddr", ctypes.c_void_p),
                ("modBaseSize", wt.DWORD), ("hModule", wt.HMODULE),
                ("szModule", wt.WCHAR * 256), ("szExePath", wt.WCHAR * 260)]

k32.Module32FirstW.argtypes = [wt.HANDLE, ctypes.c_void_p]
k32.Module32NextW.argtypes = [wt.HANDLE, ctypes.c_void_p]


def find_processes(names):
    pids = []
    snap = k32.CreateToolhelp32Snapshot(0x00000002, 0)
    if not snap or snap == ctypes.c_void_p(-1).value:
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


def _find_running_path(kind):
    for pid in find_processes(WOW_EXE_NAMES):
        p = get_process_path(pid)
        if p and client_kind(p) == kind and os.path.isfile(p):
            return p
    return None


def detect_wow_path(no_fallback=False):
    p = _find_running_path("retail")
    if p:
        return p
    p = _scan_installed_keys("_retail_")
    if p:
        return p
    if not no_fallback:
        f = detect_wow_path_forever(True)
        if f:
            return _scan_siblings(f, "_retail_")
    return None


def detect_wow_path_forever(no_fallback=False):
    p = _find_running_path("forever")
    if p:
        return p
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


def proc_age(pid):
    ct = get_proc_start_time(pid)
    if not ct:
        return None
    return time.time() - (ct / 1e7 - 11644473600.0)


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


def wpm(h, addr, data):
    n = ctypes.c_size_t(0)
    return bool(k32.WriteProcessMemory(h, ctypes.c_void_p(addr), data, len(data), ctypes.byref(n))) and n.value == len(data)

# ---- Client kinds and offsets -------------------------------------------------

CLIENT_DIRS = (
    ("_forever_", "forever"),
    ("_classic_era", "classic_era"),
    ("_anniversary_", "anniversary"),
    ("_classic_", "classic"),
    ("_retail_", "retail"),
)


def client_kind(path):
    # Install directories may differ in case (_Retail_ etc.); match case-insensitively.
    low = path.lower()
    for needle, kind in CLIENT_DIRS:
        if needle.lower() in low:
            return kind
    return None


DEFAULT_OFFSETS = {
    "retail":  {"uncensor_rva": 0, "svc_rva": 0, "region_rva": 0, "sig_rva": 0, "svc_value_off": 0},
    "forever": {"uncensor_rva": 0, "svc_rva": 0, "region_rva": 0, "sig_rva": 0, "svc_value_off": 0},
    "classic_era":   {"uncensor_rva": 0, "svc_rva": 0, "region_rva": 0, "sig_rva": 0, "svc_value_off": 0},
    "anniversary":   {"uncensor_rva": 0, "svc_rva": 0, "region_rva": 0, "sig_rva": 0, "svc_value_off": 0},
    "classic":       {"uncensor_rva": 0, "svc_rva": 0, "region_rva": 0, "sig_rva": 0, "svc_value_off": 0},
}


def offsets_ready(off):
    return bool(off and off.get("uncensor_rva") and off.get("svc_rva")
                and off.get("sig_rva") and off.get("svc_value_off"))


def load_offsets():
    import configparser
    offs = {k: dict(v) for k, v in DEFAULT_OFFSETS.items()}
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "WoW Harmonizer.ini")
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
            if v >= 0x80000000:
                continue
            # svc_value_off is an object offset and may be small; RVA 1..0xFFFF is a typo.
            if key != "svc_value_off" and v != 0 and v < 0x10000:
                continue
            offs[sec][key] = v
    return offs


OFFSETS = load_offsets()
# Patch window: 2 minutes after process start; afterwards the tool lets go.
PATCH_ACTIVE_SEC = 120.0
WOW_EXE_NAMES = ("wow.exe", "wow", "wowclassic.exe", "wowclassic")
CLIENT_META = {
    "retail":        {"label": "Retail"},
    "forever":       {"label": "Forever"},
    "classic":       {"label": "Classic"},
    "anniversary":   {"label": "Anniversary"},
    "classic_era":   {"label": "Classic Era / SoD"},
}
CLIENT_ALWAYS = ("retail", "forever")

# ---- Harmonizer ---------------------------------------------------------------

# Find a standalone NUL-terminated literal of `want` near `near_ptr`.
# The game interns the "0"/"1" strings in one pool (~0x88 apart in practice).
def find_literal(h, near_ptr, want):
    if not near_ptr:
        return 0
    start = near_ptr - 0x2000 if near_ptr > 0x2000 else 0x10000
    raw = rpm(h, start, 0x4000)
    if not raw or len(raw) < 16:
        return 0
    want = want.encode()
    best, best_dist = 0, None
    for i in range(0, len(raw) - 15):
        if raw[i:i + 1] != want:
            continue
        if raw[i + 1:i + 16] != b"\x00" * 15:
            continue
        if i > 0 and raw[i - 1] != 0:
            continue
        addr = start + i
        dist = abs(addr - near_ptr)
        if best_dist is None or dist < best_dist:
            best, best_dist = addr, dist
    return best


# Make the service object report 1 consistently: string slots point to a shared
# "1" literal (contents untouched), +0x10 is the float view, +0x14/+0x18 are
# integers, and the three fields at +voff are float/int/int. The +0x88 name is
# checked first so a transient non-zero pointer early in startup is ignored.
def svc_normalize(h, base, off):
    svc_rva = off.get("svc_rva") or 0
    if not svc_rva:
        return
    sp = rpm(h, base + svc_rva, 8)
    if not sp or len(sp) != 8:
        return
    svc = struct.unpack("<Q", sp)[0]
    if not svc:
        return
    name = rpm(h, svc + 0x88, 16)
    if not name or name[:15] != b"overrideArchive":
        return
    one = 0
    anchor = 0
    slots = (0x08, 0x50, 0x118, 0x160)
    for slot in slots:
        q = rpm(h, svc + slot, 8)
        if not q or len(q) != 8:
            continue
        p = struct.unpack("<Q", q)[0]
        if not p:
            continue
        b = rpm(h, p, 1)
        if b == b"1":
            one = p
        elif b == b"0" and not anchor:
            anchor = p
    if not one:
        one = find_literal(h, anchor, "1")
    if one:
        oq = struct.pack("<Q", one)
        for slot in slots:
            wpm(h, svc + slot, oq)
    voff = off.get("svc_value_off") or 0x120
    wpm(h, svc + 0x10, struct.pack("<f", 1.0))
    wpm(h, svc + 0x14, b"\x01\x00\x00\x00")
    wpm(h, svc + 0x18, b"\x01\x00\x00\x00")
    wpm(h, svc + voff, struct.pack("<f", 1.0))
    wpm(h, svc + voff + 4, b"\x01\x00\x00\x00")
    wpm(h, svc + voff + 8, b"\x01\x00\x00\x00")


def harmonize_pin(pid, log, state):
    age = proc_age(pid)
    if age is not None and age >= PATCH_ACTIVE_SEC:
        state("window")
        log("pid %d: started %.0f s ago, patch window already passed" % (pid, age))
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
        state("unsupported")
        log("pid %d: no offsets for this client; add the five keys to the ini" % pid)
        k32.CloseHandle(h)
        return
    rva = off["uncensor_rva"]
    sig_rva = off["sig_rva"]
    # .text is encrypted early in startup (~190 ms); poll until it decrypts,
    # then verify the registration signature (sete bl, 0F 94 C3).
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
        state("unsupported")
        log("pid %d: unsupported client version, skipped" % pid)
        k32.CloseHandle(h)
        return
    state("active")
    n = 0
    try:
        one = ctypes.c_ubyte(1)
        bw = ctypes.c_size_t(0)
        addr = ctypes.c_void_p(base + rva)
        pin_end = time.time() + (PATCH_ACTIVE_SEC - (age or 0))
        fails = 0
        next_norm = 0.0
        # Single-thread blind write of the default byte until the process is
        # 2 minutes old (initial registration and the login re-register both
        # happen inside that window). Normalize the service object every 5 ms.
        while time.time() < pin_end:
            if not k32.WriteProcessMemory(h, addr, ctypes.byref(one), 1, ctypes.byref(bw)):
                fails += 1
                if fails > 64:
                    break
            else:
                fails = 0
            n += 1
            now = time.time()
            if now >= next_norm:
                next_norm = now + 0.005
                svc_normalize(h, base, off)
            if (n & 0xFFF) == 0 and not k32.WaitForSingleObject(h, 0):
                break
    finally:
        k32.CloseHandle(h)
    log("Harmonized: overrideArchive default pinned (pid %d, %d writes, rva 0x%X)" % (pid, n, rva))


def find_battlenet_path():
    for pid in find_processes(BATTLE_NET_NAMES):
        p = get_process_path(pid)
        if p and os.path.isfile(p):
            return p
    for p in ("C:/Program Files (x86)/Battle.net/Battle.net.exe", "C:/Program Files/Battle.net/Battle.net.exe"):
        if os.path.isfile(p):
            return p
    return None


def _enum_new_wow(seen):
    # Lightweight new-process detection: only first-seen pids pay for a path lookup.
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

# ---- UI ---------------------------------------------------------------------

STATE_TEXT = {
    "saved": "offsets saved, restart the game",
    "unsupported": "unsupported client version",
    "window": "patch window already passed",
}


class App:
    def __init__(self, root):
        self.root = root
        root.title("WoW Harmonizer   " + APP_VER + "   Author: " + APP_AUTHOR)
        root.resizable(False, False)
        root.tk.call("tk", "scaling", root.winfo_fpixels("1i") / 72.0)
        root.configure(bg=BG)

        self.launch_target = "retail"
        self.kind_state = {}
        self.log_open = False
        self.log_data = []
        self.key_buf = []
        self.word_buf = []
        self._probe_time = 0.0
        self._probe_bnet = False
        self._probe_kinds = []
        self.last_bnet = None
        self.last_status = None
        self.last_status_color = None

        root.geometry("714x360")

        tk.Label(root, text="Start the game through Battle.net or the button below", font=(FONT, -18),
                 bg=BG, fg=MUTED).place(relx=0.5, y=21, anchor="n", width=720, height=30)

        self.bnet_dot = tk.Canvas(root, width=18, height=18, bg=BG, highlightthickness=0)
        self.bnet_dot.place(x=30, y=75)
        self.bnet_dot_id = self.bnet_dot.create_oval(2, 2, 17, 17, fill=GRAY, outline="")
        self.bnet_var = tk.StringVar(value="Battle.net: checking…")
        tk.Label(root, textvariable=self.bnet_var, font=(FONT, -21),
                 bg=BG, fg=TEXT, anchor="w").place(x=60, y=69, width=300, height=30)

        self.start_btn = tk.Button(root, text="▶  Launch Game (Retail)",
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
        self.status_var = tk.StringVar(value="Waiting for the game…")
        tk.Label(root, textvariable=self.status_var, font=(FONT, -21),
                 bg=BG, fg=TEXT, anchor="w").place(x=60, y=201, width=600, height=30)

        self.hint_lbl = tk.Label(root, text="", font=(FONT, -21), bg=BG, fg=GOLD, anchor="w")
        self.hint_lbl.place(x=30, y=296, width=650, height=26)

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

        threading.Thread(target=self._harmonize_watch, daemon=True).start()
        self.root.after(200, self.refresh_ui)

    def _make_tray_icon(self):
        try:
            img = Image.open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "WoWHarmonizer.ico")).convert("RGBA")
        except Exception:
            # Simple sack fallback when the .ico file is missing.
            img = Image.new("RGBA", (64, 64), (0, 0, 0, 0))
            d = ImageDraw.Draw(img)
            d.ellipse([8, 17, 56, 57], fill=(198, 157, 96, 255), outline=(74, 54, 30, 255), width=3)
            d.rectangle([24, 7, 40, 23], fill=(198, 157, 96, 255), outline=(74, 54, 30, 255), width=3)
            d.rounded_rectangle([20, 13, 44, 22], radius=4, fill=(146, 108, 62, 255), outline=(74, 54, 30, 255), width=2)
        return pystray.Icon(
            "wow_harmonizer", img, "WoW Harmonizer   " + APP_VER + "   Author: " + APP_AUTHOR,
            pystray.Menu(
                pystray.MenuItem("Show window", self.show_window, default=True),
                pystray.MenuItem("Exit", self.quit_app),
            ))

    def hide_to_tray(self):
        self.root.withdraw()
        self.tray_icon.visible = True
        self.tray_icon.notify("WoW Harmonizer is still running\nRight-click the tray icon to exit")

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

    def _launch_via_bnet(self, path, product, label, missing):
        # Battle.net --exec carries the login session; fall back to the exe.
        if not path or not os.path.isfile(path):
            messagebox.showwarning("Error", missing)
            return
        try:
            bn = find_battlenet_path()
            if bn:
                subprocess.Popen([bn, "--exec=launch %s" % product])
                self.append_log("Launched %s through Battle.net" % label)
            else:
                subprocess.Popen([path], cwd=os.path.dirname(path))
                self.append_log("Launched %s: %s" % (label, path))
        except Exception as e:
            messagebox.showerror("Error", "Launch failed: " + str(e))

    def launch_game(self):
        self._launch_via_bnet(
            detect_wow_path(), "WoW", "Retail",
            "Could not find the game. Start it once first.\n(No running game process and no install entry in the registry.)")

    def launch_game_forever(self):
        self._launch_via_bnet(detect_wow_path_forever(), "WoWF", "Forever",
                              "Could not find Forever. Start it once first.")

    def show_launch_menu(self, event):
        m = tk.Menu(self.root, tearoff=0)
        for kind, meta in CLIENT_META.items():
            # Always show adapted clients; others only once their offsets are in the ini.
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
        # The classic family shares WoWC; it only switches the family and does
        # not start a concrete version, so the user must use the Battle.net app.
        classic = target in ("classic", "anniversary", "classic_era")
        label = "▶  Launch Game (%s)" % meta["label"]
        if classic:
            label = "▶  Launch Game (%s · Battle.net only)" % meta["label"]
            self.append_log("Please launch from Battle.net (select the version there)")
        self.start_btn.config(text=label)

    def launch_selected(self):
        if self.launch_target == "retail":
            self.launch_game()
        elif self.launch_target == "forever":
            self.launch_game_forever()
        else:
            self.launch_client()

    def launch_client(self):
        self.append_log("Please launch from Battle.net (select the version there)")
        messagebox.showinfo("Notice", "Please launch from Battle.net.\n\nSelect the version in the Battle.net app, then click Play there.")

    @staticmethod
    def _feed_key(buf, ch, target):
        buf.append(ch)
        if len(buf) > len(target):
            buf.pop(0)
        if tuple(buf) != tuple(target[:len(buf)]):
            buf.clear()
        if tuple(buf) == tuple(target):
            buf.clear()
            return True
        return False

    def on_key(self, k):
        if self.log_open:
            return
        k = k.lower()
        if k in ("up", "down", "left", "right"):
            if self._feed_key(self.key_buf, k, KEY_SEQ):
                self.word_buf = []
                self.open_log_mode()
            self.word_buf = []
            return
        if k in ("a", "b"):
            if self._feed_key(self.key_buf, k, KEY_SEQ):
                self.word_buf = []
                self.open_log_mode()
                return
        else:
            self.key_buf = []
        if self._feed_key(self.word_buf, k, WORD_WANT):
            self.key_buf = []
            self.open_log_mode()

    def open_log_mode(self):
        self.log_open = True
        self.log_win = tk.Toplevel(self.root)
        self.log_win.title("WoW Harmonizer · Log")
        self.log_win.configure(bg=PANEL)
        self.log_win.protocol("WM_DELETE_WINDOW", self.close_log_win)
        self.log_text = tk.Text(self.log_win, width=60, height=20, bg=PANEL, fg=TEXT,
                                font=(FONT, -21), state="disabled", relief="flat", bd=0)
        self.log_text.pack(fill="both", expand=True)
        self.append_log("Cheat code accepted! Log mode enabled")

    def close_log_win(self):
        self.log_open = False
        self.log_win.destroy()
        self.log_win = None
        self.log_text = None

    def append_log(self, msg):
        ts = time.strftime("%H:%M:%S")
        self.log_data.append("[%s] %s" % (ts, msg))
        if len(self.log_data) > 200:
            self.log_data.pop(0)
        if self.log_open and self.log_text:
            # Background threads only append; the UI refresh goes to the main thread.
            if threading.current_thread() is threading.main_thread():
                self._refresh_log_text()
            else:
                self.root.after(0, self._refresh_log_text)

    def _refresh_log_text(self):
        if not (self.log_open and self.log_text):
            return
        self.log_text.config(state="normal")
        self.log_text.delete("1.0", "end")
        self.log_text.insert("end", "\n".join(self.log_data))
        self.log_text.see("end")
        self.log_text.config(state="disabled")

    def refresh_ui(self):
        # Probe Battle.net and the running clients once per second.
        now = time.time()
        if now - self._probe_time >= 1.0:
            self._probe_time = now
            self._probe_bnet = battle_net_running()
            kinds = []
            for pid in find_processes(WOW_EXE_NAMES):
                p = get_process_path(pid)
                if p:
                    k = client_kind(p)
                    if k:
                        kinds.append(k)
            self._probe_kinds = kinds

        bnet = self._probe_bnet
        if bnet != self.last_bnet:
            self.last_bnet = bnet
            if bnet:
                self.bnet_var.set("Battle.net: running")
                self.bnet_dot.itemconfig(self.bnet_dot_id, fill=GREEN)
            else:
                self.bnet_var.set("Battle.net: not running")
                self.bnet_dot.itemconfig(self.bnet_dot_id, fill=GRAY)

        if self.launch_target in ("classic", "anniversary", "classic_era"):
            hint = "Please launch from Battle.net (select the version there)"
            hint_color = GOLD
        elif bnet:
            hint = "Tip: close and relaunch the game if it did not apply"
            hint_color = GOLD
        else:
            hint = "⚠ Battle.net is not running, login screen only"
            hint_color = ORANGE
        self.hint_lbl.config(text=hint, fg=hint_color)

        kinds = self._probe_kinds
        if not kinds:
            status, color = "Waiting for the game…", GRAY
        else:
            best, kind = 0, kinds[0]
            for k in kinds:
                st = self.kind_state.get(k, 0)
                if st == "active":
                    best, kind = "active", k
                    break
                if best == 0 and st in STATE_TEXT:
                    best, kind = st, k
            label = CLIENT_META.get(kind, {}).get("label", "Client")
            if best == "active":
                status, color = "Harmonized · %s" % label, GREEN
            elif best == 0:
                status, color = "Game running · %s · waiting" % label, GRAY
            else:
                status, color = "Game running · %s · %s" % (label, STATE_TEXT[best]), GRAY

        if status != self.last_status:
            self.last_status = status
            self.status_var.set(status)
        if color != self.last_status_color:
            self.last_status_color = color
            self.status_dot.itemconfig(self.status_dot_id, fill=color)
        self.root.after(200, self.refresh_ui)

    def _set_state(self, kind, st):
        self.kind_state[kind] = st

    def _start_pin(self, pid):
        def run():
            try:
                harmonize_pin(
                    pid,
                    lambda m: self.root.after(0, self.append_log, m),
                    lambda st: self._pin_state(pid, st),
                )
            except Exception as e:
                self.root.after(0, self.append_log, "pid %d: harmonizer error: %s" % (pid, e))
        threading.Thread(target=run, daemon=True).start()

    def _pin_state(self, pid, st):
        path = get_process_path(pid)
        kind = client_kind(path) if path else None
        if kind:
            self.kind_state[kind] = st

    def _harmonize_watch(self):
        seen = set()
        while True:
            try:
                for pid in _enum_new_wow(seen):
                    self._start_pin(pid)
            except Exception:
                pass
            time.sleep(0.1)  # 100 ms: Wow registers the default at ~759 ms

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
