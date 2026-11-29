// recon_hp.cpp - resolve entity class via BaseActor.get_entity, dump HP fields + reason enum
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define LOGPATH "recon_hp.log"

typedef void* (*fn_domain_get)();
typedef const void** (*fn_domain_get_assemblies)(const void*, size_t*);
typedef void* (*fn_assembly_get_image)(const void*);
typedef const char* (*fn_image_get_name)(void*);
typedef void* (*fn_class_from_name)(void*, const char*, const char*);
typedef const char* (*fn_class_get_name)(void*);
typedef void* (*fn_class_get_parent)(void*);
typedef void* (*fn_class_get_methods)(void*, void**);
typedef const char* (*fn_method_get_name)(const void*);
typedef uint32_t (*fn_method_get_param_count)(const void*);
typedef void* (*fn_method_get_param)(const void*, uint32_t);
typedef void* (*fn_method_get_return_type)(const void*);
typedef const char* (*fn_type_get_name)(const void*);
typedef void* (*fn_class_get_fields)(void*, void**);
typedef const char* (*fn_field_get_name)(const void*);
typedef void* (*fn_field_get_type)(const void*);
typedef int32_t (*fn_field_get_offset)(const void*);
typedef void* (*fn_type_get_class_or_element_class)(const void*);
typedef void* (*fn_thread_attach)(void*);
typedef void (*fn_runtime_class_init)(void*);
typedef void* (*fn_class_get_method_from_name)(void*, const char*, int);

static FILE* g_log;
static void L(const char* fmt, ...) {
    if (!g_log) return;
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
}
static HMODULE g_mod;
static void *P_domain_get, *P_domain_get_assemblies, *P_assembly_get_image, *P_image_get_name,
    *P_class_from_name, *P_class_get_name, *P_class_get_parent, *P_class_get_methods,
    *P_method_get_name, *P_method_get_param_count, *P_method_get_param, *P_method_get_return_type,
    *P_type_get_name, *P_class_get_fields, *P_field_get_name, *P_field_get_type,
    *P_field_get_offset, *P_type_get_class_or_element_class, *P_thread_attach,
    *P_runtime_class_init, *P_class_get_method_from_name;
#define RESOLVE(v, n) do { v = (void*)GetProcAddress(g_mod, n); if (!v) L("  !! missing %s", n); } while (0)

static void DumpFloatFields(void* k, const char* tag) {
    L("=== float/bool fields %s : %s ===", tag, ((fn_class_get_name)P_class_get_name)(k));
    void* it = NULL; void* f;
    while ((f = ((fn_class_get_fields)P_class_get_fields)(k, &it))) {
        const char* fn = ((fn_field_get_name)P_field_get_name)(f);
        void* ft = ((fn_field_get_type)P_field_get_type)(f);
        const char* tn = ft ? ((fn_type_get_name)P_type_get_name)(ft) : "?";
        int off = ((fn_field_get_offset)P_field_get_offset)(f);
        if (tn && (!strcmp(tn, "System.Single") || !strcmp(tn, "System.Int32") || !strcmp(tn, "System.UInt32") || !strcmp(tn, "System.Boolean")))
            L("  F %-30s : %-24s off=%d", fn ? fn : "?", tn, off);
    }
}
static void DumpEnum(void* k) {
    void* it = NULL; void* f;
    L("=== ENUM %s ===", ((fn_class_get_name)P_class_get_name)(k));
    while ((f = ((fn_class_get_fields)P_class_get_fields)(k, &it))) {
        const char* fn = ((fn_field_get_name)P_field_get_name)(f);
        int off = ((fn_field_get_offset)P_field_get_offset)(f);
        if (!fn || !strcmp(fn, "value__")) continue;
        L("   E %-30s = %d", fn, off);
    }
}

