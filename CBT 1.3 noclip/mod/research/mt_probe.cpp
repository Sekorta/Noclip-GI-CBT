// mt_probe.cpp - run on Unity main thread via a temporary Time.get_deltaTime
// hook: find BaseActor instances, dump entity HP-ish fields and component names.
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define LOGPATH "mt_probe.log"

typedef void* (*fn_domain_get)();
typedef const void** (*fn_domain_get_assemblies)(const void*, size_t*);
typedef void* (*fn_assembly_get_image)(const void*);
typedef const char* (*fn_image_get_name)(void*);
typedef void* (*fn_class_from_name)(void*, const char*, const char*);
typedef const char* (*fn_class_get_name)(void*);
typedef void* (*fn_class_get_parent)(void*);
typedef void* (*fn_class_get_method_from_name)(void*, const char*, int);
typedef void* (*fn_runtime_invoke)(const void*, void*, void**, void**);
typedef void* (*fn_thread_attach)(void*);
typedef void (*fn_runtime_class_init)(void*);
typedef void* (*fn_class_get_type)(void*);
typedef void* (*fn_type_get_object)(const void*);
typedef void* (*fn_object_get_class)(void*);
typedef void* (*fn_method_get_return_type)(const void*);
typedef void* (*fn_type_get_class_or_element_class)(const void*);
typedef void* (*fn_class_get_fields)(void*, void**);
typedef const char* (*fn_field_get_name)(const void*);
typedef void* (*fn_field_get_type)(const void*);
typedef int32_t (*fn_field_get_offset)(const void*);
typedef const char* (*fn_type_get_name)(const void);
typedef int32_t (*fn_string_length)(void*);
typedef uint16_t* (*fn_string_chars)(void*);

static FILE* g_log;
static void L(const char* fmt, ...) {
    if (!g_log) return;
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
}
static HMODULE g_mod;
static void *P_domain_get, *P_domain_get_assemblies, *P_assembly_get_image, *P_image_get_name,
    *P_class_from_name, *P_class_get_name, *P_class_get_parent, *P_class_get_method_from_name,
    *P_runtime_invoke, *P_thread_attach, *P_runtime_class_init, *P_class_get_type,
    *P_type_get_object, *P_object_get_class, *P_method_get_return_type,
    *P_type_get_class_or_element_class, *P_class_get_fields, *P_field_get_name,
    *P_field_get_type, *P_field_get_offset, *P_type_get_name, *P_string_length, *P_string_chars;
#define RESOLVE(v, n) do { v = (void*)GetProcAddress(g_mod, n); if (!v) L("  !! missing %s", n); } while (0)

static void* g_target = NULL;
static volatile LONG g_done = 0;
static unsigned char g_origBytes[5];
typedef float (__cdecl *fn_float)();
static fn_float g_callOrig = NULL;

static void DumpFieldValues(void* cls, void* obj, const char* tag) {
    if (!cls || !obj) return;
    char* base = (char*)obj;
    int depth = 0;
    for (void* k = cls; k && depth < 8; k = ((fn_class_get_parent)P_class_get_parent)(k), depth++) {
        void* it = NULL; void* f;
        while ((f = ((fn_class_get_fields)P_class_get_fields)(k, &it))) {
            const char* fn = ((fn_field_get_name)P_field_get_name)(f);
            void* ft = ((fn_field_get_type)P_field_get_type)(f);
            const char* tn = ft ? ((fn_type_get_name)P_type_get_name)(ft) : "?";
            int off = ((fn_field_get_offset)P_field_get_offset)(f);
            if (!fn || !tn) continue;
            if (!strcmp(tn, "System.UInt32")) L("  [%s] U32 %-28s off=%4d = %lu", tag, fn, off, *(uint32_t*)(base + off));
            else if (!strcmp(tn, "System.Int32")) L("  [%s] I32 %-28s off=%4d = %ld", tag, fn, off, *(int32_t*)(base + off));
            else if (!strcmp(tn, "System.Single")) L("  [%s] F32 %-28s off=%4d = %.3f", tag, fn, off, *(float*)(base + off));
            else if (!strcmp(tn, "System.Boolean")) L("  [%s] BOL %-28s off=%4d = %d", tag, fn, off, *(uint8_t*)(base + off));
        }
    }
}

