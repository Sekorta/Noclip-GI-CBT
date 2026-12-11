// sniff_conn.cpp - count every MoleMole.AsyncNetwork.Connection.Send overload and
// dump the payload size / text of the outgoing calls.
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
    unsigned char saved[8];
    CRITICAL_SECTION lock;
    volatile LONG calls;
    const char* label;
    int kind; // 0 = unknown, 1 = string, 2 = byte[], 3 = arraysegment
};
static Slot g_slot[8];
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
    PatchJump(s);
    L("hook %-28s target=%p", s->label, s->target);
    return 1;
}
static void CallOrig(Slot* s, void* a0, void* a1, void* a2) {
    EnterCriticalSection(&s->lock);
    WriteBytes(s->target, s->saved, 5);
    ((void(*)(void*, void*, void*))s->target)(a0, a1, a2);
    PatchJump(s);
    LeaveCriticalSection(&s->lock);
}

static void DumpStr(const char* tag, LONG n, void* s) {
    if (!s) { L("%s #%ld (null)", tag, n); return; }
    int len = *(int*)((unsigned char*)s + 16);
    if (len < 0 || len > 200000) { L("%s #%ld bad len=%d", tag, n, len); return; }
    const uint16_t* ch = (const uint16_t*)((unsigned char*)s + 20);
    int lim = len < 400 ? len : 400;
    char buf[900]; int o = 0;
    for (int i = 0; i < lim && o < (int)sizeof(buf) - 8; i++) {
        uint16_t c = ch[i];
        if (c == '\n') { buf[o++] = '\\'; buf[o++] = 'n'; }
        else if (c < 32) buf[o++] = ' ';
        else if (c < 128) buf[o++] = (char)c;
        else buf[o++] = '?';
    }
    buf[o] = 0;
    L("%s #%ld len=%d %s%s", tag, n, len, buf, len > lim ? "..." : "");
}

static void Hook0(void* a0, void* a1, void* a2) {
    Slot* s = &g_slot[0];
    LONG n = InterlockedIncrement(&s->calls);
    if (s->kind == 2 && a1 && (n <= 8 || (n % 100) == 0)) {
        void* arr = a1;
        int len = *(int*)((unsigned char*)arr + 24);
        unsigned char* data = (unsigned char*)arr + 32;
        char hex[200]; int o = 0;
        for (int i = 0; i < len && i < 24; i++) o += snprintf(hex + o, sizeof(hex) - o, "%02X ", data[i]);
        L("Send(byte[]) #%ld len=%d first=%s", n, len, hex);
    } else if (s->kind == 1 && (n <= 20 || (n % 20) == 0)) {
        DumpStr("Send(string)", n, a1);
    } else if (s->kind == 3 && (n <= 5 || (n % 200) == 0)) {
        L("Send(seg) #%ld", n);
    }
    CallOrig(s, a0, a1, a2);
}
static void Hook1(void* a0, void* a1, void* a2) {
    Slot* s = &g_slot[1];
    LONG n = InterlockedIncrement(&s->calls);
    if (s->kind == 2 && a1 && (n <= 8 || (n % 100) == 0)) {
        int len = *(int*)((unsigned char*)a1 + 24);
        unsigned char* data = (unsigned char*)a1 + 32;
        char hex[200]; int o = 0;
        for (int i = 0; i < len && i < 24; i++) o += snprintf(hex + o, sizeof(hex) - o, "%02X ", data[i]);
        L("Send2(byte[]) #%ld len=%d first=%s", n, len, hex);
    } else if (s->kind == 1 && (n <= 20 || (n % 20) == 0)) {
        DumpStr("Send2(string)", n, a1);
    }
    CallOrig(s, a0, a1, a2);
}
static void Hook2(void* a0, void* a1, void* a2) {
    Slot* s = &g_slot[2];
    LONG n = InterlockedIncrement(&s->calls);
    if (s->kind == 1 && (n <= 20 || (n % 20) == 0)) DumpStr("Send3(string)", n, a1);
    else if (s->kind == 2 && a1 && n <= 8) {
        int len = *(int*)((unsigned char*)a1 + 24);
        unsigned char* data = (unsigned char*)a1 + 32;
        char hex[200]; int o = 0;
        for (int i = 0; i < len && i < 24; i++) o += snprintf(hex + o, sizeof(hex) - o, "%02X ", data[i]);
        L("Send3(byte[]) #%ld len=%d first=%s", n, len, hex);
    }
    CallOrig(s, a0, a1, a2);
}
static void Hook3(void* a0, void* a1, void* a2) {
    Slot* s = &g_slot[3];
    LONG n = InterlockedIncrement(&s->calls);
    if (s->kind == 1 && (n <= 20 || (n % 20) == 0)) DumpStr("Send4(string)", n, a1);
    CallOrig(s, a0, a1, a2);
}
static void* g_hooks[4] = { (void*)&Hook0, (void*)&Hook1, (void*)&Hook2, (void*)&Hook3 };

