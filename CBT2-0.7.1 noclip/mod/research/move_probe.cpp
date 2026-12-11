// move_probe.cpp - read-only recon: dump MoveSyncTask and the classes it
// references, so we can find where the client keeps the position that goes
// into SceneEntitiesMovesReq.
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
typedef const char* (*fn_class_get_name)(void*);
typedef const char* (*fn_class_get_namespace)(void*);
typedef void* (*fn_class_get_parent)(void*);
typedef void* (*fn_class_get_fields)(void*, void**);
typedef const char* (*fn_field_get_name)(const void*);
typedef void* (*fn_field_get_type)(const void*);
typedef size_t (*fn_field_get_offset)(const void*);
typedef void* (*fn_type_get_class_or_element_class)(const void*);
typedef void* (*fn_method_get_return_type)(const void*);
typedef size_t (*fn_class_instance_size)(void*);
typedef size_t (*fn_image_get_class_count)(const void*);
typedef void* (*fn_image_get_class)(const void*, size_t);

static fn_class_get_methods gm;
static fn_method_get_name mn;
static fn_method_get_param_count pc;
static fn_method_get_param pm;
static fn_type_get_name tn;
static fn_class_get_name gn;
static fn_class_get_namespace gns;
static fn_class_get_parent gpar;
static fn_class_get_fields gf;
static fn_field_get_name fname;
static fn_field_get_type ftype;
static fn_field_get_offset foff;
static fn_type_get_class_or_element_class tcls;
static fn_method_get_return_type mrt;
static fn_class_instance_size csize;

static void DumpClass(void* k, int depth);

static void DumpFields(void* k, int depth) {
    void* it = NULL;
    for (;;) {
        void* f = gf(k, &it);
        if (!f) break;
        const char* fn = fname(f);
        void* ft = ftype(f);
        const char* ttn = ft ? tn(ft) : "?";
        size_t off = foff ? foff(f) : 0;
        void* fc = ft ? tcls(ft) : NULL;
        L("  field %-36s off=0x%03llx type=%s class=%p", fn ? fn : "?", (unsigned long long)off, ttn ? ttn : "?", fc);
        if (fc && depth > 0) {
            __try { DumpClass(fc, depth - 1); }
            __except (EXCEPTION_EXECUTE_HANDLER) { L("  !! exception in field class %p", fc); }
        }
    }
}

static void DumpMethods(void* k) {
    void* it = NULL;
    int n = 0;
    for (;;) {
        void* m = gm(k, &it);
        if (!m) break;
        if (++n > 400) break;
        const char* name = mn(m);
        uint32_t c = pc(m);
        char sig[800];
        int o = snprintf(sig, sizeof(sig), "%s(", name ? name : "?");
        for (uint32_t i = 0; i < c && i < 20 && o < (int)sizeof(sig) - 80; i++) {
            void* pt = pm(m, i);
            const char* ptname = pt ? tn(pt) : "?";
            o += snprintf(sig + o, sizeof(sig) - o, "%s%s", i ? "," : "", ptname ? ptname : "?");
        }
        snprintf(sig + o, sizeof(sig) - o, ")");
        void* rt = mrt(m);
        L("  method %-90s ret=%s fn=%p", sig, rt && tn(rt) ? tn(rt) : "?", *(void**)m);
    }
}

static void DumpClass(void* k, int depth) {
    const char* cn = gn(k);
    const char* ns = gns(k);
    void* par = gpar(k);
    L("CLASS %p %s.%s parent=%s size=0x%llx", k, ns ? ns : "", cn ? cn : "?", par && gn(par) ? gn(par) : "-",
      csize ? (unsigned long long)csize(k) : 0);
    DumpFields(k, depth);
    DumpMethods(k);
}

