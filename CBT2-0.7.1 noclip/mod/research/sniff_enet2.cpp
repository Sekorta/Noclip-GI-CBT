// sniff_enet2.cpp - hook enet_peer_send from enet.dll and dump the game payload
// (before ENet framing) so we can see the movement packet bytes.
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

static void DumpPayload(LONG n, const unsigned char* d, int len, unsigned flags) {
    int lim = len < 256 ? len : 256;
    char hex[900]; int o = 0;
    for (int i = 0; i < lim; i++) {
        o += snprintf(hex + o, sizeof(hex) - o, "%02X ", d[i]);
        if (i == 63) { o += snprintf(hex + o, sizeof(hex) - o, "| "); }
    }
    L("pkt #%ld len=%d flags=0x%x %s%s", n, len, flags, hex, len > lim ? "..." : "");
    for (int off = 0; off + 12 <= len; off += 4) {
        float x = *(float*)(d + off), y = *(float*)(d + off + 4), z = *(float*)(d + off + 8);
        if (x > -20000 && x < 20000 && y > -20000 && y < 20000 && z > -20000 && z < 20000 &&
            !(x == 0 && y == 0 && z == 0) && (x > 300 || x < -300 || z > 300 || z < -300))
            L("   f +0x%02x: %.3f %.3f %.3f", off, x, y, z);
    }
}

static int HookPeerSend(void* peer, unsigned char channel, void* packet) {
    LONG n = InterlockedIncrement(&g_calls);
    if (packet) {
        unsigned char* p = (unsigned char*)packet;
        size_t refc = *(size_t*)(p + 0);
        unsigned flags = *(unsigned*)(p + 8);
        unsigned char* data = *(unsigned char**)(p + 0x10);
        size_t dlen = *(size_t*)(p + 0x18);
        if (data && dlen > 0 && dlen < 4096 && refc < 1000000) {
            if (dlen > 12) DumpPayload(n, data, (int)dlen, flags);
            else if (n <= 10 || (n % 200) == 0) L("pkt #%ld len=%d flags=0x%x small", n, (int)dlen, flags);
        } else if (n <= 5) {
            L("pkt #%ld odd refc=%zu flags=0x%x data=%p len=%zu", n, refc, flags, data, dlen);
        }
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
    strncat(path, "\\opencode\\sniff_enet2.log", MAX_PATH - strlen(path) - 1);
    g_log = fopen(path, "w");
    if (!g_log) return 0;
    L("=== sniff_enet2 pid=%lu ===", GetCurrentProcessId());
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
    c[0] = 0x48; c[1] = 0xB8; *(void**)(c + 2) = (void*)&HookPeerSend; c[10] = 0xFF; c[11] = 0xE0;
    memcpy(g_saved, g_target, 5);
    PatchJump();
    L("hooked enet_peer_send at %p", g_target);
    for (;;) {
        Sleep(5000);
        L("counts peer_send=%ld", g_calls);
    }
}
BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) { DisableThreadLibraryCalls(inst);
        HANDLE h = CreateThread(NULL, 0, Run, NULL, 0, NULL); if (h) CloseHandle(h); }
    return TRUE;
}