static DWORD WINAPI Run(LPVOID) {
    InitializeCriticalSection(&g_cs);
    char path[MAX_PATH];
    if (!GetEnvironmentVariableA("TEMP", path, MAX_PATH)) GetTempPathA(MAX_PATH, path);
    strncat(path, "\\opencode\\sniff_conn.log", MAX_PATH - strlen(path) - 1);
    g_log = fopen(path, "w");
    if (!g_log) return 0;
    L("=== sniff_conn pid=%lu ===", GetCurrentProcessId());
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
    typedef void* (*fn_pm)(void*, uint32_t);
    typedef const char* (*fn_tn)(void*);
    fn_dg dg = (fn_dg)GetProcAddress(mod, "il2cpp_domain_get");
    fn_dga dga = (fn_dga)GetProcAddress(mod, "il2cpp_domain_get_assemblies");
    fn_agi agi = (fn_agi)GetProcAddress(mod, "il2cpp_assembly_get_image");
    fn_cfn cfn = (fn_cfn)GetProcAddress(mod, "il2cpp_class_from_name");
    fn_ta ta = (fn_ta)GetProcAddress(mod, "il2cpp_thread_attach");
    fn_gm gm = (fn_gm)GetProcAddress(mod, "il2cpp_class_get_methods");
    fn_mn mn = (fn_mn)GetProcAddress(mod, "il2cpp_method_get_name");
    fn_pc pc = (fn_pc)GetProcAddress(mod, "il2cpp_method_get_param_count");
    fn_pm pm = (fn_pm)GetProcAddress(mod, "il2cpp_method_get_param");
    fn_tn tn = (fn_tn)GetProcAddress(mod, "il2cpp_type_get_name");
    void* dom = NULL;
    for (int i = 0; i < 900 && !dom; i++) { dom = dg(); if (!dom) Sleep(200); }
    if (!dom) return 0;
    ta(dom);
    size_t na = 0; const void** asms = dga(dom, &na);
    void* k = NULL;
    for (size_t a = 0; a < na && !k; a++) {
        void* im = asms[a] ? agi(asms[a]) : NULL;
        if (im) k = cfn(im, "MoleMole.AsyncNetwork", "Connection");
    }
    if (!k) { L("no Connection"); return 0; }
    int idx = 0;
    void* it = NULL;
    for (;;) {
        void* m = gm(k, &it);
        if (!m) break;
        const char* nm = mn(m);
        if (!nm || strcmp(nm, "Send") != 0) continue;
        if (pc(m) != 2) continue;
        if (idx >= 4) break;
        void* t = pm(m, 0);
        const char* tnm = t ? tn(t) : "";
        Slot* s = &g_slot[idx];
        s->label = nm; s->target = *(void**)m; s->hookfn = g_hooks[idx];
        s->kind = strstr(tnm, "String") ? 1 : (strstr(tnm, "Byte[]") ? 2 : (strstr(tnm, "ArraySegment") ? 3 : 0));
        char lbl[128];
        snprintf(lbl, sizeof(lbl), "Send(%s)", tnm);
        L("candidate %s fn=%p kind=%d", lbl, s->target, s->kind);
        idx++;
    }
    /* install in reverse order so hook0..3 mapping stays consistent */
    for (int i = 0; i < idx; i++) { Install(&g_slot[i]); g_nslot++; }
    L("=== live (%d) ===", g_nslot);
    for (;;) {
        Sleep(5000);
        char line[256]; int o = 0; line[0] = 0;
        for (int i = 0; i < g_nslot; i++) o += snprintf(line + o, sizeof(line) - o, "k%d=%ld ", g_slot[i].kind, g_slot[i].calls);
        L("counts %s", line);
    }
}
BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) { DisableThreadLibraryCalls(inst);
        HANDLE h = CreateThread(NULL, 0, Run, NULL, 0, NULL); if (h) CloseHandle(h); }
    return TRUE;
}
