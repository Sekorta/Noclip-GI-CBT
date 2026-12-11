// sniff_send.cpp - hook MoleMole.SocketManager.SendString(string) and log the
// outgoing text packets (the CBT2 client protocol is text based).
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
    void* target; void* cave; void* hookfn;
    unsigned char saved[5];
    CRITICAL_SECTION lock;
    volatile LONG calls;
    const char* label;
};
static Slot g_slot[4];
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
static int Install(Slot* s) {
    SYSTEM_INFO si; GetSystemInfo(&si);
    uintptr_t gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
    uintptr_t base = (uintptr_t)s->target & ~(uintptr_t)(gran - 1);
    for (int i = 1; i < 4000 && !s->cave; i++) {
        uintptr_t a = base - (uintptr_t)i * gran;
        if (a < 0x10000) break;
        s->cave = VirtualAlloc((LPVOID)a, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    }
    for (int i = 1; i < 4000 && !s->cave; i++)
        s->cave = VirtualAlloc((LPVOID)(base + (uintptr_t)i * gran), 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!s->cave) { L("no cave %s", s->label); return 0; }
    InitializeCriticalSection(&s->lock);
    unsigned char* c = (unsigned char*)s->cave;
    c[0] = 0x48; c[1] = 0xB8; *(void**)(c + 2) = s->hookfn; c[10] = 0xFF; c[11] = 0xE0;
    memcpy(s->saved, s->target, 5);
    L("hook %-24s target=%p prologue=%02X %02X %02X %02X %02X %02X %02X %02X",
      s->label, s->target, s->saved[0], s->saved[1], s->saved[2], s->saved[3], s->saved[4],
      ((unsigned char*)s->target)[5], ((unsigned char*)s->target)[6], ((unsigned char*)s->target)[7]);
    PatchJump(s);
    return 1;
}
static void CallOrig(Slot* s, void* a0, void* a1) {
    EnterCriticalSection(&s->lock);
    WriteBytes(s->target, s->saved, 5);
    ((void(*)(void*, void*))s->target)(a0, a1);
    PatchJump(s);
    LeaveCriticalSection(&s->lock);
}

static void DumpStr(const char* tag, LONG n, void* s) {
    if (!s) { L("%s #%ld (null)", tag, n); return; }
    int len = *(int*)((unsigned char*)s + 16);
    if (len < 0 || len > 200000) { L("%s #%ld bad len=%d", tag, n, len); return; }
    const uint16_t* ch = (const uint16_t*)((unsigned char*)s + 20);
    int lim = len < 700 ? len : 700;
    char buf[1400]; int o = 0;
    for (int i = 0; i < lim && o < (int)sizeof(buf) - 8; i++) {
        uint16_t c = ch[i];
        if (c == '\n') { buf[o++] = '\\'; buf[o++] = 'n'; }
        else if (c < 32) buf[o++] = ' ';
        else if (c < 128) buf[o++] = (char)c;
        else { buf[o++] = '?'; }
    }
    buf[o] = 0;
    L("%s #%ld len=%d %s%s", tag, n, len, buf, len > lim ? "..." : "");
}

static Slot* g_self;
static void HookSend(void* a0, void* a1) {
    Slot* s = g_self;
    LONG n = InterlockedIncrement(&s->calls);
    if (n <= 60 || (n % 20) == 0) DumpStr("send", n, a1);
    CallOrig(s, a0, a1);
}
static void* g_hookfn = (void*)&HookSend;

static DWORD WINAPI Run(LPVOID) {
    InitializeCriticalSection(&g_cs);
    char path[MAX_PATH];
    if (!GetEnvironmentVariableA("TEMP", path, MAX_PATH)) GetTempPathA(MAX_PATH, path);
    strncat(path, "\\opencode\\sniff_send.log", MAX_PATH - strlen(path) - 1);
    g_log = fopen(path, "w");
    if (!g_log) return 0;
    L("=== sniff_send pid=%lu ===", GetCurrentProcessId());
    HMODULE mod = GetModuleHandleA("UserAssembly.dll");
    if (!mod) return 0;
    typedef void* (*fn_dg)();
    typedef const void** (*fn_dga)(const void*, size_t*);
    typedef void* (*fn_agi)(const void*);
    typedef void* (*fn_cfn)(void*, const char*, const char*);
    typedef void* (*fn_ta)(void*);
    typedef void* (*fn_gm)(void*, void**);
    typedef const char* (*fn_mn)(void*);
    typedef uint32_t (*fn_pc)(void*);
    fn_dg dg = (fn_dg)GetProcAddress(mod, "il2cpp_domain_get");
    fn_dga dga = (fn_dga)GetProcAddress(mod, "il2cpp_domain_get_assemblies");
    fn_agi agi = (fn_agi)GetProcAddress(mod, "il2cpp_assembly_get_image");
    fn_cfn cfn = (fn_cfn)GetProcAddress(mod, "il2cpp_class_from_name");
    fn_ta ta = (fn_ta)GetProcAddress(mod, "il2cpp_thread_attach");
    fn_gm gm = (fn_gm)GetProcAddress(mod, "il2cpp_class_get_methods");
    fn_mn mn = (fn_mn)GetProcAddress(mod, "il2cpp_method_get_name");
    fn_pc pc = (fn_pc)GetProcAddress(mod, "il2cpp_method_get_param_count");
    void* dom = NULL;
    for (int i = 0; i < 900 && !dom; i++) { dom = dg(); if (!dom) Sleep(200); }
    if (!dom) return 0;
    ta(dom);
    size_t na = 0; const void** asms = dga(dom, &na);
    void* k = NULL;
    for (size_t a = 0; a < na && !k; a++) {
        void* im = asms[a] ? agi(asms[a]) : NULL;
        if (im) k = cfn(im, "MoleMole", "SocketManager");
    }
    if (!k) { L("no SocketManager"); return 0; }
    void* it = NULL;
    for (;;) {
        void* m = gm(k, &it);
        if (!m) break;
        const char* nm = mn(m);
        if (!nm || strcmp(nm, "SendString") != 0) continue;
        if (pc(m) != 1) continue;
        Slot* s = &g_slot[0];
        s->label = "SendString(string)"; s->target = *(void**)m; s->hookfn = g_hookfn;
        g_self = s;
        Install(s); g_nslot++;
        break;
    }
    if (!g_nslot) { L("SendString not found"); return 0; }
    L("=== live ===");
    for (;;) {
        Sleep(5000);
        L("counts SendString=%ld", g_slot[0].calls);
    }
}
BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) { DisableThreadLibraryCalls(inst);
        HANDLE h = CreateThread(NULL, 0, Run, NULL, 0, NULL); if (h) CloseHandle(h); }
    return TRUE;
}
