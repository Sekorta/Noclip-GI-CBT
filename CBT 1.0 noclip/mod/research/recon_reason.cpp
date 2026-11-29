// recon_reason.cpp - find the ChangHpReason / DieType enums by their member names
// and list every method that takes them as a parameter.
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define LOGPATH "recon_reason.log"

typedef void* (*fn_domain_get)();
typedef const void** (*fn_domain_get_assemblies)(const void*, size_t*);
typedef void* (*fn_assembly_get_image)(const void*);
typedef const char* (*fn_image_get_name)(void*);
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
typedef const char* (*fn_type_get_name)(const void*);
typedef void* (*fn_type_get_class_or_element_class)(const void*);
typedef void* (*fn_thread_attach)(void*);
typedef void (*fn_runtime_class_init)(void*);
typedef void* (*fn_image_get_class_count)(const void*);
typedef void* (*fn_image_get_class)(const void*, uint32_t);

static FILE* g_log;
static void L(const char* fmt, ...) {
    if (!g_log) return;
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
}
static HMODULE g_mod;
static void *P_domain_get, *P_domain_get_assemblies, *P_assembly_get_image, *P_image_get_name,
    *P_class_get_name, *P_class_get_namespace, *P_class_get_parent, *P_class_get_methods,
    *P_class_get_fields, *P_field_get_name, *P_field_get_offset, *P_method_get_name,
    *P_method_get_param_count, *P_method_get_param, *P_type_get_name,
    *P_type_get_class_or_element_class, *P_thread_attach, *P_runtime_class_init,
    *P_image_get_class_count, *P_image_get_class;
#define RESOLVE(v, n) do { v = (void*)GetProcAddress(g_mod, n); if (!v) L("  !! missing %s", n); } while (0)

static const char* kMarkers[] = { "ChangeHpSubAbyss", "DieAbyss", "PlayerDieAbyss", "ChangeHpSubFall", NULL };

// count fields named like the markers; return how many matched
static int ClassHasMarker(void* k, const char** which) {
    void* it = NULL; void* f; int hits = 0;
    while ((f = ((fn_class_get_fields)P_class_get_fields)(k, &it))) {
        const char* fn = ((fn_field_get_name)P_field_get_name)(f);
        if (!fn) continue;
        for (int m = 0; kMarkers[m]; m++) {
            if (!strcmp(fn, kMarkers[m])) { hits++; if (which) *which = kMarkers[m]; }
        }
    }
    return hits;
}

static void DumpEnumFull(void* k) {
    L("  --- enum %s.%s fields (declaration order) ---",
      ((fn_class_get_namespace)P_class_get_namespace)(k), ((fn_class_get_name)P_class_get_name)(k));
    void* it = NULL; void* f; int idx = 0;
    while ((f = ((fn_class_get_fields)P_class_get_fields)(k, &it))) {
        const char* fn = ((fn_field_get_name)P_field_get_name)(f);
        L("    [%d] %-30s offset=%d", idx, fn ? fn : "?", ((fn_field_get_offset)P_field_get_offset)(f));
        idx++;
    }
}

