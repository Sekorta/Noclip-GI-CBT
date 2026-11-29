// dump_repeated.cpp - inspect Google.Protobuf.Collections.RepeatedField<EntityMoveInfo>
// layout (count/array offsets) and locate get_Item/get_Count accessors.
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define LOGPATH "dump_repeated.log"

typedef void* (*fn_domain_get)();
typedef const void** (*fn_domain_get_assemblies)(const void*, size_t*);
typedef void* (*fn_assembly_get_image)(const void*);
typedef void* (*fn_class_from_name)(void*, const char*, const char*);
typedef void* (*fn_class_get_method_from_name)(void*, const char*, int);
typedef void* (*fn_thread_attach)(void*);
typedef void* (*fn_class_get_fields)(void*, void**);
typedef const char* (*fn_field_get_name)(const void*);
typedef void* (*fn_field_get_type)(const void*);
typedef int32_t (*fn_field_get_offset)(const void*);
typedef void* (*fn_method_get_return_type)(const void*);
typedef void* (*fn_type_get_class_or_element_class)(const void*);
typedef const char* (*fn_class_get_name)(void*);
typedef const char* (*fn_class_get_namespace)(void*);
typedef const char* (*fn_type_get_name)(void*);
typedef void* (*fn_class_get_methods)(void*, void**);
typedef const char* (*fn_method_get_name)(void*);
typedef uint32_t (*fn_method_get_param_count)(void*);

static FILE* g_log;
static void L(const char* fmt, ...) {
    if (!g_log) return;
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
}

static DWORD WINAPI Run(LPVOID) {
    g_log = fopen(LOGPATH, "w");
    if (!g_log) return 0;
    L("=== dump_repeated pid=%lu ===", GetCurrentProcessId());
    HMODULE mod = GetModuleHandleA("UserAssembly.dll");
    if (!mod) return 0;
    fn_domain_get dg = (fn_domain_get)GetProcAddress(mod, "il2cpp_domain_get");
    fn_domain_get_assemblies dga = (fn_domain_get_assemblies)GetProcAddress(mod, "il2cpp_domain_get_assemblies");
    fn_assembly_get_image agi = (fn_assembly_get_image)GetProcAddress(mod, "il2cpp_assembly_get_image");
    fn_class_from_name cfn = (fn_class_from_name)GetProcAddress(mod, "il2cpp_class_from_name");
    fn_class_get_method_from_name mfn = (fn_class_get_method_from_name)GetProcAddress(mod, "il2cpp_class_get_method_from_name");
    fn_thread_attach ta = (fn_thread_attach)GetProcAddress(mod, "il2cpp_thread_attach");
    fn_class_get_fields gf = (fn_class_get_fields)GetProcAddress(mod, "il2cpp_class_get_fields");
    fn_field_get_name fnm = (fn_field_get_name)GetProcAddress(mod, "il2cpp_field_get_name");
    fn_field_get_type fty = (fn_field_get_type)GetProcAddress(mod, "il2cpp_field_get_type");
    fn_field_get_offset fof = (fn_field_get_offset)GetProcAddress(mod, "il2cpp_field_get_offset");
    fn_method_get_return_type mrt = (fn_method_get_return_type)GetProcAddress(mod, "il2cpp_method_get_return_type");
    fn_type_get_class_or_element_class tcls = (fn_type_get_class_or_element_class)GetProcAddress(mod, "il2cpp_type_get_class_or_element_class");
    fn_class_get_name gn = (fn_class_get_name)GetProcAddress(mod, "il2cpp_class_get_name");
    fn_class_get_namespace gns = (fn_class_get_namespace)GetProcAddress(mod, "il2cpp_class_get_namespace");
    fn_type_get_name tn = (fn_type_get_name)GetProcAddress(mod, "il2cpp_type_get_name");
    fn_class_get_methods gm = (fn_class_get_methods)GetProcAddress(mod, "il2cpp_class_get_methods");
    fn_method_get_name mn = (fn_method_get_name)GetProcAddress(mod, "il2cpp_method_get_name");
    fn_method_get_param_count pc = (fn_method_get_param_count)GetProcAddress(mod, "il2cpp_method_get_param_count");

    void* dom = NULL;
    for (int i = 0; i < 900 && !dom; i++) { dom = dg(); if (!dom) Sleep(200); }
    if (!dom) { L("no domain"); return 0; }
    ta(dom);
    size_t n = 0;
    const void** asms = dga(dom, &n);
    void* img = NULL;
    for (size_t a = 0; a < n && !img; a++) {
        void* im = asms[a] ? agi(asms[a]) : NULL;
        if (!im) continue;
        if (cfn(im, "MoleMole", "GlobalActor")) img = im;
    }
    if (!img) { L("no image"); return 0; }

    void* req = cfn(img, "Proto", "SceneEntitiesMovesReq");
    L("SceneEntitiesMovesReq=%p", req);
    if (!req) return 0;
    const char* names[] = { "get_EntityMoveInfoList", "WriteTo", "get_EntityMoveInfoList", NULL };
    void* m = mfn(req, "get_EntityMoveInfoList", 0);
    L("get_EntityMoveInfoList=%p fn=%p", m, m ? *(void**)m : 0);
    if (!m) return 0;
    void* rt = mrt(m);
    L("return type = %s", rt ? tn(rt) : "?");
    void* rc = rt ? tcls(rt) : NULL;
    L("return class = %p %s.%s", rc, rc ? gns(rc) : "?", rc ? gn(rc) : "?");
    if (rc) {
        void* it = NULL;
        for (;;) {
            void* f = gf(rc, &it);
            if (!f) break;
            L("  F off=0x%-4X %-24s %s", (unsigned)fof(f), fnm(f), tn(fty(f)));
        }
        it = NULL;
        for (;;) {
            void* mm = gm(rc, &it);
            if (!mm) break;
            const char* nm2 = mn(mm);
            if (nm2 && (strstr(nm2, "Item") || strstr(nm2, "Count") || strstr(nm2, "get_"))) {
                L("  M %s/%u fn=%p", nm2, pc(mm), *(void**)mm);
            }
        }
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
