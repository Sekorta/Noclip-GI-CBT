// recon_fields.cpp - dump fields of BaseActor + its entity type, looking for safePos/lastPos.
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define LOGPATH "recon_fields.log"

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
typedef void* (*fn_type_get_class_or_element_class)(const void*);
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
static void* P_domain_get, *P_domain_get_assemblies, *P_assembly_get_image, *P_image_get_name,
    *P_class_from_name, *P_class_get_name, *P_class_get_parent, *P_class_get_methods,
    *P_method_get_name, *P_method_get_param_count, *P_method_get_param,
    *P_method_get_return_type, *P_type_get_name, *P_type_get_class_or_element_class,
    *P_class_get_fields, *P_field_get_name, *P_field_get_type, *P_field_get_offset,
    *P_thread_attach, *P_runtime_class_init;

#define RESOLVE(v, n) do { v = (void*)GetProcAddress(g_mod, n); if (!v) L("  !! missing %s", n); } while (0)

static void DumpFields(void* k, const char* tag) {
    if (!k) { L("(%s) null", tag); return; }
    const char* nm = ((fn_class_get_name)P_class_get_name)(k);
    L("=== FIELDS %s : %s ===", tag, nm ? nm : "?");
    void* it = NULL; void* f;
    while ((f = ((fn_class_get_fields)P_class_get_fields)(k, &it))) {
        const char* fn = ((fn_field_get_name)P_field_get_name)(f);
        void* ft = ((fn_field_get_type)P_field_get_type)(f);
        const char* tn = ft ? ((fn_type_get_name)P_type_get_name)(ft) : "?";
        int off = ((fn_field_get_offset)P_field_get_offset)(f);
        L("  F %-32s : %-40s off=%d", fn ? fn : "?", tn ? tn : "?", off);
    }
}

static void DumpMethods(void* k, const char* tag) {
    if (!k) return;
    L("--- methods %s ---", tag);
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
        L("  M %s(%s) : %s", mn ? mn : "?", params, rn ? rn : "?");
    }
}

static void DumpClassTree(void* k, const char* tag) {
    int depth = 0;
    while (k && depth < 5) {
        DumpFields(k, depth ? "parent" : tag);
        k = ((fn_class_get_parent)P_class_get_parent)(k);
        depth++;
    }
}

static DWORD WINAPI Probe(LPVOID) {
    g_log = fopen(LOGPATH, "w");
    if (!g_log) return 0;
    L("=== recon_fields pid=%lu ===", GetCurrentProcessId());
    g_mod = GetModuleHandleA("UserAssembly.dll");
    if (!g_mod) { L("no UserAssembly"); return 0; }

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
    RESOLVE(P_type_get_class_or_element_class, "il2cpp_type_get_class_or_element_class");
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
    L("assemblies: %zu", n);
    for (size_t a = 0; a < n; a++) {
        void* img = asms[a] ? ((fn_assembly_get_image)P_assembly_get_image)(asms[a]) : NULL;
        if (!img) continue;
        const char* inm = ((fn_image_get_name)P_image_get_name)(img);
        L(" image[%zu] = %s", a, inm ? inm : "?");

        if (!inm || strcmp(inm, "Assembly-CSharp.dll")) continue;
        void* ba = ((fn_class_from_name)P_class_from_name)(img, "MoleMole", "BaseActor");
        if (!ba) { L("no BaseActor"); continue; }
        if (P_runtime_class_init) ((fn_runtime_class_init)P_runtime_class_init)(ba);
        DumpClassTree(ba, "BaseActor");

        // get_entity return type -> entity class
        void* it = NULL; void* m;
        while ((m = ((fn_class_get_methods)P_class_get_methods)(ba, &it))) {
            const char* mn = ((fn_method_get_name)P_method_get_name)(m);
            if (mn && (!strcmp(mn, "get_entity") || !strcmp(mn, "get_luaActor"))) {
                void* rt = ((fn_method_get_return_type)P_method_get_return_type)(m);
                void* rk = rt ? ((fn_type_get_class_or_element_class)P_type_get_class_or_element_class)(rt) : NULL;
                L(">>> %s return type class = %p (%s)", mn, rk,
                  rk ? ((fn_class_get_name)P_class_get_name)(rk) : "?");
                if (rk && P_runtime_class_init) ((fn_runtime_class_init)P_runtime_class_init)(rk);
                DumpClassTree(rk, mn);
                DumpMethods(rk, mn);
            }
        }

        // try some likely managed names for the safe position holder
        const char* cn[] = { "Scene", "Player", "LocalPlayer", "ScenePlayer", "PlayerModule",
                             "Avatar", "BaseAvatar", "LevelManager", "SceneManager", "GameInstance",
                             "SafePoint", "SafePosition", NULL };
        for (int ci = 0; cn[ci]; ci++) {
            void* k = ((fn_class_from_name)P_class_from_name)(img, "MoleMole", cn[ci]);
            if (k) { L(">>> found MoleMole.%s", cn[ci]); DumpClassTree(k, cn[ci]); }
        }
    }
    L("=== done ===");
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        HANDLE h = CreateThread(NULL, 0, Probe, NULL, 0, NULL);
        if (h) CloseHandle(h);
    }
    return TRUE;
}
