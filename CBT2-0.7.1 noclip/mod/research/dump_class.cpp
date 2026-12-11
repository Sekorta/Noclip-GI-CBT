// dump_class.cpp - resolve classes by name through managed reflection (works
// even when il2cpp_class_from_name misses them) and dump fields with offsets
// plus methods with parameter types, walking up the parent chain.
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
typedef void* (*fn_dg)();
typedef const void** (*fn_dga)(const void*, size_t*);
typedef void* (*fn_agi)(const void*);
typedef void* (*fn_cfn)(void*, const char*, const char*);
typedef void* (*fn_ta)(void*);
typedef void* (*fn_mfn)(void*, const char*, int);
typedef void* (*fn_inv)(void*, void*, void**, void**);
typedef int (*fn_alen)(void*);
typedef void* (*fn_cfst)(void*);
typedef const char* (*fn_cname)(void*);
typedef const char* (*fn_cns)(void*);
typedef void* (*fn_cfp)(void*);
typedef void* (*fn_gf)(void*, void**);
typedef const char* (*fn_fn)(void*);
typedef size_t (*fn_fo)(void*);
typedef void* (*fn_ft)(void*);
typedef void* (*fn_tn)(void*);
typedef void* (*fn_gm)(void*, void**);
typedef const char* (*fn_mn)(void*);
typedef uint32_t (*fn_pc)(void*);
typedef void* (*fn_pp)(void*, uint32_t);
typedef const char* (*fn_pn)(void*);

static fn_gf gf;
static fn_fn fname;
static fn_fo foff;
static fn_ft ftype;
static fn_gm gm;
static fn_mn mname;
static fn_pc mpc;
static fn_pp mparam;
static fn_pn pname;
static fn_cfp cfp;
static fn_cname cname;
static fn_cns cns;

static void DumpClass(void* k, const char* tag) {
    const char* ns = cns(k);
    const char* nm = cname(k);
    void* parent = cfp ? cfp(k) : NULL;
    L("== %s %s%s%s class=%p parent=%p", tag, ns && ns[0] ? ns : "", (ns && ns[0]) ? "." : "",
      nm ? nm : "?", k, parent);
    void* it = NULL;
    for (;;) {
        void* f = gf(k, &it);
        if (!f) break;
        void* ft = ftype(f);
        const char* tn = ft ? (const char*)cname(ft) : "?";
        const char* fns = ft ? cns(ft) : "";
        L("  f %-40s off=0x%x type=%s%s%s", fname(f) ? fname(f) : "?",
          (unsigned)foff(f), fns && fns[0] ? fns : "", (fns && fns[0]) ? "." : "", tn ? tn : "?");
    }
    it = NULL;
    for (;;) {
        void* m = gm(k, &it);
        if (!m) break;
        uint32_t n = mpc(m);
        char params[512]; int o = 0; params[0] = 0;
        for (uint32_t i = 0; i < n && o < 400; i++) {
            void* pt = mparam(m, i);
            const char* pn = pt ? pname(pt) : "?";
            const char* pns = pt ? cns(pt) : "";
            o += snprintf(params + o, sizeof(params) - o, "%s%s%s%s", i ? ", " : "",
                          pns && pns[0] ? pns : "", (pns && pns[0]) ? "." : "", pn ? pn : "?");
        }
        L("  m %-40s argc=%u (%s) fn=%p", mname(m) ? mname(m) : "?", n, params, *(void**)m);
    }
}