static void DoProbe() {
    L("DoProbe on main thread tid=%lu", GetCurrentThreadId());
    g_mod = GetModuleHandleA("UserAssembly.dll");
    if (!g_mod) { L("no UserAssembly"); return; }
    RESOLVE(P_domain_get, "il2cpp_domain_get");
    RESOLVE(P_domain_get_assemblies, "il2cpp_domain_get_assemblies");
    RESOLVE(P_assembly_get_image, "il2cpp_assembly_get_image");
    RESOLVE(P_image_get_name, "il2cpp_image_get_name");
    RESOLVE(P_class_from_name, "il2cpp_class_from_name");
    RESOLVE(P_class_get_name, "il2cpp_class_get_name");
    RESOLVE(P_class_get_parent, "il2cpp_class_get_parent");
    RESOLVE(P_class_get_method_from_name, "il2cpp_class_get_method_from_name");
    RESOLVE(P_runtime_invoke, "il2cpp_runtime_invoke");
    RESOLVE(P_thread_attach, "il2cpp_thread_attach");
    RESOLVE(P_runtime_class_init, "il2cpp_runtime_class_init");
    RESOLVE(P_class_get_type, "il2cpp_class_get_type");
    RESOLVE(P_type_get_object, "il2cpp_type_get_object");
    RESOLVE(P_object_get_class, "il2cpp_object_get_class");
    RESOLVE(P_method_get_return_type, "il2cpp_method_get_return_type");
    RESOLVE(P_type_get_class_or_element_class, "il2cpp_type_get_class_or_element_class");
    RESOLVE(P_class_get_fields, "il2cpp_class_get_fields");
    RESOLVE(P_field_get_name, "il2cpp_field_get_name");
    RESOLVE(P_field_get_type, "il2cpp_field_get_type");
    RESOLVE(P_field_get_offset, "il2cpp_field_get_offset");
    RESOLVE(P_type_get_name, "il2cpp_type_get_name");
    RESOLVE(P_string_length, "il2cpp_string_length");
    RESOLVE(P_string_chars, "il2cpp_string_chars");

    void* dom = ((fn_domain_get)P_domain_get)();
    if (!dom) { L("no domain"); return; }
    ((fn_thread_attach)P_thread_attach)(dom);

    size_t n = 0;
    const void** asms = ((fn_domain_get_assemblies)P_domain_get_assemblies)(dom, &n);
    void* acs = NULL, *objcls = NULL, *rbcls = NULL, *compcls = NULL;
    for (size_t a = 0; a < n; a++) {
        void* img = asms[a] ? ((fn_assembly_get_image)P_assembly_get_image)(asms[a]) : NULL;
        if (!img) continue;
        const char* inm = ((fn_image_get_name)P_image_get_name)(img);
        if (inm && !strcmp(inm, "Assembly-CSharp.dll")) acs = img;
        if (!objcls) objcls = ((fn_class_from_name)P_class_from_name)(img, "UnityEngine", "Object");
        if (!rbcls) rbcls = ((fn_class_from_name)P_class_from_name)(img, "UnityEngine", "Rigidbody");
        if (!compcls) compcls = ((fn_class_from_name)P_class_from_name)(img, "UnityEngine", "Component");
    }
    if (!acs || !objcls) { L("no acs/objcls"); return; }
    L("Rigidbody=%p objcls=%p", rbcls, objcls);

    void* m_getname = ((fn_class_get_method_from_name)P_class_get_method_from_name)(objcls, "get_name", 0);
    void* m_find_all = ((fn_class_get_method_from_name)P_class_get_method_from_name)(objcls, "FindObjectsOfType", 1);

    // find all Rigidbodies via FindObjectsOfType(Rigidbody)
    void* tyobj = ((fn_type_get_object)P_type_get_object)(((fn_class_get_type)P_class_get_type)(rbcls));
    void* args[1]; args[0] = tyobj; void* exc = NULL;
    void* arr = ((fn_runtime_invoke)P_runtime_invoke)(m_find_all, NULL, args, &exc);
    L("rb arr=%p exc=%p", arr, exc);
    if (!arr) { L("=== done ==="); return; }
    uint32_t len = *(uint32_t*)((char*)arr + 0x18);
    L("rb count=%u", len);

    L("Component=%p", compcls);

    for (uint32_t i = 0; i < len && i < 60; i++) {
        void* inst = *(void**)((char*)arr + 0x20 + i * 8);
        if (!inst) continue;
        char nm[128] = "?";
        if (m_getname) {
            void* e2 = NULL;
            void* s = ((fn_runtime_invoke)P_runtime_invoke)(m_getname, inst, NULL, &e2);
            if (s && P_string_length && P_string_chars) {
                int32_t sl = ((fn_string_length)P_string_length)(s);
                uint16_t* ch = ((fn_string_chars)P_string_chars)(s);
                if (ch) { int w = 0; for (; w < sl && w < 100; w++) nm[w] = (char)(ch[w] & 0xFF); nm[w] = 0; }
            }
        }
        L("  rb[%u] %p name=[%s]", i, inst, nm);
        int isAvatar = 0;
        for (int q = 0; nm[q]; q++) if (!strncmp(nm + q, "Avatar", 6)) { isAvatar = 1; break; }
        if (!isAvatar) continue;
        L("=== rb[%u] %p name=%s", i, inst, nm);

        // get_gameObject
        void* rcls = ((fn_object_get_class)P_object_get_class)(inst);
        void* m_go = ((fn_class_get_method_from_name)P_class_get_method_from_name)(rcls, "get_gameObject", 0);
        if (!m_go) { L("  no get_gameObject"); continue; }
        void* e2 = NULL;
        void* go = ((fn_runtime_invoke)P_runtime_invoke)(m_go, inst, NULL, &e2);
        L("  go=%p exc=%p", go, e2);
        if (!go) continue;
        void* gcls = ((fn_object_get_class)P_object_get_class)(go);
        void* m_gc = ((fn_class_get_method_from_name)P_class_get_method_from_name)(gcls, "GetComponents", 1);
        if (!m_gc) m_gc = ((fn_class_get_method_from_name)P_class_get_method_from_name)(gcls, "GetComponentsInternal", 1);
        L("  GetComponents=%p", m_gc);
        if (!m_gc) continue;
        void* cty = ((fn_type_get_object)P_type_get_object)(((fn_class_get_type)P_class_get_type)(compcls));
        void* cargs[1]; cargs[0] = cty; void* cexc = NULL;
        void* carr = ((fn_runtime_invoke)P_runtime_invoke)(m_gc, go, cargs, &cexc);
        L("  comps arr=%p exc=%p", carr, cexc);
        if (!carr) continue;
        uint32_t clen = *(uint32_t*)((char*)carr + 0x18);
        L("  comps count=%u", clen);
        for (uint32_t j = 0; j < clen && j < 200; j++) {
            void* c = *(void**)((char*)carr + 0x20 + j * 8);
            if (!c) continue;
            void* cc = ((fn_object_get_class)P_object_get_class)(c);
            const char* cn = cc ? ((fn_class_get_name)P_class_get_name)(cc) : "?";
            L("    comp[%u] %p %s", j, c, cn);
        }
    }
    L("=== done ===");
}

