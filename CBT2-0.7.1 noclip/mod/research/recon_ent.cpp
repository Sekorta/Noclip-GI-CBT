// recon_ent.cpp - dump the avatar entity class methods + resolve the enum types
// of their parameters, looking for ChangHpReason / DieType.
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define LOGPATH "recon_ent.log"

typedef void* (*fn_domain_get)();
typedef const void** (*fn_domain_get_assemblies)(const void*, size_t*);
typedef void* (*fn_assembly_get_image)(const void*);
typedef const char* (*fn_image_get_name)(void*);
typedef void* (*fn_class_from_name)(void*, const char*, const char*);
typedef const char* (*fn_class_get_name)(void*);
typedef const char* (*fn_class_get_namespace)(void*);
typedef void* (*fn_class_get_parent)(void*);
typedef void* (*fn_class_get_methods)(void*, void**);
typedef void* (*fn_class_get_fields)(void*, void**);
typedef const char* (*fn_field_get_name)(const void*);
typedef int32_t (*fn_field_get_offset)(const void*);
typedef const char* (*fn_method_get_name)(const void*);
typedef uint32_t (*fn_method_get_param_count)(const void*);
typedef void* (*fn_method_get_param)(const void*, uint32_t);
typedef void* (*fn_method_get_return_type)(const void*);
typedef const char* (*fn_type_get_name)(const void*);
typedef void* (*fn_type_get_class_or_element_class)(const void*);
typedef void* (*fn_thread_attach)(void*);
typedef void (*fn_runtime_class_init)(void*);
typedef void* (*fn_class_get_method_from_name)(void*, const char*, int);
typedef int32_t (*fn_class_is_enum)(void*);
typedef int32_t (*fn_class_is_valuetype)(void*);

static FILE* g_log;
static void L(const char* fmt, ...) {
    if (!g_log) return;
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
}
static HMODULE g_mod;
static void *P_domain_get, *P_domain_get_assemblies, *P_assembly_get_image, *P_image_get_name,
    *P_class_from_name, *P_class_get_name, *P_class_get_namespace, *P_class_get_parent,
    *P_class_get_methods, *P_class_get_fields, *P_field_get_name, *P_field_get_offset,
    *P_method_get_name, *P_method_get_param_count, *P_method_get_param, *P_method_get_return_type,
    *P_type_get_name, *P_type_get_class_or_element_class, *P_thread_attach, *P_runtime_class_init,
    *P_class_get_method_from_name, *P_class_is_enum, *P_class_is_valuetype;
#define RESOLVE(v, n) do { v = (void*)GetProcAddress(g_mod, n); if (!v) L("  !! missing %s", n); } while (0)

static void DumpEnumMembers(const char* tag, void* k) {
    L("  === ENUM %s : %s.%s", tag,
      ((fn_class_get_namespace)P_class_get_namespace)(k), ((fn_class_get_name)P_class_get_name)(k));
    void* it = NULL; void* f; int idx = 0;
    while ((f = ((fn_class_get_fields)P_class_get_fields)(k, &it))) {
        const char* fn = ((fn_field_get_name)P_field_get_name)(f);
        L("    [%d] %-36s off=%d", idx, fn ? fn : "?", ((fn_field_get_offset)P_field_get_offset)(f));
        idx++;
    }
}

