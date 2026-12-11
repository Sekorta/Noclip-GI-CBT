// recover_main.cpp - run MonoReviveDialog restart on Unity main thread by
// temporarily repointing the existing Time.get_deltaTime hook.
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define LOGPATH "recover_main.log"

typedef void* (*fn_domain_get)();
typedef const void** (*fn_domain_get_assemblies)(const void*, size_t*);
typedef void* (*fn_assembly_get_image)(const void*);
typedef void* (*fn_class_from_name)(void*, const char*, const char*);
typedef const char* (*fn_class_get_name)(void*);
typedef void* (*fn_class_get_method_from_name)(void*, const char*, int);
typedef void* (*fn_runtime_invoke)(const void*, void*, void**, void**);
typedef void* (*fn_thread_attach)(void*);
typedef void (*fn_runtime_class_init)(void*);
typedef void* (*fn_class_get_type)(void*);
typedef void* (*fn_type_get_object)(const void*);
typedef void* (*fn_object_get_class)(void*);
typedef void* (*fn_method_get_return_type)(const void*);
typedef void* (*fn_type_get_class_or_element_class)(const void*);

static FILE* g_log;
static void L(const char* fmt, ...) {
    if (!g_log) return;
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
}
static HMODULE g_mod;
static void *P_domain_get, *P_domain_get_assemblies, *P_assembly_get_image, *P_class_from_name,
    *P_class_get_name, *P_class_get_method_from_name, *P_runtime_invoke, *P_thread_attach,
    *P_runtime_class_init, *P_class_get_type, *P_type_get_object, *P_object_get_class,
    *P_method_get_return_type, *P_type_get_class_or_element_class;
#define RESOLVE(v, n) do { v = (void*)GetProcAddress(g_mod, n); if (!v) L("  !! missing %s", n); } while (0)

static void* g_target = NULL;     // Time.get_deltaTime methodPointer
static void* g_cave = NULL;       // our jmp trampoline
static volatile LONG g_done = 0;
static void* g_origHook = NULL;   // noclip Hook_deltaTime
static void* g_origRel = NULL;    // address the original E9 pointed to
static unsigned char g_origBytes[5];
static BOOL g_haveOrig = FALSE;

typedef float (__cdecl *fn_float)();
static fn_float g_callOrig = NULL;

