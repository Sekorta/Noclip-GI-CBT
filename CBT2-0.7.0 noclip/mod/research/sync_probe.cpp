// sync_probe.cpp - read-only recon of the move-sync pipeline of
// CBT2-0.7.1.  Lists VCAnimatorMove / EntityCommonMoveTask methods and hooks
// the ones that look like they carry the position sent to the server.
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
typedef void* (*fn_class_get_parent)(void*);
typedef const char* (*fn_class_get_name)(void*);

#define MAXSLOT 20
struct Slot {
    void* target;
    void* cave;
    void* hookfn;
    unsigned char saved[5];
    volatile LONG busy;
    volatile LONG calls;
    volatile LONG logged;
    const char* label;
    int argc;
};
static Slot g_slot[MAXSLOT];
static int g_nslot;

static void WriteBytes(void* at, const unsigned char* b, size_t n) {
    DWORD old = 0;
    VirtualProtect(at, n, PAGE_EXECUTE_READWRITE, &old);
    memcpy(at, b, n);
    VirtualProtect(at, n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, n);
}

static void PatchJump(Slot* s) {
    unsigned char p[5];
    p[0] = 0xE9;
    *(int32_t*)(p + 1) = (int32_t)((uintptr_t)s->cave - ((uintptr_t)s->target + 5));
    WriteBytes(s->target, p, 5);
}

