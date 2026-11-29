// recon_images.cpp - list all il2cpp assembly images and find in which image the
// core MoleMole types (Avatar, PlayerModule, BaseEntity, Scene, ...) live.
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define LOGPATH "recon_images.log"

typedef void* (*fn_domain_get)();
typedef const void** (*fn_domain_get_assemblies)(const void*, size_t*);
typedef void* (*fn_assembly_get_image)(const void*);
typedef const char* (*fn_image_get_name)(void*);
typedef void* (*fn_class_from_name)(void*, const char*, const char*);
typedef void* (*fn_thread_attach)(void*);

static FILE* g_log;
static void L(const char* fmt, ...) {
    if (!g_log) return;
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
}

static DWORD WINAPI Run(LPVOID) {
    g_log = fopen(LOGPATH, "w");
    if (!g_log) return 0;
    L("=== recon_images pid=%lu ===", GetCurrentProcessId());
    HMODULE mod = GetModuleHandleA("UserAssembly.dll");
    if (!mod) return 0;
    fn_domain_get dg = (fn_domain_get)GetProcAddress(mod, "il2cpp_domain_get");
    fn_domain_get_assemblies dga = (fn_domain_get_assemblies)GetProcAddress(mod, "il2cpp_domain_get_assemblies");
    fn_assembly_get_image agi = (fn_assembly_get_image)GetProcAddress(mod, "il2cpp_assembly_get_image");
    fn_image_get_name ign = (fn_image_get_name)GetProcAddress(mod, "il2cpp_image_get_name");
    fn_class_from_name cfn = (fn_class_from_name)GetProcAddress(mod, "il2cpp_class_from_name");
    fn_thread_attach ta = (fn_thread_attach)GetProcAddress(mod, "il2cpp_thread_attach");

    void* dom = NULL;
    for (int i = 0; i < 900 && !dom; i++) { dom = dg(); if (!dom) Sleep(200); }
    if (!dom) { L("no domain"); return 0; }
    ta(dom);
    size_t n = 0;
    const void** asms = dga(dom, &n);
    L("assemblies=%zu", n);
    const char* names[] = { "GlobalActor", "Avatar", "PlayerModule", "BaseEntity", "Scene",
                            "BaseActor", "SceneEntitiesMovesReq", "MotionInfo", "Entity",
                            "PlayerAvatarComp", "NetworkManager", NULL };
    const char* nsps[] = { "MoleMole", "", "MoleMole.Proto", "miHoYo", NULL };
    for (size_t a = 0; a < n; a++) {
        void* img = asms[a] ? agi(asms[a]) : NULL;
        if (!img) continue;
        L("");
        L("### image[%zu] %s", a, ign(img));
        for (int i = 0; names[i]; i++) {
            for (int j = 0; nsps[j]; j++) {
                void* k = cfn(img, nsps[j], names[i]);
                if (k) { L("    %s.%s -> %p", nsps[j], names[i], k); break; }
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
