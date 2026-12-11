// sniff_udp.cpp - hook ws2_32 send path to find which socket API the client uses.
#include <winsock2.h>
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
struct Slot {
    void* target; void* cave; const char* label;
    unsigned char saved[5];
    CRITICAL_SECTION lock;
    volatile LONG calls;
    volatile LONG logged;
};
static Slot g_slot[6];
static int g_nslot;

static void WriteBytes(void* at, const unsigned char* b, size_t n) {
    DWORD old = 0; VirtualProtect(at, n, PAGE_EXECUTE_READWRITE, &old);
    memcpy(at, b, n); VirtualProtect(at, n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, n);
}
static void PatchJump(Slot* s) {
    unsigned char p[5]; p[0] = 0xE9;
    *(int32_t*)(p + 1) = (int32_t)((uintptr_t)s->cave - ((uintptr_t)s->target + 5));
    WriteBytes(s->target, p, 5);
}
static int Install(void* target, void* hookfn, const char* label) {
    if (!target) { L("skip %s", label); return 0; }
    Slot* s = &g_slot[g_nslot];
    s->target = target; s->label = label;
    SYSTEM_INFO si; GetSystemInfo(&si);
    uintptr_t gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
    uintptr_t base = (uintptr_t)target & ~(uintptr_t)(gran - 1);
    for (int i = 1; i < 4000 && !s->cave; i++) {
        uintptr_t a = base - (uintptr_t)i * gran;
        if (a < 0x10000) break;
        s->cave = VirtualAlloc((LPVOID)a, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    }
    for (int i = 1; i < 4000 && !s->cave; i++)
        s->cave = VirtualAlloc((LPVOID)(base + (uintptr_t)i * gran), 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!s->cave) { L("no cave %s", label); return 0; }
    InitializeCriticalSection(&s->lock);
    unsigned char* c = (unsigned char*)s->cave;
    c[0] = 0x48; c[1] = 0xB8; *(void**)(c + 2) = hookfn; c[10] = 0xFF; c[11] = 0xE0;
    memcpy(s->saved, target, 5);
    PatchJump(s);
    L("hook %-12s %p", label, target);
    g_nslot++;
    return 1;
}
static void Dump(const char* tag, LONG n, const unsigned char* d, int len, int hdrlen) {
    if (n > 20 && (n % 100) != 0) return;
    int lim = len - hdrlen; if (lim > 48) lim = 48;
    char hex[300]; int o = 0;
    for (int i = 0; i < lim; i++) o += snprintf(hex + o, sizeof(hex) - o, "%02X ", d[hdrlen + i]);
    L("%s #%ld total=%d hdr=%d %s", tag, n, len, hdrlen, hex);
}

/* int sendto(SOCKET, const char*, int, int, const sockaddr*, int) */
static int (*orig_sendto)(SOCKET, const char*, int, int, const struct sockaddr*, int);
static int HookSendto(SOCKET s, const char* buf, int len, int flags, const struct sockaddr* to, int tolen) {
    Slot* sl = &g_slot[0];
    LONG n = InterlockedIncrement(&sl->calls);
    Dump("sendto", n, (const unsigned char*)buf, len, 0);
    EnterCriticalSection(&sl->lock);
    WriteBytes(sl->target, sl->saved, 5);
    int r = orig_sendto(s, buf, len, flags, to, tolen);
    PatchJump(sl);
    LeaveCriticalSection(&sl->lock);
    return r;
}
/* int send(SOCKET, const char*, int, int) */
static int (*orig_send)(SOCKET, const char*, int, int);
static int HookSend(SOCKET s, const char* buf, int len, int flags) {
    Slot* sl = &g_slot[1];
    LONG n = InterlockedIncrement(&sl->calls);
    Dump("send", n, (const unsigned char*)buf, len, 0);
    EnterCriticalSection(&sl->lock);
    WriteBytes(sl->target, sl->saved, 5);
    int r = orig_send(s, buf, len, flags);
    PatchJump(sl);
    LeaveCriticalSection(&sl->lock);
    return r;
}
/* int WSASendTo(SOCKET, LPWSABUF, DWORD, LPDWORD, DWORD, const sockaddr*, int, LPWSAOVERLAPPED, LPWSAOVERLAPPED_COMPLETION_ROUTINE) */
typedef int (*t_wsasendto)(SOCKET, LPWSABUF, DWORD, LPDWORD, DWORD, const struct sockaddr*, int, LPWSAOVERLAPPED, LPWSAOVERLAPPED_COMPLETION_ROUTINE);
static t_wsasendto orig_wsasendto;
static int HookWSASendTo(SOCKET s, LPWSABUF bufs, DWORD cnt, LPDWORD sent, DWORD flags,
                         const struct sockaddr* to, int tolen, LPWSAOVERLAPPED ov, LPWSAOVERLAPPED_COMPLETION_ROUTINE cb) {
    Slot* sl = &g_slot[2];
    LONG n = InterlockedIncrement(&sl->calls);
    if (cnt > 0 && bufs && bufs[0].buf) Dump("WSASendTo", n, (const unsigned char*)bufs[0].buf, (int)bufs[0].len, 0);
    EnterCriticalSection(&sl->lock);
    WriteBytes(sl->target, sl->saved, 5);
    int r = orig_wsasendto(s, bufs, cnt, sent, flags, to, tolen, ov, cb);
    PatchJump(sl);
    LeaveCriticalSection(&sl->lock);
    return r;
}

static DWORD WINAPI Run(LPVOID) {
    InitializeCriticalSection(&g_cs);
    char path[MAX_PATH];
    if (!GetEnvironmentVariableA("TEMP", path, MAX_PATH)) GetTempPathA(MAX_PATH, path);
    strncat(path, "\\opencode\\sniff_udp.log", MAX_PATH - strlen(path) - 1);
    g_log = fopen(path, "w");
    if (!g_log) return 0;
    L("=== sniff_udp pid=%lu ===", GetCurrentProcessId());
    HMODULE w = LoadLibraryA("ws2_32.dll");
    if (!w) { L("no ws2_32"); return 0; }
    orig_sendto = (int(*)(SOCKET, const char*, int, int, const struct sockaddr*, int))GetProcAddress(w, "sendto");
    orig_send = (int(*)(SOCKET, const char*, int, int))GetProcAddress(w, "send");
    orig_wsasendto = (t_wsasendto)GetProcAddress(w, "WSASendTo");
    Install((void*)orig_sendto, (void*)&HookSendto, "sendto");
    Install((void*)orig_send, (void*)&HookSend, "send");
    Install((void*)orig_wsasendto, (void*)&HookWSASendTo, "WSASendTo");
    L("=== live ===");
    for (;;) {
        Sleep(5000);
        char line[256]; int o = 0; line[0] = 0;
        for (int i = 0; i < g_nslot; i++) o += snprintf(line + o, sizeof(line) - o, "%s=%ld ", g_slot[i].label, g_slot[i].calls);
        L("counts %s", line);
    }
}
BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) { DisableThreadLibraryCalls(inst);
        HANDLE h = CreateThread(NULL, 0, Run, NULL, 0, NULL); if (h) CloseHandle(h); }
    return TRUE;
}