static DWORD WINAPI Run(LPVOID) {
    g_log = fopen(LOGPATH, "w");
    if (!g_log) return 0;
    L("=== recon_hp pid=%lu ===", GetCurrentProcessId());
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
    RESOLVE(P_class_get_fields, "il2cpp_class_get_fields");
    RESOLVE(P_field_get_name, "il2cpp_field_get_name");
    RESOLVE(P_field_get_type, "il2cpp_field_get_type");
    RESOLVE(P_field_get_offset, "il2cpp_field_get_offset");
    RESOLVE(P_type_get_class_or_element_class, "il2cpp_type_get_class_or_element_class");
    RESOLVE(P_thread_attach, "il2cpp_thread_attach");
    RESOLVE(P_runtime_class_init, "il2cpp_runtime_class_init");
    RESOLVE(P_class_get_method_from_name, "il2cpp_class_get_method_from_name");

    void* dom = NULL;
    for (int i = 0; i < 600 && !dom; i++) { dom = ((fn_domain_get)P_domain_get)(); if (!dom) Sleep(100); }
    if (!dom) { L("no domain"); return 0; }
    ((fn_thread_attach)P_thread_attach)(dom);

    size_t n = 0;
    const void** asms = ((fn_domain_get_assemblies)P_domain_get_assemblies)(dom, &n);
    void* acs = NULL;
    for (size_t a = 0; a < n; a++) {
        void* img = asms[a] ? ((fn_assembly_get_image)P_assembly_get_image)(asms[a]) : NULL;
        if (!img) continue;
        const char* inm = ((fn_image_get_name)P_image_get_name)(img);
        if (inm && !strcmp(inm, "Assembly-CSharp.dll")) { acs = img; break; }
    }
    if (!acs) { L("no Assembly-CSharp"); return 0; }
    void* ba = ((fn_class_from_name)P_class_from_name)(acs, "MoleMole", "BaseActor");
    if (!ba) { L("no BaseActor"); return 0; }
    ((fn_runtime_class_init)P_runtime_class_init)(ba);

    void* m_ent = ((fn_class_get_method_from_name)P_class_get_method_from_name)(ba, "get_entity", 0);
    L("get_entity method=%p", m_ent);
    if (!m_ent) return 0;
    void* rt = ((fn_method_get_return_type)P_method_get_return_type)(m_ent);
    void* ent = rt ? ((fn_type_get_class_or_element_class)P_type_get_class_or_element_class)(rt) : NULL;
    L("entity class=%p name=%s parent=%s", ent, ent ? ((fn_class_get_name)P_class_get_name)(ent) : "?",
      ent ? ((fn_class_get_name)P_class_get_name)(((fn_class_get_parent)P_class_get_parent)(ent)) : "?");
    if (!ent) return 0;
    ((fn_runtime_class_init)P_runtime_class_init)(ent);
    DumpFloatFields(ent, "entity");

    // find DAKBHIEBBNM enum and dump it
    void* seen[64]; int ns = 0;
    void* it = NULL; void* m;
    while ((m = ((fn_class_get_methods)P_class_get_methods)(ent, &it))) {
        const char* mn = ((fn_method_get_name)P_method_get_name)(m);
        if (!mn) continue;
        if (strcmp(mn, "MFJAMPAMPGN") && strcmp(mn, "MPHANJBDEGC") && strcmp(mn, "LNGJIGOBOCF") &&
            strcmp(mn, "CECCHOPOJHM") && strcmp(mn, "ABMGJIGKMCI") && strcmp(mn, "FJOOGLPAJLJ") &&
            strcmp(mn, "FireEventToDispatch")) continue;
        uint32_t pc = ((fn_method_get_param_count)P_method_get_param_count)(m);
        char params[256] = "";
        for (uint32_t i = 0; i < pc && i < 4; i++) {
            void* pt = ((fn_method_get_param)P_method_get_param)(m, (uint32_t)i);
            const char* pn = pt ? ((fn_type_get_name)P_type_get_name)(pt) : "?";
            int used = (int)strlen(params);
            _snprintf_s(params + used, sizeof(params) - used, _TRUNCATE, "%s%s", i ? ", " : "", pn ? pn : "?");
            void* ec = pt ? ((fn_type_get_class_or_element_class)P_type_get_class_or_element_class)(pt) : NULL;
            if (ec) {
                int found = 0;
                for (int j = 0; j < ns; j++) if (seen[j] == ec) { found = 1; break; }
                if (!found && ns < 64) seen[ns++] = ec;
            }
        }
        L("  M %s(%s) fn=%p", mn, params, *(void**)m);
    }
    for (int i = 0; i < ns; i++) {
        void* k = seen[i];
        void* itf = NULL; void* f; int isEnum = 0;
        while ((f = ((fn_class_get_fields)P_class_get_fields)(k, &itf))) {
            const char* fn = ((fn_field_get_name)P_field_get_name)(f);
            if (fn && !strcmp(fn, "value__")) { isEnum = 1; break; }
        }
        if (isEnum) DumpEnum(k);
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