static void DoRecover() {
    L("DoRecover on main thread tid=%lu", GetCurrentThreadId());
    g_mod = GetModuleHandleA("UserAssembly.dll");
    if (!g_mod) { L("no UserAssembly"); return; }
    RESOLVE(P_domain_get, "il2cpp_domain_get");
    RESOLVE(P_domain_get_assemblies, "il2cpp_domain_get_assemblies");
    RESOLVE(P_assembly_get_image, "il2cpp_assembly_get_image");
    RESOLVE(P_class_from_name, "il2cpp_class_from_name");
    RESOLVE(P_class_get_name, "il2cpp_class_get_name");
    RESOLVE(P_class_get_method_from_name, "il2cpp_class_get_method_from_name");
    RESOLVE(P_runtime_invoke, "il2cpp_runtime_invoke");
    RESOLVE(P_thread_attach, "il2cpp_thread_attach");
    RESOLVE(P_runtime_class_init, "il2cpp_runtime_class_init");
    RESOLVE(P_class_get_type, "il2cpp_class_get_type");
    RESOLVE(P_type_get_object, "il2cpp_type_get_object");
    RESOLVE(P_object_get_class, "il2cpp_object_get_class");
    RESOLVE(P_method_get_return_type, "il2cpp_method_get_return_type");
    RESOLVE(P_type_get_class_or_element_class, "il2cpp_type_get_class_or_element_class");

    void* dom = ((fn_domain_get)P_domain_get)();
    L("domain=%p", dom);
    if (!dom) return;
    ((fn_thread_attach)P_thread_attach)(dom);

    size_t n = 0;
    const void** asms = ((fn_domain_get_assemblies)P_domain_get_assemblies)(dom, &n);
    void* k = NULL, *objcls = NULL;
    for (size_t a = 0; a < n; a++) {
        void* img = asms[a] ? ((fn_assembly_get_image)P_assembly_get_image)(asms[a]) : NULL;
        if (!img) continue;
        if (!k) k = ((fn_class_from_name)P_class_from_name)(img, "MoleMole", "MonoReviveDialog");
        if (!objcls) objcls = ((fn_class_from_name)P_class_from_name)(img, "UnityEngine", "Object");
    }
    L("k=%p objcls=%p", k, objcls);
    if (!k || !objcls) return;
    ((fn_runtime_class_init)P_runtime_class_init)(k);

    void* ty = ((fn_class_get_type)P_class_get_type)(k);
    void* tyobj = ((fn_type_get_object)P_type_get_object)(ty);

    const char* finders[] = { "FindObjectsOfType", "FindObjectOfType", NULL };
    for (int fi = 0; finders[fi]; fi++) {
        void* m = ((fn_class_get_method_from_name)P_class_get_method_from_name)(objcls, finders[fi], 1);
        if (!m) continue;
        void* args[1]; args[0] = tyobj; void* exc = NULL;
        void* r = ((fn_runtime_invoke)P_runtime_invoke)(m, NULL, args, &exc);
        L("%s -> %p exc=%p", finders[fi], r, exc);
        if (!r) continue;
        uint32_t len = *(uint32_t*)((char*)r + 0x18);
        L("  length=%u", len);
        for (uint32_t i = 0; i < len && i < 4; i++) {
            void* inst = *(void**)((char*)r + 0x20 + i * 8);
            L("  inst[%u]=%p", i, inst);
            if (!inst) continue;
            void* m_getBtn = ((fn_class_get_method_from_name)P_class_get_method_from_name)(k, "get_restartButton", 0);
            if (!m_getBtn) { L("  no get_restartButton"); continue; }
            void* e2 = NULL;
            void* btn = ((fn_runtime_invoke)P_runtime_invoke)(m_getBtn, inst, NULL, &e2);
            L("  restartButton=%p exc=%p", btn, e2);
            if (!btn) continue;
            void* bcls = ((fn_object_get_class)P_object_get_class)(btn);
            void* m_onClick = bcls ? ((fn_class_get_method_from_name)P_class_get_method_from_name)(bcls, "get_onClick", 0) : NULL;
            L("  get_onClick=%p", m_onClick);
            if (!m_onClick) continue;
            e2 = NULL;
            void* ev = ((fn_runtime_invoke)P_runtime_invoke)(m_onClick, btn, NULL, &e2);
            L("  event=%p exc=%p", ev, e2);
            if (!ev) continue;
            void* ecls = ((fn_object_get_class)P_object_get_class)(ev);
            void* m_inv = ecls ? ((fn_class_get_method_from_name)P_class_get_method_from_name)(ecls, "Invoke", 0) : NULL;
            L("  event class=%s Invoke=%p", ecls ? ((fn_class_get_name)P_class_get_name)(ecls) : "?", m_inv);
            if (m_inv) { e2 = NULL; ((fn_runtime_invoke)P_runtime_invoke)(m_inv, ev, NULL, &e2); L("  invoked exc=%p", e2); }
        }
        break;
    }
}

static void RestoreOrig() {
    if (!g_target || !g_haveOrig) return;
    DWORD old = 0;
    if (VirtualProtect(g_target, 5, PAGE_EXECUTE_READWRITE, &old)) {
        memcpy(g_target, g_origBytes, 5);
        VirtualProtect(g_target, 5, old, &old);
        FlushInstructionCache(GetCurrentProcess(), g_target, 5);
        L("restored original deltaTime jump");
    }
}

extern "C" float __cdecl RecoverEntry() {
    if (InterlockedExchange(&g_done, 1) == 0) {
        __try { DoRecover(); } __except (EXCEPTION_EXECUTE_HANDLER) { L("DoRecover crashed 0x%08lX", GetExceptionCode()); }
        RestoreOrig();
    }
    return g_callOrig ? g_callOrig() : 0.016f;
}

