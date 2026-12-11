// sim_probe.cpp - locate the movement flush path: hook EntityCommonMoveTask
// Flush* methods (which receive EntityCommonMoveData&) and dump the data.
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
    L("hook %-24s %p", s->label, s->target);
    return 1;
}
static void CallOrig2(Slot* s, void* a0, void* a1) {
    EnterCriticalSection(&s->lock);
    WriteBytes(s->target, s->saved, 5);
    ((void(*)(void*, void*))s->target)(a0, a1);
    PatchJump(s);
    LeaveCriticalSection(&s->lock);
}
static void CallOrig3(Slot* s, void* a0, void* a1, void* a2) {
    EnterCriticalSection(&s->lock);
    WriteBytes(s->target, s->saved, 5);
    ((void(*)(void*, void*, void*))s->target)(a0, a1, a2);
    PatchJump(s);
    LeaveCriticalSection(&s->lock);
}
static int Readable(const void* p, size_t n) {
    if (!p || (uintptr_t)p < 0x10000) return 0;
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery(p, &mbi, sizeof(mbi))) return 0;
    if (mbi.State != MEM_COMMIT) return 0;
    if (mbi.Protect & PAGE_NOACCESS || mbi.Protect & PAGE_GUARD) return 0;
    return (uintptr_t)p + n <= (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
}
static void DumpData(const char* tag, LONG n, void* p) {
    if (!Readable(p, 0x200)) { L("%s #%ld ptr=%p unreadable", tag, n, p); return; }
    const unsigned char* b = (const unsigned char*)p;
    unsigned id = *(unsigned*)(b + 0x40);
    L("%s #%ld ptr=%p id=%u pos %.2f %.2f %.2f last %.2f %.2f %.2f frame %.2f %.2f %.2f canSync=%u type=%d",
      tag, n, p, id,
      *(float*)(b + 0x154), *(float*)(b + 0x158), *(float*)(b + 0x15c),
      *(float*)(b + 0x130), *(float*)(b + 0x134), *(float*)(b + 0x138),
      *(float*)(b + 0x13c), *(float*)(b + 0x140), *(float*)(b + 0x144),
      (unsigned)b[0x10d], *(int*)(b + 0x4c));
    if (n <= 2) {
        for (int row = 0; row < 0x200; row += 32) {
            char hex[200]; int o = 0;
            for (int i = 0; i < 32; i++) o += snprintf(hex + o, sizeof(hex) - o, "%02X ", b[row + i]);
            L("    +%03x %s", row, hex);
        }
    }
}
static void H0(void* a0, void* a1) { Slot* s = &g_slot[0]; LONG n = InterlockedIncrement(&s->calls);
    if (n <= 6 || (n % 300) == 0) DumpData(s->label, n, a1); CallOrig2(s, a0, a1); }
static void H1(void* a0, void* a1) { Slot* s = &g_slot[1]; LONG n = InterlockedIncrement(&s->calls);
    if (n <= 6 || (n % 300) == 0) DumpData(s->label, n, a1); CallOrig2(s, a0, a1); }
static void H2(void* a0, void* a1) { Slot* s = &g_slot[2]; LONG n = InterlockedIncrement(&s->calls);
    if (n <= 6 || (n % 300) == 0) DumpData(s->label, n, a1); CallOrig2(s, a0, a1); }
static void H3(void* a0, void* a1) { Slot* s = &g_slot[3]; LONG n = InterlockedIncrement(&s->calls);
    if (n <= 6 || (n % 300) == 0) DumpData(s->label, n, a1); CallOrig2(s, a0, a1); }
static void H4(void* a0, void* a1, void* a2) { Slot* s = &g_slot[4]; LONG n = InterlockedIncrement(&s->calls);
    if (n <= 6 || (n % 300) == 0) DumpData(s->label, n, a1); CallOrig3(s, a0, a1, a2); }
static void H5(void* a0, void* a1, void* a2) { Slot* s = &g_slot[5]; LONG n = InterlockedIncrement(&s->calls);
    if (n <= 6 || (n % 300) == 0) DumpData(s->label, n, a1); CallOrig3(s, a0, a1, a2); }
static void* g_hooks[6] = { (void*)&H0, (void*)&H1, (void*)&H2, (void*)&H3, (void*)&H4, (void*)&H5 };