static DWORD WINAPI Run(LPVOID) {
    InitializeCriticalSection(&g_cs);
    char path[MAX_PATH];
    if (!GetEnvironmentVariableA("TEMP", path, MAX_PATH)) GetTempPathA(MAX_PATH, path);
    strncat(path, "\\opencode\\dump_class.log", MAX_PATH - strlen(path) - 1);
    g_log = fopen(path, "w");
    if (!g_log) return 0;
    L("=== dump_class pid=%lu ===", GetCurrentProcessId());
    HMODULE mod = GetModuleHandleA("UserAssembly.dll");
    if (!mod) return 0;
    fn_dg dg = (fn_dg)GetProcAddress(mod, "il2cpp_domain_get");
    fn_dga dga = (fn_dga)GetProcAddress(mod, "il2cpp_domain_get_assemblies");
    fn_agi agi = (fn_agi)GetProcAddress(mod, "il2cpp_assembly_get_image");
    fn_cfn cfn = (fn_cfn)GetProcAddress(mod, "il2cpp_class_from_name");
    fn_ta ta = (fn_ta)GetProcAddress(mod, "il2cpp_thread_attach");
    fn_mfn mfn = (fn_mfn)GetProcAddress(mod, "il2cpp_class_get_method_from_name");
    fn_inv inv = (fn_inv)GetProcAddress(mod, "il2cpp_runtime_invoke");
    fn_alen alen = (fn_alen)GetProcAddress(mod, "il2cpp_array_length");
    fn_cfst cfst = (fn_cfst)GetProcAddress(mod, "il2cpp_class_from_system_type");
    cname = (fn_cname)GetProcAddress(mod, "il2cpp_class_get_name");
    cns = (fn_cns)GetProcAddress(mod, "il2cpp_class_get_namespace");
    cfp = (fn_cfp)GetProcAddress(mod, "il2cpp_class_get_parent");
    gf = (fn_gf)GetProcAddress(mod, "il2cpp_class_get_fields");
    fname = (fn_fn)GetProcAddress(mod, "il2cpp_field_get_name");
    foff = (fn_fo)GetProcAddress(mod, "il2cpp_field_get_offset");
    ftype = (fn_ft)GetProcAddress(mod, "il2cpp_field_get_type");
    gm = (fn_gm)GetProcAddress(mod, "il2cpp_class_get_methods");
    mname = (fn_mn)GetProcAddress(mod, "il2cpp_method_get_name");
    mpc = (fn_pc)GetProcAddress(mod, "il2cpp_method_get_param_count");
    mparam = (fn_pp)GetProcAddress(mod, "il2cpp_method_get_param");
    pname = (fn_pn)GetProcAddress(mod, "il2cpp_type_get_name");
    void* dom = NULL;
    for (int i = 0; i < 900 && !dom; i++) { dom = dg(); if (!dom) Sleep(200); }
    if (!dom) return 0;
    ta(dom);
    size_t na = 0; const void** asms = dga(dom, &na);
    void* mscor = NULL;
    for (size_t a = 0; a < na && !mscor; a++) {
        void* im = asms[a] ? agi(asms[a]) : NULL;
        if (im && cfn(im, "System", "String")) mscor = im;
    }
    void* appdomain = cfn(mscor, "System", "AppDomain");
    void* assembly = cfn(mscor, "System.Reflection", "Assembly");
    void* m_current = mfn(appdomain, "get_CurrentDomain", 0);
    void* m_getasms = mfn(appdomain, "GetAssemblies", 0);
    void* m_gettypes = mfn(assembly, "GetTypes", 0);
    void* exc = NULL;
    void* domobj = inv(m_current, NULL, NULL, &exc);
    void* arr = domobj ? inv(m_getasms, domobj, NULL, &exc) : NULL;
    int an = alen(arr);
    void** vec = (void**)((unsigned char*)arr + 0x20);
    static const char* want[4] = { "VCHumanoidMoveData", "VCHumanoidMove", "VCAnimatorMove", "MoveSyncTask" };
    int found[4] = { 0, 0, 0, 0 };
    for (int i = 0; i < an; i++) {
        exc = NULL;
        void* ts = inv(m_gettypes, vec[i], NULL, &exc);
        if (!ts) continue;
        int tn = alen(ts);
        void** tv = (void**)((unsigned char*)ts + 0x20);
        for (int j = 0; j < tn; j++) {
            if (!tv[j]) continue;
            void* k = cfst(tv[j]);
            if (!k) continue;
            const char* nm = cname(k);
            for (int w = 0; w < 4; w++) {
                if (found[w] || !nm || strcmp(nm, want[w]) != 0) continue;
                found[w] = 1;
                DumpClass(k, want[w]);
                void* p = cfp ? cfp(k) : NULL;
                for (int d = 0; p && d < 2; d++) { DumpClass(p, "parent"); p = cfp ? cfp(p) : NULL; }
            }
        }
    }
    L("=== done ===");
    return 0;
}
BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) { DisableThreadLibraryCalls(inst);
        HANDLE h = CreateThread(NULL, 0, Run, NULL, 0, NULL); if (h) CloseHandle(h); }
    return TRUE;
}
