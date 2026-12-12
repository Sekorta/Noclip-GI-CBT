// recon_area.cpp - dump metadata for input / limit-region / actor classes.
// Read-only: enumerates IL2CPP metadata from the loader thread.
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define LOGPATH "recon_area.log"

typedef void* (*fn_domain_get)();
typedef const void** (*fn_domain_get_assemblies)(const void*, size_t*);
typedef void* (*fn_assembly_get_image)(const void*);
typedef const char* (*fn_image_get_name)(void*);
typedef void* (*fn_class_from_name)(void*, const char*, const char*);
typedef const char* (*fn_class_get_name)(void*);
typedef const char* (*fn_class_get_namespace)(void*);
typedef void* (*fn_class_get_parent)(void*);
typedef void* (*fn_class_get_methods)(void*, void**);
typedef const char* (*fn_method_get_name)(const void*);
typedef int32_t (*fn_method_get_param_count)(const void*);
typedef void* (*fn_class_get_fields)(void*, void**);
typedef const char* (*fn_field_get_name)(void*);
typedef int32_t (*fn_field_get_offset)(void*);
typedef void* (*fn_field_get_type)(void*);
typedef const char* (*fn_type_get_name)(void*);
typedef uint32_t (*fn_image_get_class_count)(void*);
typedef void* (*fn_image_get_class)(void*, uint32_t);
typedef void* (*fn_thread_attach)(void*);

static FILE* g_log;
static void L(const char* fmt, ...) {
    if (!g_log) return;
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
}

static HMODULE g_mod;
static void* P_domain_get;
static void* P_domain_get_assemblies;
static void* P_assembly_get_image;
static void* P_image_get_name;
static void* P_class_from_name;
static void* P_class_get_name;
static void* P_class_get_namespace;
static void* P_class_get_parent;
static void* P_class_get_methods;
static void* P_method_get_name;
static void* P_method_get_param_count;
static void* P_class_get_fields;
static void* P_field_get_name;
static void* P_field_get_offset;
static void* P_field_get_type;
static void* P_type_get_name;
static void* P_image_get_class_count;
static void* P_image_get_class;
static void* P_thread_attach;

#define RESOLVE(v, n) do { v = (void*)GetProcAddress(g_mod, n); if (!v) L("  !! missing %s", n); } while (0)

static const char* NS[] = {
    "", "MoleMole", "MoleMole.Scene", "MoleMole.Ability", "MoleMole.Entity",
    "MoleMole.Player", "MoleMole.Mono", "MoleMole.LimitRegion", "Rewired", NULL
};
static const char* CN[] = {
    "HumanoidMoveFSM", "InputManager", "InputManager_Base", "ActorManager",
    "BaseActor", "MonoInLevelLimitRegion", "LuaLimitRegionTask",
    "LevelCityBoundaryPlugin", "BoundaryData", "Area", "InputRegion",
    "TouchRegion", "ISafeArea", "PlayerModule", "SceneModule", "EntityManager",
    "WorldManager", "GaiaWorldManager", "RewiredInputManager", "ScenePlayer",
    "AIAreaUpdater", "ConfigBoundary", "Humanoid", "SceneManager", NULL
};

static void DumpClass(void* k, const char* img) {
    const char* ns = ((fn_class_get_namespace)P_class_get_namespace)(k);
    const char* nm = ((fn_class_get_name)P_class_get_name)(k);
    L("CLASS [%s] %s%s%s", img, ns && *ns ? ns : "", ns && *ns ? "." : "", nm ? nm : "?");
    void* p = ((fn_class_get_parent)P_class_get_parent)(k);
    if (p) L("   parent: %s", ((fn_class_get_name)P_class_get_name)(p));
    void* it = NULL; void* m;
    while ((m = ((fn_class_get_methods)P_class_get_methods)(k, &it))) {
        const char* mn = ((fn_method_get_name)P_method_get_name)(m);
        int pc = ((fn_method_get_param_count)P_method_get_param_count)(m);
        L("   M %s arg%d", mn ? mn : "?", pc);
    }
    it = NULL; void* f;
    while ((f = ((fn_class_get_fields)P_class_get_fields)(k, &it))) {
        const char* fn = ((fn_field_get_name)P_field_get_name)(f);
        int off = ((fn_field_get_offset)P_field_get_offset)(f);
        void* ft = ((fn_field_get_type)P_field_get_type)(f);
        const char* tn = ft ? ((fn_type_get_name)P_type_get_name)(ft) : "?";
        L("   F %s : %s off=%d", fn ? fn : "?", tn ? tn : "?", off);
    }
}