static void AddHook(void* cls, const char* name, int wantArgc, int hidx) {
    if (!cls) { L("no class for %s", name); return; }
    HMODULE mod = GetModuleHandleA("UserAssembly.dll");
    typedef void* (*fn_gm)(void*, void**);
    typedef const char* (*fn_mn)(void*);
    typedef uint32_t (*fn_pc)(void*);
    fn_gm gm = (fn_gm)GetProcAddress(mod, "il2cpp_class_get_methods");
    fn_mn mn = (fn_mn)GetProcAddress(mod, "il2cpp_method_get_name");
    fn_pc pc = (fn_pc)GetProcAddress(mod, "il2cpp_method_get_param_count");
    void* it = NULL;
    for (;;) {
        void* m = gm(cls, &it);
        if (!m) break;
        const char* nm = mn(m);
        if (!nm || strcmp(nm, name) != 0) continue;
        if ((int)pc(m) != wantArgc) continue;
        Slot* s = &g_slot[hidx];
        s->label = name; s->target = *(void**)m; s->hookfn = g_hooks[hidx];
        Install(s); g_nslot++;
        return;
    }
    L("method %s not found", name);
}

static DWORD WINAPI Run(LPVOID) {
    InitializeCriticalSection(&g_cs);
    char path[MAX_PATH];
    if (!GetEnvironmentVariableA("TEMP", path, MAX_PATH)) GetTempPathA(MAX_PATH, path);
    strncat(path, "\\opencode\\sim_probe.log", MAX_PATH - strlen(path) - 1);
    g_log = fopen(path, "w");
    if (!g_log) return 0;
    L("=== sim_probe pid=%lu ===", GetCurrentProcessId());
    HMODULE mod = GetModuleHandleA("UserAssembly.dll");
    if (!mod) return 0;
    typedef void* (*fn_dg)();
    typedef const void** (*fn_dga)(const void*, size_t*);
    typedef void* (*fn_agi)(const void*);
    typedef void* (*fn_cfn)(void*, const char*, const char*);
    typedef void* (*fn_ta)(void*);
    fn_dg dg = (fn_dg)GetProcAddress(mod, "il2cpp_domain_get");
    fn_dga dga = (fn_dga)GetProcAddress(mod, "il2cpp_domain_get_assemblies");
    fn_agi agi = (fn_agi)GetProcAddress(mod, "il2cpp_assembly_get_image");
    fn_cfn cfn = (fn_cfn)GetProcAddress(mod, "il2cpp_class_from_name");
    fn_ta ta = (fn_ta)GetProcAddress(mod, "il2cpp_thread_attach");
    void* dom = NULL;
    for (int i = 0; i < 900 && !dom; i++) { dom = dg(); if (!dom) Sleep(200); }
    if (!dom) return 0;
    ta(dom);
    size_t na = 0; const void** asms = dga(dom, &na);
    void* img = NULL;
    for (size_t a = 0; a < na && !img; a++) {
        void* im = asms[a] ? agi(asms[a]) : NULL;
        if (im && cfn(im, "MoleMole", "VCHumanoidMove")) img = im;
    }
    if (!img) { L("no image"); return 0; }
    void* task = cfn(img, "MoleMole.ThreadTask", "EntityCommonMoveTask");
    AddHook(task, "FlushMove", 1, 0);
    AddHook(task, "FlushAnimatorMove", 1, 1);
    AddHook(task, "FlushNpcMove", 1, 2);
    AddHook(task, "CollectAnimatorMoveInfo", 1, 3);
    AddHook(task, "FlushTransformMove", 2, 4);
    AddHook(task, "FlushRigidbodyMove", 2, 5);
    L("=== live (%d) ===", g_nslot);
    for (;;) {
        Sleep(5000);
        char line[512]; int o = 0; line[0] = 0;
        for (int i = 0; i < g_nslot; i++) o += snprintf(line + o, sizeof(line) - o, "%s=%ld ", g_slot[i].label, g_slot[i].calls);
        L("counts %s", line);
    }
}
BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) { DisableThreadLibraryCalls(inst);
        HANDLE h = CreateThread(NULL, 0, Run, NULL, 0, NULL); if (h) CloseHandle(h); }
    return TRUE;
}
