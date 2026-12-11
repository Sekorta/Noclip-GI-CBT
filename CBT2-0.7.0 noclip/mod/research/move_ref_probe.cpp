// move_ref_probe.cpp - hook the two VCHumanoidMove methods that take
// MoleMole.MoveSyncTask& and dump the struct.  Read-only recon.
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
typedef void* (*fn_domain_get)();
typedef const void** (*fn_domain_get_assemblies)(const void*, size_t*);
typedef void* (*fn_assembly_get_image)(const void*);
typedef void* (*fn_class_from_name)(void*, const char*, const char*);
typedef void* (*fn_thread_attach)(void*);
typedef void* (*fn_class_get_methods)(void*, void**);
typedef const char* (*fn_method_get_name)(void*);
typedef uint32_t (*fn_method_get_param_count)(void*);
typedef void* (*fn_method_get_param)(void*, uint32_t);
typedef const char* (*fn_type_get_name)(void*);

struct Slot {
    void* target; void* cave; void* hookfn;
    unsigned char saved[5];
    volatile LONG busy; volatile LONG calls; volatile LONG logged;
    const char* label; int argc;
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
    unsigned char* c = (unsigned char*)s->cave;
    c[0] = 0x48; c[1] = 0xB8; *(void**)(c + 2) = s->hookfn; c[10] = 0xFF; c[11] = 0xE0;
    memcpy(s->saved, s->target, 5);
    PatchJump(s);
    L("hook %-30s argc=%d target=%p", s->label, s->argc, s->target);
    return 1;
}
static void CallOrig(Slot* s, void* a0, void* a1, void* a2, void* a3) {
    if (InterlockedCompareExchange(&s->busy, 1, 0) != 0) return;
    WriteBytes(s->target, s->saved, 5);
    ((void(*)(void*, void*, void*, void*))s->target)(a0, a1, a2, a3);
    PatchJump(s);
    InterlockedExchange(&s->busy, 0);
}
static int Readable(const void* p, size_t n) {
    if (!p || (uintptr_t)p < 0x10000) return 0;
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery(p, &mbi, sizeof(mbi))) return 0;
    if (mbi.State != MEM_COMMIT) return 0;
    if (mbi.Protect & PAGE_NOACCESS || mbi.Protect & PAGE_GUARD) return 0;
    return (uintptr_t)p + n <= (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
}
static void DumpTask(const char* tag, LONG n, const void* p) {
    if (!Readable(p, 0x98)) { L("%s #%ld p=%p unreadable", tag, n, p); return; }
    const unsigned char* b = (const unsigned char*)p;
    float px = *(float*)(b + 0x10), py = *(float*)(b + 0x14), pz = *(float*)(b + 0x18);
    float vx = *(float*)(b + 0x1c), vy = *(float*)(b + 0x20), vz = *(float*)(b + 0x24);
    float fx = *(float*)(b + 0x28), fy = *(float*)(b + 0x2c), fz = *(float*)(b + 0x30);
    L("%s #%ld p=%p pos %.2f %.2f %.2f vel %.2f %.2f %.2f fwd %.2f %.2f %.2f motion=%d t=%u seq=%u cs=%u rel=%u",
      tag, n, p, px, py, pz, vx, vy, vz, fx, fy, fz,
      *(int*)(b + 0x50), *(uint32_t*)(b + 0x88), *(uint32_t*)(b + 0x8c),
      *(uint32_t*)(b + 0x90), (unsigned)b[0x94]);
}
static void Common(int idx, void* a0, void* a1, void* a2, void* a3) {
    Slot* s = &g_slot[idx];
    LONG n = InterlockedIncrement(&s->calls);
    if (n <= 6 || (n % 150) == 0) DumpTask(s->label, n, a1);
    CallOrig(s, a0, a1, a2, a3);
}
#define MKH(N) static void Hk##N(void* a0, void* a1, void* a2, void* a3) { Common(N, a0, a1, a2, a3); }
MKH(0) MKH(1) MKH(2) MKH(3) MKH(4) MKH(5) MKH(6) MKH(7)
static void* g_hooks[8] = { (void*)&Hk0,(void*)&Hk1,(void*)&Hk2,(void*)&Hk3,(void*)&Hk4,(void*)&Hk5,(void*)&Hk6,(void*)&Hk7 };

