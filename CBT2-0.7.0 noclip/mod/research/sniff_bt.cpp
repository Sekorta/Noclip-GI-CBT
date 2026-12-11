// sniff_bt.cpp - hook enet_peer_send and log a stack backtrace for payload
// packets, so the sender can be resolved against all_methods.txt.
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

static FILE* g_log;
static CRITICAL_SECTION g_cs;
static void L(const char* fmt, ...) {
    EnterCriticalSection(&g_cs);
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
    LeaveCriticalSection(&g_cs);
}
static void* g_target;
static void* g_cave;
static unsigned char g_saved[5];
static CRITICAL_SECTION g_lock;
static volatile LONG g_calls;
static volatile LONG g_btDone;

static void WriteBytes(void* at, const unsigned char* b, size_t n) {
    DWORD old = 0; VirtualProtect(at, n, PAGE_EXECUTE_READWRITE, &old);
    memcpy(at, b, n); VirtualProtect(at, n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, n);
}
static void PatchJump() {
    unsigned char p[5]; p[0] = 0xE9;
    *(int32_t*)(p + 1) = (int32_t)((uintptr_t)g_cave - ((uintptr_t)g_target + 5));
    WriteBytes(g_target, p, 5);
}
static int Hooked(void* peer, unsigned char channel, void* packet) {
    LONG n = InterlockedIncrement(&g_calls);
    int len = 0;
    if (packet) {
        unsigned char* p = (unsigned char*)packet;
        size_t dlen = *(size_t*)(p + 0x18);
        if (dlen > 0 && dlen < 65536) len = (int)dlen;
    }
    if (len > 20 && InterlockedCompareExchange(&g_btDone, 1, 0) == 0) {
        void* frames[24];
        USHORT got = RtlCaptureStackBackTrace(0, 24, frames, NULL);
        L("BT for %d-byte packet (channel=%d):", len, (int)channel);
        for (USHORT i = 0; i < got; i++) L("  #%u 0x%p", i, frames[i]);
    }
    EnterCriticalSection(&g_lock);
    WriteBytes(g_target, g_saved, 5);
    int r = ((int(*)(void*, unsigned char, void*))g_target)(peer, channel, packet);
    PatchJump();
    LeaveCriticalSection(&g_lock);
    return r;
}
static DWORD WINAPI Run(LPVOID) {
    InitializeCriticalSection(&g_cs);
    InitializeCriticalSection(&g_lock);
    char path[MAX_PATH];
    if (!GetEnvironmentVariableA("TEMP", path, MAX_PATH)) GetTempPathA(MAX_PATH, path);
    strncat(path, "\\opencode\\sniff_bt.log", MAX_PATH - strlen(path) - 1);
    g_log = fopen(path, "w");
    if (!g_log) return 0;
    L("=== sniff_bt pid=%lu ===", GetCurrentProcessId());
    HMODULE e = NULL;
    for (int i = 0; i < 600 && !e; i++) { e = GetModuleHandleA("enet.dll"); if (!e) Sleep(200); }
    if (!e) { L("no enet.dll"); return 0; }
    g_target = (void*)GetProcAddress(e, "enet_peer_send");
    if (!g_target) { L("no enet_peer_send"); return 0; }
    SYSTEM_INFO si; GetSystemInfo(&si);
    uintptr_t gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
    uintptr_t base = (uintptr_t)g_target & ~(uintptr_t)(gran - 1);
    for (int i = 1; i < 4000 && !g_cave; i++) {
        uintptr_t a = base - (uintptr_t)i * gran;
        if (a < 0x10000) break;
        g_cave = VirtualAlloc((LPVOID)a, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    }
    for (int i = 1; i < 4000 && !g_cave; i++)
        g_cave = VirtualAlloc((LPVOID)(base + (uintptr_t)i * gran), 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!g_cave) { L("no cave"); return 0; }
    unsigned char* c = (unsigned char*)g_cave;
    c[0] = 0x48; c[1] = 0xB8; *(void**)(c + 2) = (void*)&Hooked; c[10] = 0xFF; c[11] = 0xE0;
    memcpy(g_saved, g_target, 5);
    PatchJump();
    L("hooked enet_peer_send at %p", g_target);
    for (;;) Sleep(5000);
}
BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) { DisableThreadLibraryCalls(inst);
        HANDLE h = CreateThread(NULL, 0, Run, NULL, 0, NULL); if (h) CloseHandle(h); }
    return TRUE;
}
