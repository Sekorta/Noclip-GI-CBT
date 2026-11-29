// recon_plugins.cpp - probe Level*Plugin / limit-region classes in every assembly
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define LOGPATH "recon_plugins.log"

typedef void* (*fn_domain_get)();
typedef const void** (*fn_domain_get_assemblies)(const void*, size_t*);
typedef void* (*fn_assembly_get_image)(const void*);
typedef const char* (*fn_image_get_name)(void*);
typedef void* (*fn_class_from_name)(void*, const char*, const char*);
typedef const char* (*fn_class_get_name)(void*);
typedef void* (*fn_class_get_parent)(void*);
typedef void* (*fn_class_get_methods)(void*, void**);
typedef const char* (*fn_method_get_name)(const void*);
typedef int32_t (*fn_method_get_param_count)(const void*);
typedef void* (*fn_method_get_param)(const void*, uint32_t);
typedef void* (*fn_method_get_return_type)(const void*);
typedef const char* (*fn_type_get_name)(const void*);
typedef void* (*fn_class_get_fields)(void*, void**);
typedef const char* (*fn_field_get_name)(const void*);
typedef void* (*fn_field_get_type)(const void*);
typedef int32_t (*fn_field_get_offset)(const void*);
typedef void* (*fn_thread_attach)(void*);
typedef void (*fn_runtime_class_init)(void*);

static FILE* g_log;
static void L(const char* fmt, ...) {
    if (!g_log) return;
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
}
static HMODULE g_mod;
static void *P_domain_get, *P_domain_get_assemblies, *P_assembly_get_image, *P_image_get_name,
    *P_class_from_name, *P_class_get_name, *P_class_get_parent, *P_class_get_methods,
    *P_method_get_name, *P_method_get_param_count, *P_method_get_param,
    *P_method_get_return_type, *P_type_get_name, *P_class_get_fields,
    *P_field_get_name, *P_field_get_type, *P_field_get_offset,
    *P_thread_attach, *P_runtime_class_init;
#define RESOLVE(v, n) do { v = (void*)GetProcAddress(g_mod, n); if (!v) L("  !! missing %s", n); } while (0)

static int Seen[512]; static int g_seen_n = 0;
static void DumpMethods(void* k, const char* tag) {
    void* it = NULL; void* m;
    while ((m = ((fn_class_get_methods)P_class_get_methods)(k, &it))) {
        const char* mn = ((fn_method_get_name)P_method_get_name)(m);
        int pc = ((fn_method_get_param_count)P_method_get_param_count)(m);
        void* rt = ((fn_method_get_return_type)P_method_get_return_type)(m);
        const char* rn = rt ? ((fn_type_get_name)P_type_get_name)(rt) : "?";
        char params[400] = "";
        for (int i = 0; i < pc && i < 8; i++) {
            void* pt = ((fn_method_get_param)P_method_get_param)(m, (uint32_t)i);
            const char* pn = pt ? ((fn_type_get_name)P_type_get_name)(pt) : "?";
            int used = (int)strlen(params);
            _snprintf_s(params + used, sizeof(params) - used, _TRUNCATE, "%s%s", i ? ", " : "", pn ? pn : "?");
        }
        L("    M %s(%s) : %s", mn ? mn : "?", params, rn ? rn : "?");
    }
}
static void DumpFields(void* k) {
    void* it = NULL; void* f;
    while ((f = ((fn_class_get_fields)P_class_get_fields)(k, &it))) {
        const char* fn = ((fn_field_get_name)P_field_get_name)(f);
        void* ft = ((fn_field_get_type)P_field_get_type)(f);
        const char* tn = ft ? ((fn_type_get_name)P_type_get_name)(ft) : "?";
        int off = ((fn_field_get_offset)P_field_get_offset)(f);
        L("    F %-30s : %-40s off=%d", fn ? fn : "?", tn ? tn : "?", off);
    }
}
static void Probe(void* img, const char* ns, const char* name) {
    void* k = ((fn_class_from_name)P_class_from_name)(img, ns, name);
    if (!k) return;
    for (int i = 0; i < g_seen_n; i++) if ((void*)(intptr_t)Seen[i] == k) return;
    if (g_seen_n < 512) Seen[g_seen_n++] = (int)(intptr_t)k;
    L(">>> %s%s%s  (class=%p)", ns && *ns ? ns : "", ns && *ns ? "." : "", name, k);
    if (P_runtime_class_init) ((fn_runtime_class_init)P_runtime_class_init)(k);
    void* p = ((fn_class_get_parent)P_class_get_parent)(k);
    L("    parent: %s", p ? ((fn_class_get_name)P_class_get_name)(p) : "(none)");
    DumpFields(k);
    DumpMethods(k, name);
}

