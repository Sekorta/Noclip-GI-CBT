#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
Emergency "get me out of here" helper for Genshin CBT 1.0.

Uses the in-game GM console (grave/backtick key) which forwards commands to
the gameserver. Each command is typed into the console, so the game window
must stay focused while this runs (it takes ~1 second).

Commands:
    python rescue.py pos              print current in-memory position
    python rescue.py save             remember current position as the safe point
    python rescue.py back [--wudi]    teleport to the saved point (and enable god mode)
    python rescue.py tp X Y Z         teleport to absolute coordinates
    python rescue.py up N             teleport N meters up (rescue from geometry)
    python rescue.py wudi             toggle immortality on
    python rescue.py cmd "raw text"   send an arbitrary console command

The safe point is stored in rescue.json next to this file.
"""
import ctypes
import ctypes.wintypes as wt
import json
import os
import struct
import sys
import time

import noclip as N

HERE = os.path.dirname(os.path.abspath(__file__))
RESCUE_PATH = os.path.join(HERE, "rescue.json")

u32 = ctypes.WinDLL("user32", use_last_error=True)
k32 = ctypes.WinDLL("kernel32", use_last_error=True)

u32.GetForegroundWindow.restype = wt.HWND
u32.SetForegroundWindow.restype = wt.BOOL
u32.GetWindowThreadProcessId.restype = wt.DWORD
u32.AttachThreadInput.restype = wt.BOOL

VK_ESCAPE = 0x1B
VK_GRAVE = 0xC0
VK_RETURN = 0x0D
VK_CONTROL = 0x11
VK_A = 0x41
VK_BACK = 0x08


# --------------------------------------------------------------------- input


class KEYBDINPUT(ctypes.Structure):
    _fields_ = [
        ("wVk", ctypes.c_ushort),
        ("wScan", ctypes.c_ushort),
        ("dwFlags", ctypes.c_uint),
        ("time", ctypes.c_uint),
        ("dwExtraInfo", ctypes.c_void_p),
    ]


class _INPUTUNION(ctypes.Union):
    _fields_ = [("ki", KEYBDINPUT), ("pad", ctypes.c_byte * 32)]


class INPUT(ctypes.Structure):
    _fields_ = [("type", ctypes.c_uint), ("u", _INPUTUNION)]


assert ctypes.sizeof(INPUT) == 40


def key(vk, up=False):
    u32.keybd_event(vk, 0, 2 if up else 0, 0)


def hold(vk, down=True):
    """Press (down=True) or release (down=False) a key and leave it there."""
    key(vk, up=not down)


def tap(vk, mods=(), hold=0.05):
    for m in mods:
        key(m)
        time.sleep(0.02)
    key(vk)
    time.sleep(hold)
    key(vk, True)
    for m in reversed(mods):
        time.sleep(0.02)
        key(m, True)


def type_text(text, delay=0.045):
    for ch in text:
        inp = INPUT()
        inp.type = 1
        inp.u.ki.wVk = 0
        inp.u.ki.wScan = ord(ch)
        inp.u.ki.dwFlags = 0x0004
        u32.SendInput(1, ctypes.byref(inp), ctypes.sizeof(INPUT))
        time.sleep(0.012)
        inp.u.ki.dwFlags = 0x0004 | 0x0002
        u32.SendInput(1, ctypes.byref(inp), ctypes.sizeof(INPUT))
        time.sleep(delay)


# -------------------------------------------------------------------- window


def find_hwnd(title="Genshin"):
    """Largest visible window whose title contains `title`, or the Unity
    window (CBT 1.0 is titled 原神, not Genshin)."""
    found = []

    def cb(h, _):
        if not u32.IsWindowVisible(h):
            return True
        buf = ctypes.create_unicode_buffer(256)
        u32.GetWindowTextW(h, buf, 256)
        cls = ctypes.create_unicode_buffer(256)
        u32.GetClassNameW(h, cls, 256)
        if title.lower() in buf.value.lower() or cls.value == "UnityWndClass":
            r = wt.RECT()
            u32.GetWindowRect(h, ctypes.byref(r))
            found.append((h, (r.right - r.left) * (r.bottom - r.top)))
        return True

    CB = ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
    u32.EnumWindows(CB(cb), 0)
    found.sort(key=lambda t: -t[1])
    return found[0][0] if found else None


def focus(hwnd, tries=6):
    if u32.IsIconic(hwnd):
        u32.ShowWindow(hwnd, 9)
        time.sleep(0.3)
    for _ in range(tries):
        if u32.GetForegroundWindow() == hwnd:
            return True
        fg = u32.GetForegroundWindow()
        my = k32.GetCurrentThreadId()
        fg_tid = u32.GetWindowThreadProcessId(fg, None)
        tgt_tid = u32.GetWindowThreadProcessId(hwnd, None)
        u32.AttachThreadInput(my, fg_tid, True)
        u32.AttachThreadInput(my, tgt_tid, True)
        u32.BringWindowToTop(hwnd)
        u32.SetForegroundWindow(hwnd)
        u32.SetFocus(hwnd)
        u32.AttachThreadInput(my, tgt_tid, False)
        u32.AttachThreadInput(my, fg_tid, False)
        time.sleep(0.25)
        if u32.GetForegroundWindow() == hwnd:
            return True
        key(0x12)
        key(0x12, True)
        u32.SetForegroundWindow(hwnd)
        time.sleep(0.3)
    return u32.GetForegroundWindow() == hwnd


def window_rect(hwnd):
    r = wt.RECT()
    u32.GetWindowRect(hwnd, ctypes.byref(r))
    return r.left, r.top, r.right - r.left, r.bottom - r.top


# ------------------------------------------------------------------- capture

SRCCOPY = 0x00CC0020
DIB_RGB_COLORS = 0
BI_RGB = 0
g32 = ctypes.WinDLL("gdi32", use_last_error=True)


class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [
        ("biSize", wt.DWORD), ("biWidth", ctypes.c_long), ("biHeight", ctypes.c_long),
        ("biPlanes", wt.WORD), ("biBitCount", wt.WORD), ("biCompression", wt.DWORD),
        ("biSizeImage", wt.DWORD), ("biXPelsPerMeter", ctypes.c_long),
        ("biYPelsPerMeter", ctypes.c_long), ("biClrUsed", wt.DWORD),
        ("biClrImportant", wt.DWORD),
    ]


class BITMAPINFO(ctypes.Structure):
    _fields_ = [("bmiHeader", BITMAPINFOHEADER), ("bmiColors", wt.DWORD * 3)]


def grab(x, y, w, h):
    hdc_screen = u32.GetDC(0)
    hdc_mem = g32.CreateCompatibleDC(hdc_screen)
    hbmp = g32.CreateCompatibleBitmap(hdc_screen, w, h)
    g32.SelectObject(hdc_mem, hbmp)
    g32.BitBlt(hdc_mem, 0, 0, w, h, hdc_screen, x, y, SRCCOPY)
    bi = BITMAPINFO()
    bi.bmiHeader.biSize = ctypes.sizeof(BITMAPINFOHEADER)
    bi.bmiHeader.biWidth = w
    bi.bmiHeader.biHeight = -h
    bi.bmiHeader.biPlanes = 1
    bi.bmiHeader.biBitCount = 32
    bi.bmiHeader.biCompression = BI_RGB
    buf = ctypes.create_string_buffer(w * h * 4)
    g32.GetDIBits(hdc_mem, hbmp, 0, h, buf, ctypes.byref(bi), DIB_RGB_COLORS)
    g32.DeleteObject(hbmp)
    g32.DeleteDC(hdc_mem)
    u32.ReleaseDC(0, hdc_screen)
    return buf.raw


def console_visible(hwnd):
    """The GM console draws a red EXECUTE button; look for it."""
    x, y, w, h = window_rect(hwnd)
    if w <= 0 or h <= 0:
        return False
    buf = grab(x, y, w, h)
    x0, x1 = int(w * 0.640), int(w * 0.760)
    y0, y1 = int(h * 0.660), int(h * 0.730)
    for py in range(y0, y1, 2):
        base = py * w * 4
        for px in range(x0, x1, 2):
            o = base + px * 4
            r, g, b = buf[o + 2], buf[o + 1], buf[o]
            if r > 170 and g < 90 and b < 90:
                return True
    return False


def open_console(hwnd, tries=5, verbose=True):
    for i in range(tries):
        if console_visible(hwnd):
            return True
        tap(VK_GRAVE)
        time.sleep(0.8)
        if console_visible(hwnd):
            return True
        # a menu may be covering the console hotkey
        tap(VK_ESCAPE)
        time.sleep(0.6)
        if verbose:
            print(f"  (console not open yet, attempt {i + 1})")
    return console_visible(hwnd)


def send_command(cmd, verbose=True):
    hwnd = find_hwnd()
    if not hwnd:
        print("game window not found - is the game running?")
        return False
    if not focus(hwnd):
        print("could not focus the game window")
        return False
    time.sleep(0.3)
    if not open_console(hwnd):
        print("could not open the GM console (press ` once manually and retry)")
        return False
    tap(VK_A, mods=(VK_CONTROL,))
    time.sleep(0.1)
    tap(VK_BACK)
    time.sleep(0.15)
    type_text(cmd)
    time.sleep(0.25)
    tap(VK_RETURN)
    if verbose:
        print(f"  sent: {cmd}")
    return True


# ------------------------------------------------------------------ position


def current_pos():
    pid = N.find_pid()
    if not pid:
        return None, None
    proc = N.Proc(pid)
    structs, ids, ref = N.find_structs(proc)
    if not structs:
        return None, ids
    # most recent/first mirror is enough; coordinates are identical copies
    best = max(structs, key=lambda s: s[0])
    return best[2], ids


# ---------------------------------------------------------------------- main


def load_rescue():
    try:
        with open(RESCUE_PATH, "r", encoding="utf-8") as f:
            return json.load(f)
    except Exception:
        return None


def save_rescue(pos, ids):
    data = {"pos": list(pos), "ids": ids, "time": time.time(),
            "when": time.strftime("%Y-%m-%d %H:%M:%S")}
    with open(RESCUE_PATH, "w", encoding="utf-8") as f:
        json.dump(data, f, indent=2)
    return data


def fmt(v):
    return f"{v:.2f}"


def main(argv):
    if not argv or argv[0] in ("-h", "--help", "help"):
        print(__doc__)
        return 0

    cmd = argv[0].lower()

    if cmd == "pos":
        pos, ids = current_pos()
        if pos:
            print(f"pos: X={fmt(pos[0])} Y={fmt(pos[1])} Z={fmt(pos[2])}")
        else:
            print("could not read position (is the game running as admin?)")
            return 1
        return 0

    if cmd == "save":
        pos, ids = current_pos()
        if not pos:
            print("could not read position")
            return 1
        d = save_rescue(pos, ids)
        print(f"saved safe point: X={fmt(pos[0])} Y={fmt(pos[1])} Z={fmt(pos[2])} ({d['when']})")
        return 0

    if cmd == "back":
        d = load_rescue()
        if not d:
            print("no safe point saved yet - run: python rescue.py save")
            return 1
        x, y, z = d["pos"]
        print(f"returning to X={fmt(x)} Y={fmt(y)} Z={fmt(z)} (saved {d['when']})")
        ok = send_command(f"goto {round(x)} {round(y)} {round(z)}")
        if ok and "--wudi" in argv:
            time.sleep(2.0)
            send_command("wudi 1")
        return 0 if ok else 1

    if cmd == "tp":
        if len(argv) < 4:
            print("usage: python rescue.py tp X Y Z")
            return 1
        x, y, z = (float(v) for v in argv[1:4])
        return 0 if send_command(f"goto {round(x)} {round(y)} {round(z)}") else 1

    if cmd == "up":
        if len(argv) < 2:
            print("usage: python rescue.py up METERS")
            return 1
        pos, _ = current_pos()
        if not pos:
            print("could not read position")
            return 1
        dz = float(argv[1])
        return 0 if send_command(
            f"goto {round(pos[0])} {round(pos[1] + dz)} {round(pos[2])}") else 1

    if cmd == "wudi":
        return 0 if send_command("wudi 1") else 1

    if cmd == "cmd":
        if len(argv) < 2:
            print('usage: python rescue.py cmd "command text"')
            return 1
        return 0 if send_command(" ".join(argv[1:])) else 1

    print(f"unknown command: {cmd}")
    print(__doc__)
    return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
