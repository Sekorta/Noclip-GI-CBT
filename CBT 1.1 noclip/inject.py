#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Inject a DLL into the running Genshin client (LoadLibraryW remote thread).

    python inject.py                      # injects mod/research/probe.dll
    python inject.py path\\to\\other.dll
    python inject.py --pid 1234

The client is not modified on disk and a restart removes everything.
Exit code 0 means the remote thread ran; the DLL does its own logging.
"""
import ctypes
import ctypes.wintypes as wt
import os
import sys

k32 = ctypes.WinDLL("kernel32", use_last_error=True)

PROCESS_ALL_ACCESS = 0x1F0FFF
MEM_COMMIT = 0x00001000
MEM_RESERVE = 0x00002000
PAGE_READWRITE = 0x04

k32.OpenProcess.argtypes = [wt.DWORD, wt.BOOL, wt.DWORD]
k32.OpenProcess.restype = wt.HANDLE
k32.VirtualAllocEx.argtypes = [wt.HANDLE, ctypes.c_void_p, ctypes.c_size_t,
                               wt.DWORD, wt.DWORD]
k32.VirtualAllocEx.restype = ctypes.c_void_p
k32.WriteProcessMemory.argtypes = [wt.HANDLE, ctypes.c_void_p, ctypes.c_void_p,
                                   ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
k32.WriteProcessMemory.restype = wt.BOOL
k32.GetModuleHandleW.argtypes = [wt.LPCWSTR]
k32.GetModuleHandleW.restype = wt.HMODULE
k32.GetProcAddress.argtypes = [wt.HMODULE, wt.LPCSTR]
k32.GetProcAddress.restype = ctypes.c_void_p
k32.CreateRemoteThread.argtypes = [wt.HANDLE, ctypes.c_void_p, ctypes.c_size_t,
                                   ctypes.c_void_p, ctypes.c_void_p, wt.DWORD,
                                   ctypes.POINTER(wt.DWORD)]
k32.CreateRemoteThread.restype = wt.HANDLE
k32.WaitForSingleObject.argtypes = [wt.HANDLE, wt.DWORD]
k32.WaitForSingleObject.restype = wt.DWORD
k32.GetExitCodeThread.argtypes = [wt.HANDLE, ctypes.POINTER(wt.DWORD)]
k32.GetExitCodeThread.restype = wt.BOOL
k32.CloseHandle.argtypes = [wt.HANDLE]


def find_pid(name=None):
    """Return the PID of the running client. CBT 1.0 uses GS.exe, CBT 1.1
    uses YuanShen.exe, later builds use Genshin.exe; try all unless an
    explicit name is given."""
    import subprocess
    for n in ((name,) if name else ("YuanShen.exe", "GS.exe", "Genshin.exe")):
        out = subprocess.run(["tasklist", "/FI", "IMAGENAME eq " + n, "/FO", "CSV", "/NH"],
                             capture_output=True, text=True).stdout
        for line in out.splitlines():
            parts = [p.strip('"') for p in line.split('","')]
            if len(parts) >= 2 and parts[0].lower() == n.lower():
                return int(parts[1])
    return None


def inject(pid, dll):
    dll = os.path.abspath(dll)
    if not os.path.isfile(dll):
        print("dll not found:", dll)
        return 1
    buf = ctypes.create_unicode_buffer(dll)
    size = ctypes.sizeof(buf)

    h = k32.OpenProcess(PROCESS_ALL_ACCESS, False, pid)
    if not h:
        print("OpenProcess failed (error %d) - run this as administrator" %
              ctypes.get_last_error())
        return 1

    addr = k32.VirtualAllocEx(h, None, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE)
    if not addr:
        print("VirtualAllocEx failed (%d)" % ctypes.get_last_error())
        return 1
    written = ctypes.c_size_t(0)
    if not k32.WriteProcessMemory(h, addr, ctypes.cast(buf, ctypes.c_void_p),
                                  size, ctypes.byref(written)):
        print("WriteProcessMemory failed (%d)" % ctypes.get_last_error())
        return 1

    k32.GetModuleHandleW.restype = wt.HMODULE
    loadlib = k32.GetProcAddress(k32.GetModuleHandleW("kernel32.dll"), b"LoadLibraryW")
    if not loadlib:
        print("LoadLibraryW not found")
        return 1

    tid = wt.DWORD(0)
    th = k32.CreateRemoteThread(h, None, 0, loadlib, addr, 0, ctypes.byref(tid))
    if not th:
        print("CreateRemoteThread failed (%d)" % ctypes.get_last_error())
        return 1
    k32.WaitForSingleObject(th, 10000)
    code = wt.DWORD(0)
    k32.GetExitCodeThread(th, ctypes.byref(code))
    k32.CloseHandle(th)
    k32.CloseHandle(h)
    print("injected %s into pid %d (LoadLibrary -> 0x%X)" % (os.path.basename(dll), pid, code.value))
    return 0


def main(argv):
    dll = os.path.join(os.path.dirname(os.path.abspath(__file__)), "mod", "research", "probe.dll")
    pid = None
    i = 0
    while i < len(argv):
        if argv[i] == "--pid" and i + 1 < len(argv):
            pid = int(argv[i + 1]); i += 2; continue
        dll = argv[i]; i += 1
    if pid is None:
        pid = find_pid()
    if not pid:
        print("no client running (looked for YuanShen.exe / GS.exe / Genshin.exe)")
        return 1
    return inject(pid, dll)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
