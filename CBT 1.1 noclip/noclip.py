#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
Genshin Impact CBT 1.0 - external "noclip" / free-fly research tool.

Read-only by default. Writes to the game process only in the `fly` command.

Usage:
    python noclip.py probe
    python noclip.py watch
    python noclip.py dump 0x1234ABCD [--before 256] [--len 512]
    python noclip.py fly [--speed 12]
"""
import ctypes
import ctypes.wintypes as wt
import json
import math
import os
import re
import struct
import sys
import time

k32 = ctypes.WinDLL("kernel32", use_last_error=True)
u32 = ctypes.WinDLL("user32", use_last_error=True)

PROCESS_VM_READ = 0x0010
PROCESS_VM_WRITE = 0x0020
PROCESS_VM_OPERATION = 0x0008
PROCESS_QUERY_INFORMATION = 0x0400
MEM_COMMIT = 0x1000
PAGE_GUARD = 0x100
PAGE_NOACCESS = 0x01
PAGE_READWRITE = 0x04

TH32CS_SNAPPROCESS = 0x00000002


class PROCESSENTRY32(ctypes.Structure):
    _fields_ = [
        ("dwSize", wt.DWORD),
        ("cntUsage", wt.DWORD),
        ("th32ProcessID", wt.DWORD),
        ("th32DefaultHeapID", ctypes.POINTER(ctypes.c_ulong)),
        ("th32ModuleID", wt.DWORD),
        ("cntThreads", wt.DWORD),
        ("th32ParentProcessID", wt.DWORD),
        ("pcPriClassBase", ctypes.c_long),
        ("dwFlags", wt.DWORD),
        ("szExeFile", ctypes.c_char * 260),
    ]


class MBI(ctypes.Structure):
    _fields_ = [
        ("BaseAddress", ctypes.c_void_p),
        ("AllocationBase", ctypes.c_void_p),
        ("AllocationProtect", wt.DWORD),
        ("PartitionId", wt.WORD),
        ("RegionSize", ctypes.c_size_t),
        ("State", wt.DWORD),
        ("Protect", wt.DWORD),
        ("Type", wt.DWORD),
    ]


def find_pid(name=None):
    """CBT 1.0 runs as GS.exe, CBT 1.1 as YuanShen.exe, later builds as Genshin.exe."""
    names = [name] if name else ["YuanShen.exe", "GS.exe", "Genshin.exe"]
    snap = k32.CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)
    if snap == ctypes.c_void_p(-1).value or snap == 0:
        return None
    entry = PROCESSENTRY32()
    entry.dwSize = ctypes.sizeof(PROCESSENTRY32)
    ok = k32.Process32First(snap, ctypes.byref(entry))
    found = None
    while ok:
        exe = entry.szExeFile.decode("mbcs", "ignore")
        if exe.lower() in [n.lower() for n in names]:
            found = entry.th32ProcessID
            break
        ok = k32.Process32Next(snap, ctypes.byref(entry))
    k32.CloseHandle(snap)
    return found


class Proc:
    def __init__(self, pid):
        self.pid = pid
        self.h = k32.OpenProcess(
            PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION | PROCESS_QUERY_INFORMATION,
            False,
            pid,
        )
        if not self.h:
            raise OSError(ctypes.get_last_error(), "OpenProcess failed - run as administrator")

    def read(self, addr, size):
        buf = ctypes.create_string_buffer(size)
        got = ctypes.c_size_t(0)
        if not k32.ReadProcessMemory(self.h, ctypes.c_void_p(addr), buf, size, ctypes.byref(got)):
            return None
        return buf.raw[: got.value]

    def write(self, addr, data):
        got = ctypes.c_size_t(0)
        return bool(
            k32.WriteProcessMemory(self.h, ctypes.c_void_p(addr), data, len(data), ctypes.byref(got))
        )

    def regions(self):
        addr = 0
        mbi = MBI()
        while addr < 0x7FFFFFFF0000:
            if not k32.VirtualQueryEx(
                self.h, ctypes.c_void_p(addr), ctypes.byref(mbi), ctypes.sizeof(MBI)
            ):
                break
            base = mbi.BaseAddress or 0
            size = mbi.RegionSize
            state = mbi.State
            prot = mbi.Protect
            yield base, size, state, prot
            if size == 0:
                break
            addr = base + size


def is_readable(prot):
    return (prot & 0xFF) not in (0, PAGE_NOACCESS) and not (prot & PAGE_GUARD)


def is_writable(prot):
    base = prot & 0xFF
    return base in (0x04, 0x08, 0x40, 0x80) and not (prot & PAGE_GUARD)


def scan_multi(proc, needles, chunk=8 << 20, max_region=256 << 20, progress=None):
    """One pass over writable committed memory, returns {needle: [addr, ...]}."""
    hits = {n: [] for n in needles}
    carry = 32
    for base, size, state, prot in proc.regions():
        if state != MEM_COMMIT or not is_writable(prot) or not (0 < size <= max_region):
            continue
        off = 0
        tail = b""
        while off < size:
            n = min(chunk, size - off)
            data = proc.read(base + off, n)
            if not data:
                break
            buf = tail + data
            shift = base + off - len(tail)
            for nd in needles:
                st = 0
                while True:
                    i = buf.find(nd, st)
                    if i < 0:
                        break
                    hits[nd].append(shift + i)
                    st = i + 1
            tail = buf[-carry:] if len(buf) > carry else buf
            off += n
            if progress:
                progress(off, size)
    return hits


def scan_bytes(proc, needle, carry=32):
    """Yield addresses where `needle` occurs in committed writable memory."""
    for addr in scan_multi(proc, [needle]).get(needle, []):
        yield addr


# ---------------------------------------------------------------- game log


def latest_avatar_state(logpath, uid=1):
    """Return (entity_ids, pos) of the current avatar parsed from gameserver.log."""
    if not os.path.exists(logpath):
        return [], None
    size = os.path.getsize(logpath)
    with open(logpath, "rb") as f:
        f.seek(max(0, size - (4 << 20)))
        data = f.read().decode("utf-8", "ignore")
    rx = re.compile(
        r"\[entity_id:(\d+),[^\]]*?pos:(-?\d+(?:\.\d+)?),(-?\d+(?:\.\d+)?),(-?\d+(?:\.\d+)?)\]\[uid:"
        + str(uid)
        + r",avatar_id:(\d+)[^\]]*\]"
    )
    ms = list(rx.finditer(data))
    if not ms:
        return [], None
    last = ms[-1]
    pos = tuple(float(last.group(i)) for i in (2, 3, 4))
    ids = []
    for m in reversed(ms[-400:]):
        eid = int(m.group(1))
        if eid not in ids:
            ids.append(eid)
        if len(ids) >= 4:
            break
    return ids, pos


# ---------------------------------------------------------------- commands


def cmd_probe(args):
    logpath = args.get("log") or default_log()
    ids, ref = latest_avatar_state(logpath)
    print(f"log        : {logpath}")
    print(f"entity ids : {ids}")
    print(f"ref pos    : {ref}")
    if not ids:
        print("!! no avatar state in log - is the player in world?")
        return 1

    pid = find_pid()
    if not pid:
        print("!! GS.exe / Genshin.exe not running")
        return 1
    print(f"pid        : {pid} (attach)")
    proc = Proc(pid)

    t0 = time.time()
    hits, ids, ref = find_structs(proc, verbose=True)
    print(f"scan time  : {time.time() - t0:.1f}s")
    print(f"\nstruct candidates: {len(hits)}")
    for addr, eid, pos in hits:
        x, y, z = pos
        print(f"  0x{addr:X}  id={eid}  pos=({x:.3f}, {y:.3f}, {z:.3f})")

    if hits:
        addr = hits[0][0]
        print(f"\n--- context around pos 0x{addr + 4:X} (first candidate) ---")
        print(dump_block(proc, addr + 4, 0x100, 0x200))
    return 0


def default_log():
    """Server log that the avatar-state parser reads.

    `GS_LOG` wins if set.  Otherwise the CB11 (Muraveynik) server log is used;
    it does not carry the `[entity_id:...][pos:...]` lines the parser wants, so
    keep GS_LOG pointing at a log that does (or pass --log).
    """
    here = os.path.dirname(os.path.abspath(__file__))
    env = os.environ.get("GS_LOG")
    if env:
        return os.path.normpath(env)
    candidates = [
        os.path.normpath(os.path.join(here, "..", "..", "cbt 1.1", "CB11_Server", "logs", "server.log")),
        os.path.normpath(os.path.join(here, "..", "..", "cb2test_live", "server", "gameserver", "log", "gameserver.log")),
    ]
    for c in candidates:
        if os.path.exists(c):
            return c
    return candidates[0]


def dump_block(proc, addr, before, length):
    start = max(0, addr - before)
    data = proc.read(start, length)
    if not data:
        return "  <read failed>"
    out = []
    for i in range(0, len(data), 16):
        chunk = data[i : i + 16]
        hexs = " ".join(f"{b:02X}" for b in chunk)
        fl = []
        for j in range(0, len(chunk) - 3, 4):
            v = struct.unpack_from("<f", chunk, j)[0]
            fl.append(f"{v:.3g}" if math.isfinite(v) else "nan")
        out.append(f"0x{start + i:012X}: {hexs:<48} | {' '.join(fl)}")
    return "\n".join(out)


def cmd_dump(args):
    pid = find_pid()
    if not pid:
        print("!! GS.exe / Genshin.exe not running")
        return 1
    proc = Proc(pid)
    addr = int(args["addr"], 0) if isinstance(args["addr"], str) else args["addr"]
    print(dump_block(proc, addr, args.get("before", 0x100), args.get("len", 0x200)))
    return 0


def cmd_watch(args):
    logpath = args.get("log") or default_log()
    pid = find_pid()
    if not pid:
        print("!! GS.exe / Genshin.exe not running")
        return 1
    proc = Proc(pid)
    while True:
        ids, ref = latest_avatar_state(logpath)
        print(f"[{time.strftime('%H:%M:%S')}] ids={ids} pos={ref}")
        time.sleep(1.0)


CACHE_PATH = os.path.join(os.path.dirname(os.path.abspath(__file__)), "state.json")


def load_cache(pid):
    try:
        with open(CACHE_PATH, "r", encoding="utf-8") as f:
            d = json.load(f)
        if d.get("pid") == pid:
            return d.get("addrs", [])
    except Exception:
        pass
    return []


def save_cache(pid, addrs):
    try:
        with open(CACHE_PATH, "w", encoding="utf-8") as f:
            json.dump({"pid": pid, "addrs": addrs, "time": time.time()}, f)
    except Exception:
        pass


def validate_addrs(proc, addrs, ids, ref, tol=400.0):
    good = []
    for a in addrs:
        d = proc.read(a, 16)
        if not d or len(d) < 16:
            continue
        eid, x, y, z = struct.unpack("<ifff", d)
        if eid not in ids:
            continue
        if not all(-20000 < v < 20000 for v in (x, y, z)):
            continue
        if ref and not (
            abs(x - ref[0]) < tol and abs(z - ref[2]) < tol and abs(y - ref[1]) < tol
        ):
            continue
        good.append((a, eid, (x, y, z)))
    return good


def find_structs(proc, tol=12.0, verbose=False):
    ids, ref = latest_avatar_state(default_log())
    if not ids or not ref:
        return [], ids, ref

    cached = load_cache(proc.pid)
    if cached:
        good = validate_addrs(proc, cached, ids, ref)
        if good:
            if verbose:
                print(f"  (cache hit, {len(good)} addr)")
            return good, ids, ref

    if verbose:
        print("  scanning memory for entity ids...")
    t0 = time.time()
    hits = scan_multi(proc, [struct.pack("<i", e) for e in ids])
    found = {}
    for eid in ids:
        pat = struct.pack("<i", eid)
        for addr in hits.get(pat, []):
            data = proc.read(addr + 4, 12)
            if not data or len(data) < 12:
                continue
            x, y, z = struct.unpack("<fff", data)
            if not all(-20000 < v < 20000 for v in (x, y, z)):
                continue
            if not (
                abs(x - ref[0]) < tol and abs(y - ref[1]) < tol and abs(z - ref[2]) < tol
            ):
                continue
            found[addr] = (addr, eid, (x, y, z))
    if verbose:
        print(f"  scan done in {time.time() - t0:.1f}s")
    res = list(found.values())
    if res:
        save_cache(proc.pid, [a for a, e, pos in res])
    return res, ids, ref



def cmd_test(args):
    pid = find_pid()
    if not pid:
        print("!! GS.exe / Genshin.exe not running")
        return 1
    proc = Proc(pid)
    hits, ids, ref = find_structs(proc)
    print(f"ids={ids} ref={ref}")
    if not hits:
        print("!! no struct found")
        return 1
    dy = args.get("dy", 5.0)
    for addr, eid, pos in hits:
        x, y, z = pos
        print(f"\n>>> 0x{addr:X} ({eid}) {pos}  -> write Y={y + dy}")
        proc.write(addr + 4, struct.pack("<fff", x, y + dy, z))
        for i in range(6):
            time.sleep(0.05)
            d = proc.read(addr + 4, 12)
            if d and len(d) == 12:
                print(f"    +{(i + 1) * 50:4d}ms -> {struct.unpack('<fff', d)}")
        # restore
        proc.write(addr + 4, struct.pack("<fff", x, y, z))
        print("    restored")
        time.sleep(0.3)
    return 0


VK = {
    "F1": 0x70, "F2": 0x71, "F3": 0x72, "F4": 0x73, "F5": 0x74,
    "F6": 0x75, "F7": 0x76, "F8": 0x77, "F9": 0x78, "F10": 0x79,
    "F11": 0x7A, "F12": 0x7B,
    "SPACE": 0x20, "CTRL": 0x11, "SHIFT": 0x10, "ALT": 0x12,
    "W": 0x57, "A": 0x41, "S": 0x53, "D": 0x44, "E": 0x45, "Q": 0x51,
    "UP": 0x26, "DOWN": 0x28, "LEFT": 0x25, "RIGHT": 0x27,
    "ESC": 0x1B, "TAB": 0x09,
}


def key_down(name):
    return bool(u32.GetAsyncKeyState(VK[name]) & 0x8000)


class KeyToggle:
    def __init__(self, name):
        self.name = name
        self.was = False

    def pressed(self):
        d = key_down(self.name)
        hit = d and not self.was
        self.was = d
        return hit


def cmd_fly(args):
    pid = find_pid()
    if not pid:
        print("!! GS.exe / Genshin.exe not running")
        return 1
    proc = Proc(pid)
    hits, ids, ref = find_structs(proc)
    if not hits:
        print("!! avatar struct not found - enter the world first")
        return 1
    addrs = [h[0] for h in hits]
    print(f"pid {pid}, entity {hits[0][1]}, pos addrs: " + ", ".join(f"0x{a + 4:X}" for a in addrs))
    print()
    print("  F8  - toggle NOCLIP (hover / fly)")
    print("  F9  - re-scan player struct")
    print("  F10 - exit tool")
    print("  SPACE / CTRL - up / down while flying, SHIFT - faster")
    print()

    vup = float(args.get("vspeed", 8.0))
    fly = False
    target_y = None
    tk_fly = KeyToggle("F8")
    tk_rescan = KeyToggle("F9")
    tk_exit = KeyToggle("F10")
    last = time.time()
    last_status = 0.0
    while True:
        now = time.time()
        dt = min(0.1, now - last)
        last = now

        if tk_exit.pressed():
            print("\nexit")
            return 0
        if tk_rescan.pressed():
            hits, ids, ref = find_structs(proc)
            if hits:
                addrs = [h[0] for h in hits]
                target_y = None
                print(f"\n[rescan] {len(addrs)} addr(s): " + ", ".join(f"0x{a + 4:X}" for a in addrs))
        if tk_fly.pressed():
            fly = not fly
            target_y = None
            print(f"\n[state] NOCLIP {'ON' if fly else 'OFF'}")

        if fly:
            d = proc.read(addrs[0] + 4, 12)
            if not d or len(d) != 12:
                time.sleep(0.01)
                continue
            x, y, z = struct.unpack("<fff", d)
            if target_y is None:
                target_y = y
            spd = vup * (3.0 if key_down("SHIFT") else 1.0)
            if key_down("SPACE"):
                target_y += spd * dt
            if key_down("CTRL"):
                target_y -= spd * dt
            # sanity: never move further than 4 m per tick from the game value
            if target_y > y + 30:
                target_y = y + 30
            if target_y < y - 30:
                target_y = y - 30
            pack = struct.pack("<fff", x, target_y, z)
            for a in addrs:
                proc.write(a + 4, pack)
            if now - last_status > 0.25:
                last_status = now
                print(f"\r[fly] pos=({x:.1f}, {y:.1f}, {z:.1f}) targetY={target_y:.1f}   ", end="")

        time.sleep(0.002)


COMMANDS = {"probe": cmd_probe, "dump": cmd_dump, "watch": cmd_watch, "test": cmd_test, "fly": cmd_fly}


def parse_args(argv):
    if len(argv) < 2 or argv[1] in ("-h", "--help", "help"):
        print(__doc__)
        return None
    cmd = argv[1]
    args = {}
    i = 2
    while i < len(argv):
        a = argv[i]
        if a.startswith("--"):
            key = a[2:]
            val = argv[i + 1] if i + 1 < len(argv) and not argv[i + 1].startswith("--") else True
            if isinstance(val, str):
                if key in ("before", "len", "speed"):
                    try:
                        val = int(val, 0)
                    except ValueError:
                        pass
                if key in ("dy",):
                    try:
                        val = float(val)
                    except ValueError:
                        pass
                i += 2
            else:
                i += 1
            args[key] = val
        else:
            args.setdefault("addr", a)
            i += 1
    return cmd, args


def main(argv):
    parsed = parse_args(argv)
    if not parsed:
        return 0
    cmd, args = parsed
    fn = COMMANDS.get(cmd)
    if not fn:
        print(f"unknown command: {cmd}")
        return 2
    try:
        return fn(args) or 0
    except KeyboardInterrupt:
        return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
