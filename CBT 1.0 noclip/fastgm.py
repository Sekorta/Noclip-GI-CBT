#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Fast GM console sender (clipboard paste, small-region console detection).

The GM console red EXECUTE button lives at roughly (0.64..0.76 W, 0.66..0.73 H)
of the client area; we only capture that strip, which takes ~2 ms instead of a
full-window BitBlt.
"""
import ctypes
import ctypes.wintypes as wt
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import rescue as R

u32 = ctypes.WinDLL("user32", use_last_error=True)
g32 = ctypes.WinDLL("gdi32", use_last_error=True)
k32 = ctypes.WinDLL("kernel32", use_last_error=True)

CF_UNICODETEXT = 13
GMEM_MOVEABLE = 0x0002
SRCCOPY = 0x00CC0020
BI_RGB = 0

u32.OpenClipboard.argtypes = [wt.HWND]
u32.SetClipboardData.argtypes = [ctypes.c_uint, ctypes.c_void_p]
u32.SetClipboardData.restype = ctypes.c_void_p
k32.GlobalAlloc.restype = ctypes.c_void_p
k32.GlobalLock.argtypes = [ctypes.c_void_p]
k32.GlobalLock.restype = ctypes.c_void_p
k32.GlobalUnlock.argtypes = [ctypes.c_void_p]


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


def _grab_rgb(x, y, w, h):
    hs = u32.GetDC(0)
    hm = g32.CreateCompatibleDC(hs)
    hb = g32.CreateCompatibleBitmap(hs, w, h)
    g32.SelectObject(hm, hb)
    g32.BitBlt(hm, 0, 0, w, h, hs, x, y, SRCCOPY)
    bi = BITMAPINFO()
    bi.bmiHeader.biSize = ctypes.sizeof(BITMAPINFOHEADER)
    bi.bmiHeader.biWidth = w
    bi.bmiHeader.biHeight = -h
    bi.bmiHeader.biPlanes = 1
    bi.bmiHeader.biBitCount = 32
    bi.bmiHeader.biCompression = BI_RGB
    buf = ctypes.create_string_buffer(w * h * 4)
    g32.GetDIBits(hm, hb, 0, h, buf, ctypes.byref(bi), 0)
    g32.DeleteObject(hb)
    g32.DeleteDC(hm)
    u32.ReleaseDC(0, hs)
    return buf.raw, w, h


def set_clip(text):
    data = ctypes.create_unicode_buffer(text)
    size = ctypes.sizeof(data)
    for _ in range(8):
        if u32.OpenClipboard(None):
            break
        time.sleep(0.005)
    else:
        return False
    try:
        u32.EmptyClipboard()
        h = k32.GlobalAlloc(GMEM_MOVEABLE, size)
        if not h:
            return False
        p = k32.GlobalLock(h)
        ctypes.memmove(p, data, size)
        k32.GlobalUnlock(h)
        u32.SetClipboardData(CF_UNICODETEXT, h)
    finally:
        u32.CloseClipboard()
    return True


def redcount_small(hwnd):
    x, y, w, h = R.window_rect(hwnd)
    x0, x1 = x + int(w * 0.64), x + int(w * 0.76)
    y0, y1 = y + int(h * 0.66), y + int(h * 0.73)
    buf, ww, hh = _grab_rgb(x0, y0, x1 - x0, y1 - y0)
    n = 0
    for i in range(0, len(buf), 4):
        if buf[i + 2] > 170 and buf[i + 1] < 90 and buf[i] < 90:
            n += 1
    return n


def console_open(hwnd):
    return redcount_small(hwnd) > 20


def open_console(hwnd, tries=3):
    if console_open(hwnd):
        return True
    for _ in range(tries):
        R.tap(R.VK_GRAVE)
        time.sleep(0.05)
        if console_open(hwnd):
            return True
    return False


def _tap(vk, mods=(), hold=0.012):
    for m in mods:
        u32.keybd_event(m, 0, 0, 0)
    u32.keybd_event(vk, 0, 0, 0)
    time.sleep(hold)
    u32.keybd_event(vk, 0, 2, 0)
    for m in reversed(mods):
        u32.keybd_event(m, 0, 2, 0)


def send(hwnd, cmd, assume_closed=True, verify=True):
    """Execute a GM command.

    assume_closed  -- skip the "is the console open?" grab (state machine trust)
    verify         -- confirm the console closed after Enter
    """
    if not console_open(hwnd):
        if not open_console(hwnd):
            return False
    _tap(R.VK_A, mods=(R.VK_CONTROL,))
    _tap(R.VK_BACK)
    set_clip(cmd)
    u32.keybd_event(R.VK_CONTROL, 0, 0, 0)
    _tap(0x56)
    u32.keybd_event(R.VK_CONTROL, 0, 2, 0)
    time.sleep(0.12)          # let the console insert the pasted text
    _tap(R.VK_RETURN)
    if verify:
        for _ in range(6):
            if not console_open(hwnd):
                return True
            time.sleep(0.02)
        return False
    return True


if __name__ == "__main__":
    h = R.find_hwnd()
    if not R.focus(h):
        print("focus failed")
        sys.exit(1)
    n = int(sys.argv[1]) if len(sys.argv) > 1 else 5
    t0 = time.time()
    for i in range(n):
        ok = send(h, "goto 2400 236 -800")
        print(f"  hop {i}: ok={ok} t={time.time()-t0:.2f}")
    print(f"avg {(time.time()-t0)/n*1000:.0f} ms per command")
