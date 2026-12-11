// recon_names.cpp - resolve classes by brute-forcing names from a wordlist, then
// look for the limit-region / hp-reason methods we need. No Unity API calls, no
// crash-prone enumeration.
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>

#define LOGPATH "recon_names.log"
#define WORDLIST "metatok.txt"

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
typedef void* (*fn_class_get_method_from_name)(void*, const char*, int);
typedef void* (*fn_class_get_field_from_name)(void*, const char*);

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
    *P_type_get_name, *P_type_get_class_or_element_class, *P_thread_attach,
    *P_class_get_method_from_name, *P_class_get_field_from_name;
#define RESOLVE(v, n) do { v = (void*)GetProcAddress(g_mod, n); if (!v) L("  !! missing %s", n); } while (0)

static const char* kNamespaces[] = { "MoleMole", "", "UnityEngine", "MoleMole.Config", "miHoYo", NULL };

static void DumpMethods(void* k, const char* tag) {
    L("  --- methods of %s (%s.%s) ---", tag,
      ((fn_class_get_namespace)P_class_get_namespace)(k), ((fn_class_get_name)P_class_get_name)(k));
    void* it = NULL; void* m;
    while ((m = ((fn_class_get_methods)P_class_get_methods)(k, &it))) {
        const char* mn = ((fn_method_get_name)P_method_get_name)(m);
        uint32_t pc = ((fn_method_get_param_count)P_method_get_param_count)(m);
        char ps[260] = "";
        for (uint32_t pi = 0; pi < pc && pi < 5; pi++) {
            void* pt = ((fn_method_get_param)P_method_get_param)(m, pi);
            const char* pn = pt ? ((fn_type_get_name)P_type_get_name)(pt) : "?";
            size_t u = strlen(ps);
            _snprintf_s(ps + u, sizeof(ps) - u, _TRUNCATE, "%s%s", pi ? ", " : "", pn ? pn : "?");
        }
        void* rt = ((fn_method_get_return_type)P_method_get_return_type)(m);
        const char* rn = rt ? ((fn_type_get_name)P_type_get_name)(rt) : "?";
        L("    M %-32s(%s) : %s  fn=%p", mn ? mn : "?", ps, rn ? rn : "?", *(void**)m);
    }
}

static void DumpFields(void* k, const char* tag) {
    L("  --- fields of %s ---", tag);
    void* it = NULL; void* f;
    while ((f = ((fn_class_get_fields)P_class_get_fields)(k, &it))) {
        const char* fn = ((fn_field_get_name)P_field_get_name)(f);
        L("    F %-34s off=%d", fn ? fn : "?", ((fn_field_get_offset)P_field_get_offset)(f));
    }
}

static DWORD WINAPI Run(LPVOID) {
    g_log = fopen(LOGPATH, "w");
    if (!g_log) return 0;
    L("=== recon_names pid=%lu ===", GetCurrentProcessId());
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
    RESOLVE(P_class_get_method_from_name, "il2cpp_class_get_method_from_name");
    RESOLVE(P_class_get_field_from_name, "il2cpp_class_get_field_from_name");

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
        if (inm && !strcmp(inm, "Assembly-CSharp.dll")) acs = img;
    }
    if (!acs) { L("no Assembly-CSharp"); return 0; }

    // ---- 1) wordlist brute force of class names in Assembly-CSharp
    void* klasses[20000]; int nk = 0;
    FILE* wf = fopen(WORDLIST, "rb");
    if (!wf) { L("no wordlist"); return 0; }
    char line[512];
    int tried = 0;
    while (fgets(line, sizeof(line), wf)) {
        size_t len = strlen(line);
        while (len && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = 0;
        if (len < 3 || len > 120) continue;
        for (int ni = 0; kNamespaces[ni]; ni++) {
            tried++;
            void* k = ((fn_class_from_name)P_class_from_name)(acs, kNamespaces[ni], line);
            if (k) {
                int dup = 0;
                for (int j = 0; j < nk; j++) if (klasses[j] == k) { dup = 1; break; }
                if (!dup && nk < 20000) klasses[nk++] = k;
            }
        }
    }
    fclose(wf);
    L("tried=%d resolved classes=%d", tried, nk);

    // ---- 2) interesting classes
    for (int i = 0; i < nk; i++) {
        void* k = klasses[i];
        const char* cn = ((fn_class_get_name)P_class_get_name)(k);
        const char* nsp = ((fn_class_get_namespace)P_class_get_namespace)(k);
        int interesting = 0;
        if (cn && (strstr(cn, "LimitRegion") || strstr(cn, "Limit") || strstr(cn, "Abyss"))) interesting = 1;
        // enum that has ChangeHpSubAbyss field
        if (P_class_get_field_from_name && ((fn_class_get_field_from_name)P_class_get_field_from_name)(k, "ChangeHpSubAbyss")) {
            L(">>> ENUM with ChangeHpSubAbyss: %s.%s", nsp, cn);
            DumpFields(k, "ChangHpReason");
        }
        if (P_class_get_field_from_name && ((fn_class_get_field_from_name)P_class_get_field_from_name)(k, "DieAbyss")) {
            L(">>> ENUM with DieAbyss: %s.%s", nsp, cn);
            DumpFields(k, "DieType");
        }
        // method markers
        const char* mm[] = { "ChangeHp", "ChangeHP", "GetLimitRegionDis", "CreateLimitRegion",
                             "CheckNeedTrans", "ChangeHpSubAbyss", NULL };
        for (int q = 0; mm[q]; q++) {
            for (int argc = 0; argc <= 3; argc++) {
                void* m = ((fn_class_get_method_from_name)P_class_get_method_from_name)(k, mm[q], argc);
                if (m) { L(">>> %s.%s has method %s/%d fn=%p", nsp, cn, mm[q], argc, *(void**)m); interesting = 1; break; }
            }
        }
        if (interesting) { DumpMethods(k, cn); }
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