static void* AllocNear(uintptr_t target, size_t size) {
    SYSTEM_INFO si; GetSystemInfo(&si);
    uintptr_t gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
    uintptr_t base = target & ~(gran - 1);
    for (int i = 1; i < 2000; i++) {
        void* p = VirtualAlloc((LPVOID)(base - (uintptr_t)i * gran), size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (p) return p;
    }
    for (int i = 1; i < 2000; i++) {
        void* p = VirtualAlloc((LPVOID)(base + (uintptr_t)i * gran), size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (p) return p;
    }
    return NULL;
}

static DWORD WINAPI Run(LPVOID) {
    g_log = fopen(LOGPATH, "w");
    if (!g_log) return 0;
    L("=== recover_main pid=%lu ===", GetCurrentProcessId());
    g_mod = GetModuleHandleA("UserAssembly.dll");
    if (!g_mod) { L("no UserAssembly"); return 0; }

    // find Time.get_deltaTime methodPointer
    typedef void* (*fn_dg)();
    typedef const void** (*fn_dga)(const void*, size_t*);
    typedef void* (*fn_agi)(const void*);
    typedef void* (*fn_cfn)(void*, const char*, const char*);
    typedef void* (*fn_mfn)(void*, const char*, int);
    fn_dg dg = (fn_dg)GetProcAddress(g_mod, "il2cpp_domain_get");
    fn_dga dga = (fn_dga)GetProcAddress(g_mod, "il2cpp_domain_get_assemblies");
    fn_agi agi = (fn_agi)GetProcAddress(g_mod, "il2cpp_assembly_get_image");
    fn_cfn cfn = (fn_cfn)GetProcAddress(g_mod, "il2cpp_class_from_name");
    fn_mfn mfn = (fn_mfn)GetProcAddress(g_mod, "il2cpp_class_get_method_from_name");
    typedef void (*fn_rci)(void*);
    fn_rci rci = (fn_rci)GetProcAddress(g_mod, "il2cpp_runtime_class_init");
    typedef void* (*fn_ta)(void*);
    fn_ta ta = (fn_ta)GetProcAddress(g_mod, "il2cpp_thread_attach");

    void* dom = NULL;
    for (int i = 0; i < 600 && !dom; i++) { dom = dg(); if (!dom) Sleep(100); }
    if (!dom) { L("no domain"); return 0; }
    ta(dom);

    size_t n = 0;
    const void** asms = dga(dom, &n);
    void* timecls = NULL;
    for (size_t a = 0; a < n && !timecls; a++) {
        void* img = asms[a] ? agi(asms[a]) : NULL;
        if (!img) continue;
        timecls = cfn(img, "UnityEngine", "Time");
    }
    L("Time cls=%p", timecls);
    if (!timecls) { L("no Time"); return 0; }
    rci(timecls);
    void* m = mfn(timecls, "get_deltaTime", 0);
    L("get_deltaTime methodInfo=%p", m);
    if (!m) { L("no deltaTime"); return 0; }
    void* fnptr = *(void**)m;
    L("Time.get_deltaTime fn=%p", fnptr);
    g_target = fnptr;

    // save current 5 bytes and the original E9 target
    memcpy(g_origBytes, fnptr, 5);
    g_haveOrig = TRUE;
    if (g_origBytes[0] == 0xE9) {
        int32_t rel = *(int32_t*)(g_origBytes + 1);
        g_origRel = (void*)((uintptr_t)fnptr + 5 + rel);
    }
    L("orig bytes: %02X %02X %02X %02X %02X -> rel=%p", g_origBytes[0], g_origBytes[1], g_origBytes[2], g_origBytes[3], g_origBytes[4], g_origRel);

    // resolve noclip Hook_deltaTime to chain to
    HMODULE nc = GetModuleHandleA("noclip_v8.dll");
    L("noclip_v8=%p", nc);
    if (nc) g_origHook = (void*)GetProcAddress(nc, "Hook_deltaTime");
    L("noclip Hook_deltaTime=%p", g_origHook);
    if (g_origHook) g_callOrig = (fn_float)g_origHook;
    else if (g_origRel && g_origBytes[0] == 0xE9) {
        // g_origRel is a cave trampoline (mov rax,addr; jmp rax); read the real target
        unsigned char* c = (unsigned char*)g_origRel;
        if (c[0] == 0x48 && c[1] == 0xB8) {
            void* real = *(void**)(c + 2);
            L("tramp target=%p", real);
            g_callOrig = (fn_float)real;
        }
    }
    L("chain target=%p", g_callOrig);

    // install our jump at Time.get_deltaTime
    g_cave = AllocNear((uintptr_t)fnptr, 0x1000);
    if (!g_cave) { L("no cave"); return 0; }
    unsigned char* c = (unsigned char*)g_cave;
    c[0] = 0x48; c[1] = 0xB8; *(void**)(c + 2) = (void*)&RecoverEntry; c[10] = 0xFF; c[11] = 0xE0;
    int64_t rel2 = (int64_t)g_cave - (int64_t)((uintptr_t)fnptr + 5);
    if (rel2 < INT32_MIN || rel2 > INT32_MAX) { L("rel out of range"); return 0; }
    unsigned char patch[5]; patch[0] = 0xE9; *(int32_t*)(patch + 1) = (int32_t)rel2;
    DWORD old = 0;
    VirtualProtect(fnptr, 5, PAGE_EXECUTE_READWRITE, &old);
    memcpy(fnptr, patch, 5);
    VirtualProtect(fnptr, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), fnptr, 5);
    L("installed recovery jump; waiting for main thread...");
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        HANDLE h = CreateThread(NULL, 0, Run, NULL, 0, NULL);
        if (h) CloseHandle(h);
    }
    return TRUE;
}
