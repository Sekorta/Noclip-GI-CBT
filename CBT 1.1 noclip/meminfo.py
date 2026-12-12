#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Dump memory around the cached position mirrors and annotate pointers."""
import ctypes
import ctypes.wintypes as wt
import json
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import noclip as N

k32 = ctypes.WinDLL("kernel32", use_last_error=True)
psapi = ctypes.WinDLL("psapi", use_last_error=True)

HERE = os.path.dirname(os.path.abspath(__file__))


def modules(proc):
    hMods = (ctypes.c_void_p * 1024)()
    needed = wt.DWORD()
    psapi.EnumProcessModules(proc.h, hMods, ctypes.sizeof(hMods), ctypes.byref(needed))
    n = needed.value // ctypes.sizeof(ctypes.c_void_p)
    out = []
    for i in range(n):
        base = hMods[i]
        if not base:
            continue
        buf = ctypes.create_unicode_buffer(260)
        psapi.GetModuleBaseNameW(proc.h, ctypes.c_void_p(base), buf, 260)
        mi = (ctypes.c_ulong * 64)()
        psapi.GetModuleInformation(proc.h, ctypes.c_void_p(base), ctypes.byref(mi), ctypes.sizeof(mi))
        out.append((base, mi[2], buf.value))  # base, size, name
    return out


def which_module(mods, addr):
    for base, size, name in mods:
        if base <= addr < base + size:
            return f"{name}+0x{addr - base:X}"
    return None


def annotate_qword(proc, mods, v):
    if v < 0x10000 or v > 0x7FFFFFFEFFFF:
        return ""
    s = which_module(mods, v)
    if s:
        return f"  -> {s}"
    d = proc.read(v, 16)
    if d:
        return "  -> heap:" + " ".join(f"{b:02X}" for b in d[:16])
    return ""


def main(argv):
    pid = N.find_pid()
    if not pid:
        print("no client (looked for YuanShen.exe / GS.exe / Genshin.exe)")
        return 1
    proc = N.Proc(pid)
    mods = modules(proc)
    print("modules:", ", ".join(f"{n}@0x{b:X}" for b, s, n in mods[:6]))
    try:
        with open(os.path.join(HERE, "state.json"), "r", encoding="utf-8") as f:
            cache = json.load(f)
        addrs = [a for a in cache.get("addrs", []) if cache.get("pid") == pid]
    except Exception:
        addrs = []

    lo = argv[1] if len(argv) > 1 else None
    if lo:
        addrs = [int(lo, 0)]
    before = int(argv[2], 0) if len(argv) > 2 else 0x40
    length = int(argv[3], 0) if len(argv) > 3 else 0x100

    for a in addrs:
        print(f"\n===== 0x{a:X} =====")
        start = a - before
        data = proc.read(start, length)
        if not data:
            print("  read failed")
            continue
        for i in range(0, len(data), 16):
            ch = data[i:i + 16]
            hexs = " ".join(f"{b:02X}" for b in ch)
            fv = " ".join(
                f"{struct.unpack_from('<f', ch, j)[0]:9.3f}".rstrip()
                for j in range(0, 16, 4)
            )
            print(f"0x{start + i:012X}  {hexs:<48} | {fv}")
        # pointer scan in this window, 8-byte aligned
        print("  -- qword pointers --")
        for i in range(0, len(data) - 7, 8):
            v = struct.unpack_from("<Q", data, i)[0]
            ann = annotate_qword(proc, mods, v)
            if ann:
                print(f"    0x{start + i:X}: 0x{v:X}{ann}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