static DWORD WINAPI Run(LPVOID) {
    g_log = fopen(LOGPATH, "w");
    if (!g_log) return 0;
    L("=== recon_plugins pid=%lu ===", GetCurrentProcessId());
    g_mod = GetModuleHandleA("UserAssembly.dll");
    if (!g_mod) return 0;
    RESOLVE(P_domain_get, "il2cpp_domain_get");
    RESOLVE(P_domain_get_assemblies, "il2cpp_domain_get_assemblies");
    RESOLVE(P_assembly_get_image, "il2cpp_assembly_get_image");
    RESOLVE(P_image_get_name, "il2cpp_image_get_name");
    RESOLVE(P_class_from_name, "il2cpp_class_from_name");
    RESOLVE(P_class_get_name, "il2cpp_class_get_name");
    RESOLVE(P_class_get_parent, "il2cpp_class_get_parent");
    RESOLVE(P_class_get_methods, "il2cpp_class_get_methods");
    RESOLVE(P_method_get_name, "il2cpp_method_get_name");
    RESOLVE(P_method_get_param_count, "il2cpp_method_get_param_count");
    RESOLVE(P_method_get_param, "il2cpp_method_get_param");
    RESOLVE(P_method_get_return_type, "il2cpp_method_get_return_type");
    RESOLVE(P_type_get_name, "il2cpp_type_get_name");
    RESOLVE(P_class_get_fields, "il2cpp_class_get_fields");
    RESOLVE(P_field_get_name, "il2cpp_field_get_name");
    RESOLVE(P_field_get_type, "il2cpp_field_get_type");
    RESOLVE(P_field_get_offset, "il2cpp_field_get_offset");
    RESOLVE(P_thread_attach, "il2cpp_thread_attach");
    RESOLVE(P_runtime_class_init, "il2cpp_runtime_class_init");

    void* dom = NULL;
    for (int i = 0; i < 600 && !dom; i++) { dom = ((fn_domain_get)P_domain_get)(); if (!dom) Sleep(100); }
    if (!dom) { L("no domain"); return 0; }
    ((fn_thread_attach)P_thread_attach)(dom);

    size_t n = 0;
    const void** asms = ((fn_domain_get_assemblies)P_domain_get_assemblies)(dom, &n);
    const char* cn[] = {
        "LevelCityBoundaryPlugin", "LevelSceneDangerZonePlugin", "LevelTransmitAvatarPlugin",
        "LevelManager", "Level", "LevelPlugin", "Scene", "SceneManager",
        "MonoInLevelLimitRegion", "LuaLimitRegionTask", "LuaBtnTransmitTask",
        "LuaMoveTask", "LuaTask", "LimitRegionTask", "BaseComponentPlugin",
        NULL };
    const char* ns[] = { "MoleMole", "", "MoleMole.Level", "MoleMole.Scene", "MoleMole.Plugin", NULL };
    for (size_t a = 0; a < n; a++) {
        void* img = asms[a] ? ((fn_assembly_get_image)P_assembly_get_image)(asms[a]) : NULL;
        if (!img) continue;
        const char* inm = ((fn_image_get_name)P_image_get_name)(img);
        if (!inm) continue;
        for (int i = 0; ns[i]; i++)
            for (int j = 0; cn[j]; j++)
                Probe(img, ns[i], cn[j]);
    }
    L("=== done (found %d) ===", g_seen_n);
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