static DWORD WINAPI Run(LPVOID) {
    g_log = fopen(LOGPATH, "w");
    if (!g_log) return 0;
    L("=== recon_reason pid=%lu ===", GetCurrentProcessId());
    g_mod = GetModuleHandleA("UserAssembly.dll");
    if (!g_mod) return 0;
    RESOLVE(P_domain_get, "il2cpp_domain_get");
    RESOLVE(P_domain_get_assemblies, "il2cpp_domain_get_assemblies");
    RESOLVE(P_assembly_get_image, "il2cpp_assembly_get_image");
    RESOLVE(P_image_get_name, "il2cpp_image_get_name");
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
    RESOLVE(P_type_get_name, "il2cpp_type_get_name");
    RESOLVE(P_type_get_class_or_element_class, "il2cpp_type_get_class_or_element_class");
    RESOLVE(P_thread_attach, "il2cpp_thread_attach");
    RESOLVE(P_runtime_class_init, "il2cpp_runtime_class_init");
    RESOLVE(P_image_get_class_count, "il2cpp_image_get_class_count");
    RESOLVE(P_image_get_class, "il2cpp_image_get_class");

    void* dom = NULL;
    for (int i = 0; i < 900 && !dom; i++) { dom = ((fn_domain_get)P_domain_get)(); if (!dom) Sleep(200); }
    if (!dom) { L("no domain"); return 0; }
    ((fn_thread_attach)P_thread_attach)(dom);

    size_t n = 0;
    const void** asms = ((fn_domain_get_assemblies)P_domain_get_assemblies)(dom, &n);
    L("assemblies=%zu", n);

    // 1) find enum classes by member names
    void* found[8]; const char* foundname[8]; int nf = 0;
    for (size_t a = 0; a < n; a++) {
        void* img = asms[a] ? ((fn_assembly_get_image)P_assembly_get_image)(asms[a]) : NULL;
        if (!img) continue;
        uint32_t cc = (uint32_t)(uintptr_t)((fn_image_get_class_count)P_image_get_class_count)(img);
        for (uint32_t ci = 0; ci < cc; ci++) {
            void* k = ((fn_image_get_class)P_image_get_class)(img, ci);
            if (!k) continue;
            const char* which = NULL;
            int hits = ClassHasMarker(k, &which);
            if (hits >= 1) {
                L(">>> MARKER CLASS %s.%s hits=%d which=%s",
                  ((fn_class_get_namespace)P_class_get_namespace)(k),
                  ((fn_class_get_name)P_class_get_name)(k), hits, which ? which : "?");
                DumpEnumFull(k);
                if (nf < 8) { found[nf] = k; foundname[nf] = which; nf++; }
            }
        }
    }
    L("marker classes found: %d", nf);
    if (!nf) { L("=== done (no markers) ==="); return 0; }

    // 2) list every method taking one of these enums as a parameter
    L("=== methods that take these enums ===");
    for (size_t a = 0; a < n; a++) {
        void* img = asms[a] ? ((fn_assembly_get_image)P_assembly_get_image)(asms[a]) : NULL;
        if (!img) continue;
        const char* inm = ((fn_image_get_name)P_image_get_name)(img);
        uint32_t cc = (uint32_t)(uintptr_t)((fn_image_get_class_count)P_image_get_class_count)(img);
        for (uint32_t ci = 0; ci < cc; ci++) {
            void* k = ((fn_image_get_class)P_image_get_class)(img, ci);
            if (!k) continue;
            const char* cn = ((fn_class_get_name)P_class_get_name)(k);
            void* it = NULL; void* m;
            while ((m = ((fn_class_get_methods)P_class_get_methods)(k, &it))) {
                uint32_t pc = ((fn_method_get_param_count)P_method_get_param_count)(m);
                int which = -1;
                for (uint32_t pi = 0; pi < pc && pi < 8; pi++) {
                    void* pt = ((fn_method_get_param)P_method_get_param)(m, pi);
                    void* ec = pt ? ((fn_type_get_class_or_element_class)P_type_get_class_or_element_class)(pt) : NULL;
                    for (int j = 0; j < nf; j++) if (ec && ec == found[j]) { which = (int)j; break; }
                    if (which >= 0) break;
                }
                if (which < 0) continue;
                const char* mn = ((fn_method_get_name)P_method_get_name)(m);
                char ps[300] = "";
                for (uint32_t pi = 0; pi < pc && pi < 6; pi++) {
                    void* pt = ((fn_method_get_param)P_method_get_param)(m, pi);
                    const char* pn = pt ? ((fn_type_get_name)P_type_get_name)(pt) : "?";
                    size_t u = strlen(ps);
                    _snprintf_s(ps + u, sizeof(ps) - u, _TRUNCATE, "%s%s", pi ? ", " : "", pn ? pn : "?");
                }
                L("  M %s.%s :: %s(%s)  [enum=%s] fn=%p", inm, cn, mn ? mn : "?", ps, foundname[which], *(void**)m);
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

