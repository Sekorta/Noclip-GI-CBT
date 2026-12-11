// recon_full.cpp - dump ALL methods of actor/scene classes to find the abyss-death path.
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define LOGPATH "recon_full.log"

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
    *P_method_get_return_type, *P_type_get_name, *P_thread_attach, *P_runtime_class_init;

#define RESOLVE(v, n) do { v = (void*)GetProcAddress(g_mod, n); if (!v) L("  !! missing %s", n); } while (0)

static void DumpClass(void* k, const char* tag) {
    if (!k) { L("(%s) not found", tag); return; }
    const char* nm = ((fn_class_get_name)P_class_get_name)(k);
    L("=== %s : %s ===", tag, nm ? nm : "?");
    void* it = NULL; void* m;
    while ((m = ((fn_class_get_methods)P_class_get_methods)(k, &it))) {
        const char* mn = ((fn_method_get_name)P_method_get_name)(m);
        int pc = ((fn_method_get_param_count)P_method_get_param_count)(m);
        void* rt = ((fn_method_get_return_type)P_method_get_return_type)(m);
        const char* rn = rt ? ((fn_type_get_name)P_type_get_name)(rt) : "?";
        char params[512] = "";
        for (int i = 0; i < pc && i < 12; i++) {
            void* pt = ((fn_method_get_param)P_method_get_param)(m, (uint32_t)i);
            const char* pn = pt ? ((fn_type_get_name)P_type_get_name)(pt) : "?";
            int used = (int)strlen(params);
            _snprintf_s(params + used, sizeof(params) - used, _TRUNCATE, "%s%s", i ? ", " : "", pn ? pn : "?");
        }
        L("  M %s(%s) : %s fn=%p", mn ? mn : "?", params, rn ? rn : "?", *(void**)m);
    }
}

static DWORD WINAPI Probe(LPVOID) {
    g_log = fopen(LOGPATH, "w");
    if (!g_log) return 0;
    L("=== recon_full pid=%lu ===", GetCurrentProcessId());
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
    RESOLVE(P_thread_attach, "il2cpp_thread_attach");
    RESOLVE(P_runtime_class_init, "il2cpp_runtime_class_init");

    void* dom = NULL;
    for (int i = 0; i < 600 && !dom; i++) { dom = ((fn_domain_get)P_domain_get)(); if (!dom) Sleep(100); }
    if (!dom) { L("no domain"); return 0; }
    ((fn_thread_attach)P_thread_attach)(dom);

    size_t n = 0;
    const void** asms = ((fn_domain_get_assemblies)P_domain_get_assemblies)(dom, &n);
    for (size_t a = 0; a < n; a++) {
        void* img = asms[a] ? ((fn_assembly_get_image)P_assembly_get_image)(asms[a]) : NULL;
        if (!img) continue;
        const char* inm = ((fn_image_get_name)P_image_get_name)(img);
        if (!inm || strcmp(inm, "Assembly-CSharp.dll")) continue;

        const char* cn[] = { "BaseActor", "Actor", "Avatar", "BaseEntity", "Scene", "SceneManager",
                             "GameInstance", "LevelManager", NULL };
        for (int ci = 0; cn[ci]; ci++) {
            void* k = ((fn_class_from_name)P_class_from_name)(img, "MoleMole", cn[ci]);
            if (k) {
                if (P_runtime_class_init) ((fn_runtime_class_init)P_runtime_class_init)(k);
                DumpClass(k, cn[ci]);
                void* p = ((fn_class_get_parent)P_class_get_parent)(k);
                int depth = 0;
                while (p && depth < 3) {
                    DumpClass(p, "  ^parent");
                    p = ((fn_class_get_parent)P_class_get_parent)(p);
                    depth++;
                }
            } else {
                L("(no MoleMole.%s)", cn[ci]);
            }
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
