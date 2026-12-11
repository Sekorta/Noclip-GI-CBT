// recon_actor.cpp - dump the method list of the actor class chain
// (GlobalActor -> parent ... -> object) so we can locate:
//   * the outgoing position/move request builder (SceneEntitiesMovesReq)
//   * die / change-hp / abyss entry points
//   * force-sync handlers
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define LOGPATH "recon_actor.log"

typedef void* (*fn_domain_get)();
typedef const void** (*fn_domain_get_assemblies)(const void*, size_t*);
typedef void* (*fn_assembly_get_image)(const void*);
typedef void* (*fn_class_from_name)(void*, const char*, const char*);
typedef void* (*fn_thread_attach)(void*);
typedef void* (*fn_class_get_parent)(void*);
typedef void* (*fn_class_get_methods)(void*, void**);
typedef const char* (*fn_method_get_name)(void*);
typedef uint32_t (*fn_method_get_param_count)(void*);
typedef void* (*fn_method_get_param)(void*, uint32_t);
typedef const char* (*fn_type_get_name)(void*);
typedef unsigned char (*fn_class_is_interface)(void*);
typedef const char* (*fn_class_get_name)(void*);
typedef const char* (*fn_class_get_namespace)(void*);

static FILE* g_log;
static void L(const char* fmt, ...) {
    if (!g_log) return;
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
}

typedef struct {
    fn_class_get_methods gm;
    fn_method_get_name mn;
    fn_method_get_param_count pc;
    fn_method_get_param pm;
    fn_type_get_name tn;
    fn_class_get_parent par;
    fn_class_is_interface iif;
    fn_class_get_name gn;
    fn_class_get_namespace gns;
} Api;

static void DumpClass(Api* a, void* cls, int depth) {
    if (!cls) return;
    const char* cn = a->gn(cls);
    const char* ns = a->gns(cls);
    L("");
    L("=== CLASS %s.%s ptr=%p iface=%d depth=%d ===", ns ? ns : "", cn ? cn : "", cls, (int)(a->iif ? a->iif(cls) : 0), depth);
    if (a->iif && a->iif(cls) != 0) { L("  (interface, skipped)"); return; }
    if (!a->gm) return;
    void* it = NULL;
    int n = 0;
    for (;;) {
        void* m = a->gm(cls, &it);
        if (!m) break;
        const char* name = a->mn ? a->mn(m) : "?";
        uint32_t pc = a->pc ? a->pc(m) : 0;
        void* fn = *(void**)m;
        char sig[512];
        int off = snprintf(sig, sizeof(sig), "%s(", name ? name : "?");
        for (uint32_t i = 0; i < pc && off < (int)sizeof(sig) - 64; i++) {
            void* p = a->pm ? a->pm(m, i) : NULL;
            const char* pn = p && a->tn ? a->tn(p) : "?";
            off += snprintf(sig + off, sizeof(sig) - off, "%s%s", i ? "," : "", pn ? pn : "?");
        }
        snprintf(sig + off, sizeof(sig) - off, ")");
        L("  M %-60s fn=%p", sig, fn);
        if (++n > 4000) break;
    }
    L("  -- %d methods --", n);
}

static DWORD WINAPI Run(LPVOID) {
    g_log = fopen(LOGPATH, "w");
    if (!g_log) return 0;
    L("=== recon_actor pid=%lu ===", GetCurrentProcessId());
    HMODULE mod = GetModuleHandleA("UserAssembly.dll");
    if (!mod) return 0;
    fn_domain_get dg = (fn_domain_get)GetProcAddress(mod, "il2cpp_domain_get");
    fn_domain_get_assemblies dga = (fn_domain_get_assemblies)GetProcAddress(mod, "il2cpp_domain_get_assemblies");
    fn_assembly_get_image agi = (fn_assembly_get_image)GetProcAddress(mod, "il2cpp_assembly_get_image");
    fn_class_from_name cfn = (fn_class_from_name)GetProcAddress(mod, "il2cpp_class_from_name");
    fn_thread_attach ta = (fn_thread_attach)GetProcAddress(mod, "il2cpp_thread_attach");

    Api a;
    a.gm = (fn_class_get_methods)GetProcAddress(mod, "il2cpp_class_get_methods");
    a.mn = (fn_method_get_name)GetProcAddress(mod, "il2cpp_method_get_name");
    a.pc = (fn_method_get_param_count)GetProcAddress(mod, "il2cpp_method_get_param_count");
    a.pm = (fn_method_get_param)GetProcAddress(mod, "il2cpp_method_get_param");
    a.tn = (fn_type_get_name)GetProcAddress(mod, "il2cpp_type_get_name");
    a.par = (fn_class_get_parent)GetProcAddress(mod, "il2cpp_class_get_parent");
    a.iif = (fn_class_is_interface)GetProcAddress(mod, "il2cpp_class_is_interface");
    a.gn = (fn_class_get_name)GetProcAddress(mod, "il2cpp_class_get_name");
    a.gns = (fn_class_get_namespace)GetProcAddress(mod, "il2cpp_class_get_namespace");
    if (!a.gm || !a.par) { L("missing api"); return 0; }

    void* dom = NULL;
    for (int i = 0; i < 900 && !dom; i++) { dom = dg(); if (!dom) Sleep(200); }
    if (!dom) { L("no domain"); return 0; }
    ta(dom);
    size_t n = 0;
    const void** asms = dga(dom, &n);
    void* cls = NULL;
    for (size_t k = 0; k < n && !cls; k++) {
        void* img = asms[k] ? agi(asms[k]) : NULL;
        if (!img) continue;
        cls = cfn(img, "MoleMole", "GlobalActor");
    }
    L("GlobalActor=%p", cls);
    if (!cls) return 0;

    int depth = 0;
    while (cls && depth < 8) {
        DumpClass(&a, cls, depth);
        cls = a.par(cls);
        depth++;
    }
    L("=== done ===");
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