static int Install(Slot* s) {
    SYSTEM_INFO si; GetSystemInfo(&si);
    uintptr_t gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
    uintptr_t base = (uintptr_t)s->target & ~(uintptr_t)(gran - 1);
    s->cave = NULL;
    for (int i = 1; i < 4000 && !s->cave; i++) {
        uintptr_t a = base - (uintptr_t)i * gran;
        if (a < 0x10000) break;
        s->cave = VirtualAlloc((LPVOID)a, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    }
    for (int i = 1; i < 4000 && !s->cave; i++)
        s->cave = VirtualAlloc((LPVOID)(base + (uintptr_t)i * gran), 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!s->cave) { L("no cave for %s", s->label); return 0; }
    unsigned char* c = (unsigned char*)s->cave;
    c[0] = 0x48; c[1] = 0xB8; *(void**)(c + 2) = s->hookfn; c[10] = 0xFF; c[11] = 0xE0;
    memcpy(s->saved, s->target, 5);
    PatchJump(s);
    L("hook %-28s argc=%d target=%p cave=%p", s->label, s->argc, s->target, s->cave);
    return 1;
}

static void CallOrig(Slot* s, void* a0, void* a1, void* a2, void* a3, void* a4, void* a5) {
    if (InterlockedCompareExchange(&s->busy, 1, 0) != 0) return;
    WriteBytes(s->target, s->saved, 5);
    ((void(*)(void*, void*, void*, void*, void*, void*))s->target)(a0, a1, a2, a3, a4, a5);
    PatchJump(s);
    InterlockedExchange(&s->busy, 0);
}

static int Readable(const void* p, size_t n) {
    if (!p || (uintptr_t)p < 0x10000) return 0;
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery(p, &mbi, sizeof(mbi))) return 0;
    if (mbi.State != MEM_COMMIT) return 0;
    if (mbi.Protect & PAGE_NOACCESS || mbi.Protect & PAGE_GUARD) return 0;
    uintptr_t end = (uintptr_t)p + n;
    uintptr_t rend = (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
    return end <= rend;
}

static void DumpPtr(const char* tag, const void* p, int bytes) {
    if (!Readable(p, bytes)) { L("  %s %p not readable", tag, p); return; }
    const unsigned char* b = (const unsigned char*)p;
    char line[512]; int o = 0;
    for (int i = 0; i < bytes && o < (int)sizeof(line) - 8; i++) {
        o += snprintf(line + o, sizeof(line) - o, "%02x", b[i]);
        if ((i & 3) == 3) line[o++] = ' ';
        line[o] = 0;
    }
    L("  %s %p: %s", tag, p, line);
    int n = bytes / 4;
    for (int i = 0; i + 2 < n; i += 3) {
        float x = ((const float*)b)[i], y = ((const float*)b)[i + 1], z = ((const float*)b)[i + 2];
        if (x > -100000 && x < 100000 && y > -100000 && y < 100000 && z > -100000 && z < 100000 &&
            (x != 0 || y != 0 || z != 0)) {
            L("    f[%02d] %.2f %.2f %.2f", i * 4, x, y, z);
        }
    }
}

static void Common(int idx, void* a0, void* a1, void* a2, void* a3, void* a4, void* a5) {
    Slot* s = &g_slot[idx];
    LONG n = InterlockedIncrement(&s->calls);
    LONG shown = InterlockedCompareExchange(&s->logged, 0, 0);
    if (n <= 8 || (n % 200) == 0) {
        L("%s #%ld a0=%p a1=%p a2=%p a3=%p a4=%p a5=%p", s->label, n, a0, a1, a2, a3, a4, a5);
        if (shown < 3) {
            InterlockedIncrement(&s->logged);
            L("  {");
            DumpPtr("a0", a0, 0x80);
            DumpPtr("a1", a1, 0x80);
            DumpPtr("a2", a2, 0x80);
            DumpPtr("a3", a3, 0x80);
            L("  }");
        }
    }
    CallOrig(s, a0, a1, a2, a3, a4, a5);
}

#define MKH(N) static void Hk##N(void* a0, void* a1, void* a2, void* a3, void* a4, void* a5) \
    { Common(N, a0, a1, a2, a3, a4, a5); }
MKH(0) MKH(1) MKH(2) MKH(3) MKH(4) MKH(5) MKH(6) MKH(7) MKH(8) MKH(9)
MKH(10) MKH(11) MKH(12) MKH(13) MKH(14) MKH(15) MKH(16) MKH(17) MKH(18) MKH(19)
static void* g_hooks[MAXSLOT] = { (void*)&Hk0,(void*)&Hk1,(void*)&Hk2,(void*)&Hk3,(void*)&Hk4,
    (void*)&Hk5,(void*)&Hk6,(void*)&Hk7,(void*)&Hk8,(void*)&Hk9,(void*)&Hk10,(void*)&Hk11,
    (void*)&Hk12,(void*)&Hk13,(void*)&Hk14,(void*)&Hk15,(void*)&Hk16,(void*)&Hk17,
    (void*)&Hk18,(void*)&Hk19 };

static void* g_img;
static fn_class_from_name g_cfn;
static fn_class_get_methods g_gm;
static fn_method_get_name g_nm;
static fn_method_get_param_count g_pc;
static fn_method_get_param g_pm;
static fn_type_get_name g_tn;

static void* Cls(const char* name) {
    void* k = g_cfn(g_img, "MoleMole", name);
    if (!k) k = g_cfn(g_img, "", name);
    return k;
}

static int HookName(const char* cls, const char* meth) {
    void* k = Cls(cls);
    if (!k) { L("class %s not found", cls); return 0; }
    void* it = NULL;
    for (;;) {
        void* m = g_gm(k, &it);
        if (!m) break;
        const char* nm = g_nm(m);
        if (!nm || strcmp(nm, meth) != 0) continue;
        int argc = (int)g_pc(m);
        char sig[512]; int o = 0;
        sig[0] = 0;
        for (int i = 0; i < argc && o < (int)sizeof(sig) - 80; i++) {
            void* t = g_pm(m, i);
            const char* tn = t ? g_tn(t) : NULL;
            o += snprintf(sig + o, sizeof(sig) - o, "%s%s", i ? "," : "", tn ? tn : "?");
        }
        L("method %s.%s argc=%d (%s) fn=%p", cls, meth, argc, sig, *(void**)m);
        if (g_nslot >= MAXSLOT) return 0;
        Slot* s = &g_slot[g_nslot];
        s->label = meth; s->argc = argc; s->target = *(void**)m; s->hookfn = g_hooks[g_nslot];
        int ok = Install(s);
        g_nslot++;
        return ok;
    }
    L("method %s.%s not found", cls, meth);
    return 0;
}

static DWORD WINAPI Run(LPVOID) {
    InitializeCriticalSection(&g_cs);
    char path[MAX_PATH];
    DWORD n = GetEnvironmentVariableA("TEMP", path, MAX_PATH);
    if (!n) n = GetTempPathA(MAX_PATH, path);
    strncat(path, "\\opencode\\sync_probe.log", MAX_PATH - strlen(path) - 1);
    g_log = fopen(path, "w");
    if (!g_log) return 0;
    L("=== sync_probe pid=%lu ===", GetCurrentProcessId());
    HMODULE mod = GetModuleHandleA("UserAssembly.dll");
    if (!mod) { L("no UserAssembly"); return 0; }
    fn_domain_get dg = (fn_domain_get)GetProcAddress(mod, "il2cpp_domain_get");
    fn_domain_get_assemblies dga = (fn_domain_get_assemblies)GetProcAddress(mod, "il2cpp_domain_get_assemblies");
    fn_assembly_get_image agi = (fn_assembly_get_image)GetProcAddress(mod, "il2cpp_assembly_get_image");
    g_cfn = (fn_class_from_name)GetProcAddress(mod, "il2cpp_class_from_name");
    fn_thread_attach ta = (fn_thread_attach)GetProcAddress(mod, "il2cpp_thread_attach");
    g_gm = (fn_class_get_methods)GetProcAddress(mod, "il2cpp_class_get_methods");
    g_pc = (fn_method_get_param_count)GetProcAddress(mod, "il2cpp_method_get_param_count");
    g_pm = (fn_method_get_param)GetProcAddress(mod, "il2cpp_method_get_param");
    g_tn = (fn_type_get_name)GetProcAddress(mod, "il2cpp_type_get_name");
    g_nm = (fn_method_get_name)GetProcAddress(mod, "il2cpp_method_get_name");

    void* dom = NULL;
    for (int i = 0; i < 900 && !dom; i++) { dom = dg(); if (!dom) Sleep(200); }
    if (!dom) { L("no domain"); return 0; }
    ta(dom);
    size_t na = 0;
    const void** asms = dga(dom, &na);
    for (size_t a = 0; a < na && !g_img; a++) {
        void* im = asms[a] ? agi(asms[a]) : NULL;
        if (im && g_cfn(im, "MoleMole", "GlobalActor")) g_img = im;
    }
    if (!g_img) { L("no image"); return 0; }

    static const char* classes[] = { "VCAnimatorMove", "EntityCommonMoveTask", "MoveSyncTask",
        "SyncMoveFirstEnterSyncTask", "CombatSyncTask", "EntityCommonMoveData", "BaseActor",
        "Scene", "EntityManager", "SocketMgr", NULL };
    for (int i = 0; classes[i]; i++) L("class %-28s %p", classes[i], Cls(classes[i]));

    HookName("VCAnimatorMove", "SyncLateTick");
    HookName("VCAnimatorMove", "ProcessCurrentMoveTask");
    HookName("VCAnimatorMove", "TryInitialSyncMove");
    HookName("VCAnimatorMove", "CreateSyncTaskByTimeInterval");
    HookName("VCAnimatorMove", "CheckCanSyncMoveFirstEnter");
    HookName("VCAnimatorMove", "GetCurrentSyncMotionState");
    HookName("VCAnimatorMove", "CollectAnimatorMoveInfo");
    HookName("VCAnimatorMove", "ExecuteAnimatorMoveSync");
    HookName("VCAnimatorMove", "FlushAnimatorMove");
    HookName("VCAnimatorMove", "FlushMove");
    HookName("VCAnimatorMove", "FlushTransformMove");
    HookName("VCAnimatorMove", "FlushRigidbodyMove");
    HookName("EntityCommonMoveTask", "CollectAnimatorMoveInfo");
    HookName("EntityCommonMoveTask", "ExecuteAnimatorMoveSync");
    HookName("EntityCommonMoveTask", "FlushAnimatorMove");
    L("=== hooks live (%d) ===", g_nslot);
    for (;;) {
        Sleep(3000);
        char line[1024]; int o = 0; line[0] = 0;
        for (int i = 0; i < g_nslot; i++)
            o += snprintf(line + o, sizeof(line) - o, "%s=%ld ", g_slot[i].label, g_slot[i].calls);
        L("counts %s", line);
    }
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        HANDLE h = CreateThread(NULL, 0, Run, NULL, 0, NULL);
        if (h) CloseHandle(h);
    }
    return TRUE;
}