static DWORD WINAPI Run(LPVOID) {
    InitializeCriticalSection(&g_cs);
    char path[MAX_PATH];
    DWORD n = GetEnvironmentVariableA("TEMP", path, MAX_PATH);
    if (!n) n = GetTempPathA(MAX_PATH, path);
    strncat(path, "\\opencode\\move_probe.log", MAX_PATH - strlen(path) - 1);
    g_log = fopen(path, "w");
    if (!g_log) return 0;
    L("=== move_probe pid=%lu ===", GetCurrentProcessId());
    HMODULE mod = GetModuleHandleA("UserAssembly.dll");
    if (!mod) { L("no UserAssembly"); return 0; }
    fn_domain_get dg = (fn_domain_get)GetProcAddress(mod, "il2cpp_domain_get");
    fn_domain_get_assemblies dga = (fn_domain_get_assemblies)GetProcAddress(mod, "il2cpp_domain_get_assemblies");
    fn_assembly_get_image agi = (fn_assembly_get_image)GetProcAddress(mod, "il2cpp_assembly_get_image");
    fn_class_from_name cfn = (fn_class_from_name)GetProcAddress(mod, "il2cpp_class_from_name");
    fn_thread_attach ta = (fn_thread_attach)GetProcAddress(mod, "il2cpp_thread_attach");
    gm = (fn_class_get_methods)GetProcAddress(mod, "il2cpp_class_get_methods");
    mn = (fn_method_get_name)GetProcAddress(mod, "il2cpp_method_get_name");
    pc = (fn_method_get_param_count)GetProcAddress(mod, "il2cpp_method_get_param_count");
    pm = (fn_method_get_param)GetProcAddress(mod, "il2cpp_method_get_param");
    tn = (fn_type_get_name)GetProcAddress(mod, "il2cpp_type_get_name");
    gn = (fn_class_get_name)GetProcAddress(mod, "il2cpp_class_get_name");
    gns = (fn_class_get_namespace)GetProcAddress(mod, "il2cpp_class_get_namespace");
    gpar = (fn_class_get_parent)GetProcAddress(mod, "il2cpp_class_get_parent");
    gf = (fn_class_get_fields)GetProcAddress(mod, "il2cpp_class_get_fields");
    fname = (fn_field_get_name)GetProcAddress(mod, "il2cpp_field_get_name");
    ftype = (fn_field_get_type)GetProcAddress(mod, "il2cpp_field_get_type");
    foff = (fn_field_get_offset)GetProcAddress(mod, "il2cpp_field_get_offset");
    tcls = (fn_type_get_class_or_element_class)GetProcAddress(mod, "il2cpp_type_get_class_or_element_class");
    mrt = (fn_method_get_return_type)GetProcAddress(mod, "il2cpp_method_get_return_type");
    csize = (fn_class_instance_size)GetProcAddress(mod, "il2cpp_class_instance_size");
    fn_image_get_class_count icc = (fn_image_get_class_count)GetProcAddress(mod, "il2cpp_image_get_class_count");
    fn_image_get_class igc = (fn_image_get_class)GetProcAddress(mod, "il2cpp_image_get_class");
    if (!gm || !gf || !cfn) { L("missing api"); return 0; }

    void* dom = NULL;
    for (int i = 0; i < 900 && !dom; i++) { dom = dg(); if (!dom) Sleep(200); }
    if (!dom) { L("no domain"); return 0; }
    ta(dom);
    size_t na = 0;
    const void** asms = dga(dom, &na);
    void* img = NULL;
    for (size_t a = 0; a < na && !img; a++) {
        void* im = asms[a] ? agi(asms[a]) : NULL;
        if (!im) continue;
        if (cfn(im, "MoleMole", "GlobalActor")) img = im;
    }
    if (!img) { L("no image"); return 0; }
    L("image=%p classes=%llu enumerable=%d", img, (unsigned long long)(icc && igc ? icc(img) : 0), (icc && igc) ? 1 : 0);

    void* ms = cfn(img, "MoleMole", "MoveSyncTask");
    if (!ms) ms = cfn(img, "", "MoveSyncTask");
    L("MoveSyncTask=%p", ms);
    if (ms) DumpClass(ms, 1);

    // also list every class name that contains Move/Motion through enumeration
    if (icc && igc) {
        size_t total = icc(img);
        for (size_t i = 0; i < total && i < 100000; i++) {
            void* k = igc(img, i);
            if (!k) continue;
            const char* cn = gn(k);
            if (!cn) continue;
            if (strstr(cn, "Move") || strstr(cn, "Motion") || strstr(cn, "Sync"))
                L("NAME %s.%s ptr=%p", gns(k) ? gns(k) : "", cn, k);
        }
    }
    L("=== done ===");
    fclose(g_log);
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
