#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Find Unity-style Transform layouts: [quat 4 floats][pos 3 floats][scale 1 float].

Scans all readable memory for a float triplet close to the target and checks
that the 16 bytes before look like a unit quaternion and the next float is a
plausible scale.

Usage:
    python scanxf.py X Y Z [--tol 0.5]
"""
import os
import struct
import sys
import time

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import noclip as N


def main(argv):
    if len(argv) < 4:
        print(__doc__)
        return 1
    tx, ty, tz = (float(v) for v in argv[1:4])
    tol = 0.6
    rest = argv[4:]
    for i, v in enumerate(rest):
        if v == "--tol" and i + 1 < len(rest):
            tol = float(rest[i + 1])

    pid = N.find_pid()
    proc = N.Proc(pid)
    t0 = time.time()
    total = 0
    rows = []
    for base, size, state, prot in proc.regions():
        if state != 0x1000 or size > (512 << 20) or size < 64:
            continue
        if not N.is_readable(prot):
            continue
        off = 0
        step = 16 << 20
        while off < size:
            data = proc.read(base + off, min(step, size - off))
            if not data or len(data) < 64:
                off += step
                continue
            total += len(data)
            a = np.frombuffer(data, dtype="<f4")
            idx = np.nonzero((a >= tx - tol) & (a <= tx + tol))[0]
            for i in idx:
                i = int(i)
                if i < 4 or i + 3 >= len(a):
                    continue
                y, z, sc = float(a[i + 1]), float(a[i + 2]), float(a[i + 3])
                if abs(y - ty) > tol or abs(z - tz) > tol:
                    continue
                q = a[i - 4:i]
                qn = float((q.astype(np.float64) ** 2).sum())
                if not (0.85 < qn < 1.15):
                    continue
                if not (0.01 < abs(sc) < 1000):
                    continue
                rows.append((int(base + off + i * 4), [float(v) for v in q],
                             float(a[i]), y, z, sc))
            off += step
    print(f" scanned {total/2**20:.0f} MB in {time.time()-t0:.1f}s")
    print(f"transform-like hits: {len(rows)}")
    for addr, q, x, y, z, sc in rows[:80]:
        print(f"  0x{addr:X} pos=({x:.3f},{y:.3f},{z:.3f}) sc={sc:.3f} "
              f"q=({q[0]:.3f},{q[1]:.3f},{q[2]:.3f},{q[3]:.3f})")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