static DWORD WINAPI Probe(LPVOID) {
    g_log = fopen(LOGPATH, "w");
    if (!g_log) return 0;
    L("=== recon_area pid=%lu ===", GetCurrentProcessId());
    g_mod = GetModuleHandleA("UserAssembly.dll");
    if (!g_mod) { L("no UserAssembly"); return 0; }

    RESOLVE(P_domain_get, "il2cpp_domain_get");
    RESOLVE(P_domain_get_assemblies, "il2cpp_domain_get_assemblies");
    RESOLVE(P_assembly_get_image, "il2cpp_assembly_get_image");
    RESOLVE(P_image_get_name, "il2cpp_image_get_name");
    RESOLVE(P_class_from_name, "il2cpp_class_from_name");
    RESOLVE(P_class_get_name, "il2cpp_class_get_name");
    RESOLVE(P_class_get_namespace, "il2cpp_class_get_namespace");
    RESOLVE(P_class_get_parent, "il2cpp_class_get_parent");
    RESOLVE(P_class_get_methods, "il2cpp_class_get_methods");
    RESOLVE(P_method_get_name, "il2cpp_method_get_name");
    RESOLVE(P_method_get_param_count, "il2cpp_method_get_param_count");
    RESOLVE(P_class_get_fields, "il2cpp_class_get_fields");
    RESOLVE(P_field_get_name, "il2cpp_field_get_name");
    RESOLVE(P_field_get_offset, "il2cpp_field_get_offset");
    RESOLVE(P_field_get_type, "il2cpp_field_get_type");
    RESOLVE(P_type_get_name, "il2cpp_type_get_name");
    RESOLVE(P_image_get_class_count, "il2cpp_image_get_class_count");
    RESOLVE(P_image_get_class, "il2cpp_image_get_class");
    RESOLVE(P_thread_attach, "il2cpp_thread_attach");

    void* dom = NULL;
    for (int i = 0; i < 600 && !dom; i++) { dom = ((fn_domain_get)P_domain_get)(); if (!dom) Sleep(100); }
    if (!dom) { L("no domain"); return 0; }
    ((fn_thread_attach)P_thread_attach)(dom);

    size_t n = 0;
    const void** asms = ((fn_domain_get_assemblies)P_domain_get_assemblies)(dom, &n);
    L("assemblies=%zu", n);
    int found = 0;
    for (size_t a = 0; a < n; a++) {
        void* img = asms[a] ? ((fn_assembly_get_image)P_assembly_get_image)(asms[a]) : NULL;
        if (!img) continue;
        const char* inm = ((fn_image_get_name)P_image_get_name)(img);
        for (int ci = 0; CN[ci]; ci++) {
            int hit = 0;
            for (int ni = 0; NS[ni] && !hit; ni++) {
                void* k = ((fn_class_from_name)P_class_from_name)(img, NS[ni], CN[ci]);
                if (!k) continue;
                hit = 1;
                found++;
                L("----");
                for (int depth = 0; k && depth < 8; depth++) {
                    DumpClass(k, inm ? inm : "?");
                    k = ((fn_class_get_parent)P_class_get_parent)(k);
                }
            }
        }
    }
    L("=== done: matched=%d ===", found);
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