static fn_class_get_methods g_gm;
static fn_method_get_name g_nm;
static fn_method_get_param_count g_pc;
static fn_method_get_param g_pm;
static fn_type_get_name g_tn;

static void HookName(void* k, const char* meth) {
    if (!k) { L("no class for %s", meth); return; }
    void* it = NULL;
    for (;;) {
        void* m = g_gm(k, &it);
        if (!m) break;
        const char* nm = g_nm(m);
        if (!nm || strcmp(nm, meth) != 0) continue;
        int argc = (int)g_pc(m);
        if (argc != 1) continue;
        void* t = g_pm(m, 0);
        const char* tn = t ? g_tn(t) : "";
        if (!strstr(tn, "MoveSyncTask")) continue;
        if (g_nslot >= 8) return;
        Slot* s = &g_slot[g_nslot];
        s->label = meth; s->argc = argc; s->target = *(void**)m; s->hookfn = g_hooks[g_nslot];
        Install(s); g_nslot++;
        return;
    }
    L("method %s not found", meth);
}

static DWORD WINAPI Run(LPVOID) {
    InitializeCriticalSection(&g_cs);
    char path[MAX_PATH];
    DWORD n = GetEnvironmentVariableA("TEMP", path, MAX_PATH);
    if (!n) n = GetTempPathA(MAX_PATH, path);
    strncat(path, "\\opencode\\move_ref_probe.log", MAX_PATH - strlen(path) - 1);
    g_log = fopen(path, "w");
    if (!g_log) return 0;
    L("=== move_ref_probe pid=%lu ===", GetCurrentProcessId());
    HMODULE mod = GetModuleHandleA("UserAssembly.dll");
    if (!mod) return 0;
    fn_domain_get dg = (fn_domain_get)GetProcAddress(mod, "il2cpp_domain_get");
    fn_domain_get_assemblies dga = (fn_domain_get_assemblies)GetProcAddress(mod, "il2cpp_domain_get_assemblies");
    fn_assembly_get_image agi = (fn_assembly_get_image)GetProcAddress(mod, "il2cpp_assembly_get_image");
    fn_class_from_name cfn = (fn_class_from_name)GetProcAddress(mod, "il2cpp_class_from_name");
    fn_thread_attach ta = (fn_thread_attach)GetProcAddress(mod, "il2cpp_thread_attach");
    g_gm = (fn_class_get_methods)GetProcAddress(mod, "il2cpp_class_get_methods");
    g_nm = (fn_method_get_name)GetProcAddress(mod, "il2cpp_method_get_name");
    g_pc = (fn_method_get_param_count)GetProcAddress(mod, "il2cpp_method_get_param_count");
    g_pm = (fn_method_get_param)GetProcAddress(mod, "il2cpp_method_get_param");
    g_tn = (fn_type_get_name)GetProcAddress(mod, "il2cpp_type_get_name");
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
    void* hm = cfn(img, "MoleMole", "VCHumanoidMove");
    void* am = cfn(img, "MoleMole", "VCAnimatorMove");
    HookName(hm, "OHBNGKFDBGH");
    HookName(hm, "PLADNPCKGMP");
    HookName(am, "OHBNGKFDBGH");
    HookName(am, "IADGOINBCBA");
    L("=== hooks live (%d) ===", g_nslot);
    for (;;) {
        Sleep(3000);
        char line[512]; int o = 0; line[0] = 0;
        for (int i = 0; i < g_nslot; i++)
            o += snprintf(line + o, sizeof(line) - o, "%s=%ld ", g_slot[i].label, g_slot[i].calls);
        L("counts %s", line);
    }
}
BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) { DisableThreadLibraryCalls(inst);
        HANDLE h = CreateThread(NULL, 0, Run, NULL, 0, NULL); if (h) CloseHandle(h); }
    return TRUE;
}
