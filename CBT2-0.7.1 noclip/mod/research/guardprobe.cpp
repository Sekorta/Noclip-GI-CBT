// guardprobe.cpp - check how UnityEngine.Transform::INTERNAL_set_position is
// exposed (arity / name) before hooking it.
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define LOGPATH "guardprobe.log"

typedef void* (*fn_domain_get)();
typedef const void** (*fn_domain_get_assemblies)(const void*, size_t*);
typedef void* (*fn_assembly_get_image)(const void*);
typedef void* (*fn_class_from_name)(void*, const char*, const char*);
typedef void* (*fn_class_get_method_from_name)(void*, const char*, int);
typedef void* (*fn_thread_attach)(void*);
typedef void* (*fn_class_get_methods)(void*, void**);
typedef const char* (*fn_method_get_name)(void*);
typedef uint32_t (*fn_method_get_param_count)(void*);
typedef const char* (*fn_class_get_name)(void*);
typedef const char* (*fn_class_get_namespace)(void*);

static FILE* g_log;
static void L(const char* fmt, ...) {
    if (!g_log) return;
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
}

static DWORD WINAPI Run(LPVOID) {
    g_log = fopen(LOGPATH, "w");
    if (!g_log) return 0;
    L("=== guardprobe pid=%lu ===", GetCurrentProcessId());
    HMODULE ua = GetModuleHandleA("UserAssembly.dll");
    if (!ua) { L("no UserAssembly"); return 0; }
    fn_domain_get dg = (fn_domain_get)GetProcAddress(ua, "il2cpp_domain_get");
    fn_domain_get_assemblies dga = (fn_domain_get_assemblies)GetProcAddress(ua, "il2cpp_domain_get_assemblies");
    fn_assembly_get_image agi = (fn_assembly_get_image)GetProcAddress(ua, "il2cpp_assembly_get_image");
    fn_class_from_name cfn = (fn_class_from_name)GetProcAddress(ua, "il2cpp_class_from_name");
    fn_class_get_method_from_name cmn = (fn_class_get_method_from_name)GetProcAddress(ua, "il2cpp_class_get_method_from_name");
    fn_thread_attach ta = (fn_thread_attach)GetProcAddress(ua, "il2cpp_thread_attach");
    fn_class_get_methods gm = (fn_class_get_methods)GetProcAddress(ua, "il2cpp_class_get_methods");
    fn_method_get_name mn = (fn_method_get_name)GetProcAddress(ua, "il2cpp_method_get_name");
    fn_method_get_param_count pc = (fn_method_get_param_count)GetProcAddress(ua, "il2cpp_method_get_param_count");
    fn_class_get_name gn = (fn_class_get_name)GetProcAddress(ua, "il2cpp_class_get_name");
    fn_class_get_namespace gns = (fn_class_get_namespace)GetProcAddress(ua, "il2cpp_class_get_namespace");
    if (!dg || !dga || !agi || !cfn || !cmn) { L("missing exports"); return 0; }
    void* dom = dg();
    if (ta) ta(dom);
    size_t n = 0;
    const void** asms = dga(dom, &n);
    void* unity = NULL;
    for (size_t i = 0; i < n; i++) {
        void* img = agi(asms[i]);
        void* k = cfn(img, "UnityEngine", "Transform");
        if (k) { unity = k; break; }
    }
    if (!unity) { L("Transform class not found"); return 0; }
    L("Transform=%p %s.%s", unity, gns(unity), gn(unity));
    for (int argc = 0; argc <= 3; argc++) {
        void* m = cmn(unity, "INTERNAL_set_position", argc);
        L("lookup argc=%d -> %p fn=%p", argc, m, m ? *(void**)m : 0);
    }
    void* it = NULL;
    int shown = 0;
    for (;;) {
        void* m = gm(unity, &it);
        if (!m) break;
        const char* nm = mn(m);
        if (nm && strstr(nm, "position")) {
            L("  M %-40s argc=%u fn=%p", nm, pc(m), *(void**)m);
            if (++shown > 24) break;
        }
    }
    return 0;
}

BOOL APIENTRY DllMain(HMODULE h, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        CreateThread(NULL, 0, Run, NULL, 0, NULL);
    }
    return TRUE;
}
