// sync_list.cpp - list method names/signatures of the classes involved in the
// CBT2 move-sync pipeline.
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

static FILE* g_log;
static CRITICAL_SECTION g_cs;
static void L(const char* fmt, ...) {
    EnterCriticalSection(&g_cs);
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
    LeaveCriticalSection(&g_cs);
}
typedef void* (*fn_domain_get)();
typedef const void** (*fn_domain_get_assemblies)(const void*, size_t*);
typedef void* (*fn_assembly_get_image)(const void*);
typedef void* (*fn_class_from_name)(void*, const char*, const char*);
typedef void* (*fn_thread_attach)(void*);
typedef void* (*fn_class_get_methods)(void*, void**);
typedef const char* (*fn_method_get_name)(void*);
typedef uint32_t (*fn_method_get_param_count)(void*);
typedef void* (*fn_method_get_param)(void*, uint32_t);
typedef const char* (*fn_type_get_name)(void*);
typedef void* (*fn_class_get_parent)(void*);
typedef const char* (*fn_class_get_name)(void*);
typedef const char* (*fn_image_get_name)(void*);

static fn_class_get_methods gm;
static fn_method_get_name gnm;
static fn_method_get_param_count gpc;
static fn_method_get_param gpm;
static fn_type_get_name gtn;
static fn_class_get_parent gcp;
static fn_class_get_name gcn;

static void ListClass(void* k, const char* tag) {
    if (!k) { L("%s: NULL", tag); return; }
    void* p = gcp(k);
    L("== %s class=%p name=%s parent=%s ==", tag, k, gcn(k), p ? gcn(p) : "-");
    void* it = NULL;
    int count = 0;
    for (;;) {
        void* m = gm(k, &it);
        if (!m) break;
        int argc = (int)gpc(m);
        char sig[512]; int o = 0; sig[0] = 0;
        for (int i = 0; i < argc && o < (int)sizeof(sig) - 80; i++) {
            void* t = gpm(m, i);
            const char* tn = t ? gtn(t) : NULL;
            o += snprintf(sig + o, sizeof(sig) - o, "%s%s", i ? "," : "", tn ? tn : "?");
        }
        L("  m %-34s argc=%d (%s) fn=%p", gnm(m), argc, sig, *(void**)m);
        count++;
        if (count > 300) break;
    }
    L("   total %d methods", count);
}

static DWORD WINAPI Run(LPVOID) {
    InitializeCriticalSection(&g_cs);
    char path[MAX_PATH];
    DWORD n = GetEnvironmentVariableA("TEMP", path, MAX_PATH);
    if (!n) n = GetTempPathA(MAX_PATH, path);
    strncat(path, "\\opencode\\sync_list.log", MAX_PATH - strlen(path) - 1);
    g_log = fopen(path, "w");
    if (!g_log) return 0;
    L("=== sync_list pid=%lu ===", GetCurrentProcessId());
    HMODULE mod = GetModuleHandleA("UserAssembly.dll");
    if (!mod) return 0;
    fn_domain_get dg = (fn_domain_get)GetProcAddress(mod, "il2cpp_domain_get");
    fn_domain_get_assemblies dga = (fn_domain_get_assemblies)GetProcAddress(mod, "il2cpp_domain_get_assemblies");
    fn_assembly_get_image agi = (fn_assembly_get_image)GetProcAddress(mod, "il2cpp_assembly_get_image");
    fn_class_from_name cfn = (fn_class_from_name)GetProcAddress(mod, "il2cpp_class_from_name");
    fn_thread_attach ta = (fn_thread_attach)GetProcAddress(mod, "il2cpp_thread_attach");
    fn_image_get_name ign = (fn_image_get_name)GetProcAddress(mod, "il2cpp_image_get_name");
    gm = (fn_class_get_methods)GetProcAddress(mod, "il2cpp_class_get_methods");
    gnm = (fn_method_get_name)GetProcAddress(mod, "il2cpp_method_get_name");
    gpc = (fn_method_get_param_count)GetProcAddress(mod, "il2cpp_method_get_param_count");
    gpm = (fn_method_get_param)GetProcAddress(mod, "il2cpp_method_get_param");
    gtn = (fn_type_get_name)GetProcAddress(mod, "il2cpp_type_get_name");
    gcp = (fn_class_get_parent)GetProcAddress(mod, "il2cpp_class_get_parent");
    gcn = (fn_class_get_name)GetProcAddress(mod, "il2cpp_class_get_name");

    void* dom = NULL;
    for (int i = 0; i < 900 && !dom; i++) { dom = dg(); if (!dom) Sleep(200); }
    if (!dom) return 0;
    ta(dom);
    size_t na = 0;
    const void** asms = dga(dom, &na);
    L("assemblies=%d", (int)na);
    static const char* names[] = { "VCAnimatorMove", "VCHumanoidMove", "EntityCommonMoveTask",
        "MoveSyncTask", "CombatSyncTask", "SyncMoveFirstEnterSyncTask", "EntityCommonMoveGroupNode", NULL };
    for (size_t a = 0; a < na; a++) {
        void* im = asms[a] ? agi(asms[a]) : NULL;
        if (!im) continue;
        int any = 0;
        for (int i = 0; names[i]; i++) {
            void* k = cfn(im, "MoleMole", names[i]);
            if (!k) k = cfn(im, "", names[i]);
            if (k) {
                if (!any) { L("### image %s", ign(im)); any = 1; }
                ListClass(k, names[i]);
            }
        }
        if (cfn(im, "MoleMole", "GlobalActor")) L("### image %s (main)", ign(im));
    }
    L("=== done ===");
    return 0;
}
BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) { DisableThreadLibraryCalls(inst);
        HANDLE h = CreateThread(NULL, 0, Run, NULL, 0, NULL); if (h) CloseHandle(h); }
    return TRUE;
}