extern "C" float __cdecl ProbeEntry() {
    if (InterlockedExchange(&g_done, 1) == 0) {
        __try { DoProbe(); } __except (EXCEPTION_EXECUTE_HANDLER) { L("DoProbe crashed 0x%08lX", GetExceptionCode()); }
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
    L("=== mt_probe pid=%lu ===", GetCurrentProcessId());
    g_mod = GetModuleHandleA("UserAssembly.dll");
    if (!g_mod) return 0;

    typedef void* (*fn_dg)();
    typedef const void** (*fn_dga)(const void*, size_t*);
    typedef void* (*fn_agi)(const void*);
    typedef void* (*fn_cfn)(void*, const char*, const char*);
    typedef void* (*fn_mfn)(void*, const char*, int);
    typedef void (*fn_rci)(void*);
    typedef void* (*fn_ta)(void*);
    fn_dg dg = (fn_dg)GetProcAddress(g_mod, "il2cpp_domain_get");
    fn_dga dga = (fn_dga)GetProcAddress(g_mod, "il2cpp_domain_get_assemblies");
    fn_agi agi = (fn_agi)GetProcAddress(g_mod, "il2cpp_assembly_get_image");
    fn_cfn cfn = (fn_cfn)GetProcAddress(g_mod, "il2cpp_class_from_name");
    fn_mfn mfn = (fn_mfn)GetProcAddress(g_mod, "il2cpp_class_get_method_from_name");
    fn_rci rci = (fn_rci)GetProcAddress(g_mod, "il2cpp_runtime_class_init");
    fn_ta ta = (fn_ta)GetProcAddress(g_mod, "il2cpp_thread_attach");

    void* dom = NULL;
    for (int i = 0; i < 900 && !dom; i++) { dom = dg(); if (!dom) Sleep(200); }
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
    if (!timecls) { L("no Time"); return 0; }
    rci(timecls);
    void* m = mfn(timecls, "get_deltaTime", 0);
    if (!m) { L("no deltaTime"); return 0; }
    void* fnptr = *(void**)m;
    g_target = fnptr;
    memcpy(g_origBytes, fnptr, 5);
    L("deltaTime fn=%p bytes %02X %02X %02X %02X %02X", fnptr,
      g_origBytes[0], g_origBytes[1], g_origBytes[2], g_origBytes[3], g_origBytes[4]);
    if (g_origBytes[0] == 0xE9) {
        int32_t rel = *(int32_t*)(g_origBytes + 1);
        void* cave = (void*)((uintptr_t)fnptr + 5 + rel);
        if (((unsigned char*)cave)[0] == 0x48 && ((unsigned char*)cave)[1] == 0xB8)
            g_callOrig = (fn_float)*(void**)((char*)cave + 2);
        L("cave=%p chain=%p", cave, g_callOrig);
    }
    if (!g_callOrig) { L("nothing to chain to -> aborting"); return 0; }

    void* cave2 = AllocNear((uintptr_t)fnptr, 0x1000);
    if (!cave2) { L("no cave"); return 0; }
    unsigned char* c = (unsigned char*)cave2;
    c[0] = 0x48; c[1] = 0xB8; *(void**)(c + 2) = (void*)&ProbeEntry; c[10] = 0xFF; c[11] = 0xE0;
    int64_t rel2 = (int64_t)cave2 - (int64_t)((uintptr_t)fnptr + 5);
    unsigned char patch[5]; patch[0] = 0xE9; *(int32_t*)(patch + 1) = (int32_t)rel2;
    DWORD old = 0;
    VirtualProtect(fnptr, 5, PAGE_EXECUTE_READWRITE, &old);
    memcpy(fnptr, patch, 5);
    VirtualProtect(fnptr, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), fnptr, 5);
    L("probe jump installed");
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


