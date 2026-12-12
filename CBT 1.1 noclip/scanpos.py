#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Find live position structs: [int entity_id][float x][float y][float z].

Usage:
    python scanpos.py X Y Z [--tol 2.0] [--y-tol 5.0] [--eid 16783776] [--all]
"""
import os
import struct
import sys
import time

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import noclip as N


def scan(proc, target, tol=2.0, y_tol=5.0, writable_only=True):
    tx, ty, tz = target
    hits = []
    t0 = time.time()
    total = 0
    for base, size, state, prot in proc.regions():
        if state != 0x1000 or size > (512 << 20) or size < 32:
            continue
        if not N.is_readable(prot):
            continue
        if writable_only and not N.is_writable(prot):
            continue
        off = 0
        step = 16 << 20
        while off < size:
            n = min(step, size - off)
            data = proc.read(base + off, n)
            if not data or len(data) < 16:
                off += step
                continue
            total += len(data)
            a = np.frombuffer(data, dtype="<f4")
            idx = np.nonzero((a >= tx - tol) & (a <= tx + tol))[0]
            for i in idx:
                if i + 2 >= len(a) or i == 0:
                    continue
                y, z = float(a[i + 1]), float(a[i + 2])
                if not (ty - y_tol <= y <= ty + y_tol):
                    continue
                if not (tz - tol <= z <= tz + tol):
                    continue
                hits.append((int(base + off + i * 4), float(a[i]), y, z))
            off += step
    print(f" scanned {total/2**20:.0f} MB in {time.time()-t0:.1f}s")
    return hits


def main(argv):
    if len(argv) < 4:
        print(__doc__)
        return 1
    target = tuple(float(v) for v in argv[1:4])
    tol, y_tol, eid, show_all = 2.0, 5.0, None, False
    rest = argv[4:]
    for i, v in enumerate(rest):
        nxt = rest[i + 1] if i + 1 < len(rest) else None
        if v == "--tol" and nxt:
            tol = float(nxt)
        elif v == "--y-tol" and nxt:
            y_tol = float(nxt)
        elif v == "--eid" and nxt:
            eid = int(nxt)
        elif v == "--all":
            show_all = True

    pid = N.find_pid()
    if not pid:
        print("no client (looked for YuanShen.exe / GS.exe / Genshin.exe)")
        return 1
    proc = N.Proc(pid)
    hits = scan(proc, target, tol, y_tol)
    print(f"raw hits: {len(hits)}")

    rows = []
    for addr, x, y, z in hits:
        d = proc.read(addr - 4, 4)
        val = struct.unpack("<i", d)[0] if d and len(d) == 4 else 0
        if eid is not None and val != eid:
            continue
        rows.append((addr, val, x, y, z))

    print(f"with eid filter ({eid}): {len(rows)}")
    for addr, val, x, y, z in rows[:400]:
        tag = "eid" if eid is not None and val == eid else f"int={val}"
        print(f"  0x{addr:X}  {tag:<10} x={x:.4f} y={y:.4f} z={z:.4f}")
    if show_all:
        print("--- all raw (first 200) ---")
        for addr, x, y, z in hits[:200]:
            print(f"  0x{addr:X}  x={x:.4f} y={y:.4f} z={z:.4f}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