static DWORD WINAPI Run(LPVOID) {
    g_log = fopen(LOGPATH, "w");
    if (!g_log) return 0;
    L("=== recon_ent pid=%lu ===", GetCurrentProcessId());
    g_mod = GetModuleHandleA("UserAssembly.dll");
    if (!g_mod) return 0;
    RESOLVE(P_domain_get, "il2cpp_domain_get");
    RESOLVE(P_domain_get_assemblies, "il2cpp_domain_get_assemblies");
    RESOLVE(P_assembly_get_image, "il2cpp_assembly_get_image");
    RESOLVE(P_image_get_name, "il2cpp_image_get_name");
    RESOLVE(P_class_from_name, "il2cpp_class_from_name");
    RESOLVE(P_class_get_name, "il2cpp_class_get_name");
    RESOLVE(P_class_get_namespace, "il2cpp_class_get_namespace");
    RESOLVE(P_class_get_parent, "il2cpp_class_get_parent");
    RESOLVE(P_class_get_methods, "il2cpp_class_get_methods");
    RESOLVE(P_class_get_fields, "il2cpp_class_get_fields");
    RESOLVE(P_field_get_name, "il2cpp_field_get_name");
    RESOLVE(P_field_get_offset, "il2cpp_field_get_offset");
    RESOLVE(P_method_get_name, "il2cpp_method_get_name");
    RESOLVE(P_method_get_param_count, "il2cpp_method_get_param_count");
    RESOLVE(P_method_get_param, "il2cpp_method_get_param");
    RESOLVE(P_method_get_return_type, "il2cpp_method_get_return_type");
    RESOLVE(P_type_get_name, "il2cpp_type_get_name");
    RESOLVE(P_type_get_class_or_element_class, "il2cpp_type_get_class_or_element_class");
    RESOLVE(P_thread_attach, "il2cpp_thread_attach");
    RESOLVE(P_runtime_class_init, "il2cpp_runtime_class_init");
    RESOLVE(P_class_get_method_from_name, "il2cpp_class_get_method_from_name");
    RESOLVE(P_class_is_enum, "il2cpp_class_is_enum");
    RESOLVE(P_class_is_valuetype, "il2cpp_class_is_valuetype");

    void* dom = NULL;
    for (int i = 0; i < 900 && !dom; i++) { dom = ((fn_domain_get)P_domain_get)(); if (!dom) Sleep(200); }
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

    // try likely enum names directly
    const char* cands[] = { "ChangHpReason", "ChangeHpReason", "ChangeHPReason", "DieType",
                            "PlayerDieType", "ActionReason", NULL };
    for (int i = 0; cands[i]; i++) {
        void* k = ((fn_class_from_name)P_class_from_name)(acs, "MoleMole", cands[i]);
        if (!k) k = ((fn_class_from_name)P_class_from_name)(acs, "", cands[i]);
        L("class %s -> %p", cands[i], k);
        if (k) DumpEnumMembers(cands[i], k);
    }

    void* ba = ((fn_class_from_name)P_class_from_name)(acs, "MoleMole", "BaseActor");
    if (!ba) { L("no BaseActor"); return 0; }
    ((fn_runtime_class_init)P_runtime_class_init)(ba);
    void* m_ent = ((fn_class_get_method_from_name)P_class_get_method_from_name)(ba, "get_entity", 0);
    void* rt = m_ent ? ((fn_method_get_return_type)P_method_get_return_type)(m_ent) : NULL;
    void* ent = rt ? ((fn_type_get_class_or_element_class)P_type_get_class_or_element_class)(rt) : NULL;
    L("entity class=%p %s", ent, ent ? ((fn_class_get_name)P_class_get_name)(ent) : "?");
    if (!ent) return 0;
    ((fn_runtime_class_init)P_runtime_class_init)(ent);

    // which enum classes appear as params?
    void* seen[16]; int ns = 0;
    void* it = NULL; void* m;
    while ((m = ((fn_class_get_methods)P_class_get_methods)(ent, &it))) {
        uint32_t pc = ((fn_method_get_param_count)P_method_get_param_count)(m);
        for (uint32_t pi = 0; pi < pc && pi < 8; pi++) {
            void* pt = ((fn_method_get_param)P_method_get_param)(m, pi);
            void* ec = pt ? ((fn_type_get_class_or_element_class)P_type_get_class_or_element_class)(pt) : NULL;
            if (!ec) continue;
            int found = 0;
            for (int j = 0; j < ns; j++) if (seen[j] == ec) { found = 1; break; }
            if (!found && ns < 16) seen[ns++] = ec;
        }
    }
    L("param classes: %d", ns);
    for (int i = 0; i < ns; i++) {
        void* k = seen[i];
        int isEnum = P_class_is_enum ? ((fn_class_is_enum)P_class_is_enum)(k) : 0;
        if (!isEnum) continue;
        DumpEnumMembers("param-enum", k);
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
