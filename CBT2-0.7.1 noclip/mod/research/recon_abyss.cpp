// recon_abyss.cpp - hook MonoInLevelLimitRegion.OnEnable/InitBlackScreen, dump stacks
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define LOGPATH "recon_abyss.log"

typedef void* (*fn_domain_get)();
typedef const void** (*fn_domain_get_assemblies)(const void*, size_t*);
typedef void* (*fn_assembly_get_image)(const void*);
typedef const char* (*fn_image_get_name)(void*);
typedef void* (*fn_class_from_name)(void*, const char*, const char*);
typedef const char* (*fn_class_get_name)(void*);
typedef const char* (*fn_class_get_namespace)(void*);
typedef void* (*fn_class_get_method_from_name)(void*, const char*, int);
typedef void* (*fn_thread_attach)(void*);
typedef void (*fn_runtime_class_init)(void*);
typedef void* (*fn_thread_current)();
typedef int32_t (*fn_thread_get_stack_depth)(void*);
typedef void* (*fn_thread_get_frame_at)(void*, int32_t);
typedef void* (*fn_stack_frame_get_method)(const void*);
typedef const char* (*fn_method_get_name)(const void*);
typedef void* (*fn_method_get_class)(const void*);

static FILE* g_log;
static void L(const char* fmt, ...) {
    if (!g_log) return;
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
}
static HMODULE g_mod;
static void *P_domain_get, *P_domain_get_assemblies, *P_assembly_get_image, *P_image_get_name,
    *P_class_from_name, *P_class_get_name, *P_class_get_namespace, *P_class_get_method_from_name,
    *P_thread_attach, *P_runtime_class_init, *P_thread_current, *P_thread_get_stack_depth,
    *P_thread_get_frame_at, *P_stack_frame_get_method, *P_method_get_name, *P_method_get_class;
#define RESOLVE(v, n) do { v = (void*)GetProcAddress(g_mod, n); if (!v) L("  !! missing %s", n); } while (0)

static volatile LONG g_hits = 0;

static void DumpStacks(const char* tag) {
    void* frames[40];
    USHORT nf = RtlCaptureStackBackTrace(1, 40, frames, NULL);
    L("### %s : native frames=%u", tag, (unsigned)nf);
    for (int i = 0; i < nf && i < 24; i++) {
        uintptr_t a = (uintptr_t)frames[i];
        HMODULE hm = NULL;
        char path[MAX_PATH] = {0};
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               (LPCSTR)a, &hm)) {
            GetModuleFileNameA(hm, path, MAX_PATH);
            const char* base = strrchr(path, '\\'); base = base ? base + 1 : path;
            L("   [%02d] %p  %s+0x%llX", i, (void*)a, base, (unsigned long long)(a - (uintptr_t)hm));
        } else {
            L("   [%02d] %p  <?>", i, (void*)a);
        }
    }
    if (P_thread_current && P_thread_get_stack_depth && P_thread_get_frame_at &&
        P_stack_frame_get_method && P_method_get_name) {
        void* th = ((fn_thread_current)P_thread_current)();
        int depth = th ? ((fn_thread_get_stack_depth)P_thread_get_stack_depth)(th) : -1;
        L("    managed thread=%p depth=%d", th, depth);
        for (int i = 0; i < depth && i < 24; i++) {
            void* fr = ((fn_thread_get_frame_at)P_thread_get_frame_at)(th, i);
            void* mi = fr ? ((fn_stack_frame_get_method)P_stack_frame_get_method)(fr) : NULL;
            if (!mi) { L("    m[%02d] <no method>", i); continue; }
            const char* mn = ((fn_method_get_name)P_method_get_name)(mi);
            void* k = P_method_get_class ? ((fn_method_get_class)P_method_get_class)(mi) : NULL;
            const char* cn = k && P_class_get_name ? ((fn_class_get_name)P_class_get_name)(k) : "?";
            const char* ns = k && P_class_get_namespace ? ((fn_class_get_namespace)P_class_get_namespace)(k) : "?";
            L("    m[%02d] %s%s%s::%s", i, ns ? ns : "", (ns && *ns) ? "." : "", cn ? cn : "?", mn ? mn : "?");
        }
    }
}

extern "C" void Hook_OnEnable(void* self) {
    LONG h = InterlockedIncrement(&g_hits);
    if (h <= 8) DumpStacks("MonoInLevelLimitRegion.OnEnable");
    // skip original (only fades black screen)
}
extern "C" void Hook_InitBlackScreen(void* self, float v) {
    LONG h = InterlockedIncrement(&g_hits);
    if (h <= 8) { L("InitBlackScreen(v=%.3f)", v); DumpStacks("MonoInLevelLimitRegion.InitBlackScreen"); }
    // skip original
}

static void* AllocNear(uintptr_t target, size_t size) {
    SYSTEM_INFO si; GetSystemInfo(&si);
    uintptr_t gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
    uintptr_t base = target & ~(gran - 1);
    for (int i = 1; i < 1200; i++) {
        void* p = VirtualAlloc((LPVOID)(base - (uintptr_t)i * gran), size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (p) return p;
    }
    for (int i = 1; i < 1200; i++) {
        void* p = VirtualAlloc((LPVOID)(base + (uintptr_t)i * gran), size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (p) return p;
    }
    return NULL;
}
static BOOL InstallJump(void* target, void* hookfn) {
    if (!target) return FALSE;
    void* cave = AllocNear((uintptr_t)target, 0x1000);
    if (!cave) { L("no cave for %p", target); return FALSE; }
    unsigned char* c = (unsigned char*)cave;
    c[0] = 0x48; c[1] = 0xB8; *(void**)(c + 2) = hookfn; c[10] = 0xFF; c[11] = 0xE0;
    int64_t rel = (int64_t)cave - (int64_t)((uintptr_t)target + 5);
    if (rel < INT32_MIN || rel > INT32_MAX) { L("rel out of range %p", target); return FALSE; }
    unsigned char patch[5]; patch[0] = 0xE9; *(int32_t*)(patch + 1) = (int32_t)rel;
    DWORD old = 0;
    if (!VirtualProtect(target, 5, PAGE_EXECUTE_READWRITE, &old)) return FALSE;
    memcpy(target, patch, 5);
    VirtualProtect(target, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), target, 5);
    L("hooked %p -> %p (cave %p)", target, hookfn, cave);
    return TRUE;
}

static DWORD WINAPI Run(LPVOID) {
    g_log = fopen(LOGPATH, "w");
    if (!g_log) return 0;
    L("=== recon_abyss pid=%lu ===", GetCurrentProcessId());
    g_mod = GetModuleHandleA("UserAssembly.dll");
    if (!g_mod) return 0;
    RESOLVE(P_domain_get, "il2cpp_domain_get");
    RESOLVE(P_domain_get_assemblies, "il2cpp_domain_get_assemblies");
    RESOLVE(P_assembly_get_image, "il2cpp_assembly_get_image");
    RESOLVE(P_image_get_name, "il2cpp_image_get_name");
    RESOLVE(P_class_from_name, "il2cpp_class_from_name");
    RESOLVE(P_class_get_name, "il2cpp_class_get_name");
    RESOLVE(P_class_get_namespace, "il2cpp_class_get_namespace");
    RESOLVE(P_class_get_method_from_name, "il2cpp_class_get_method_from_name");
    RESOLVE(P_thread_attach, "il2cpp_thread_attach");
    RESOLVE(P_runtime_class_init, "il2cpp_runtime_class_init");
    RESOLVE(P_thread_current, "il2cpp_thread_current");
    RESOLVE(P_thread_get_stack_depth, "il2cpp_thread_get_stack_depth");
    RESOLVE(P_thread_get_frame_at, "il2cpp_thread_get_frame_at");
    RESOLVE(P_stack_frame_get_method, "il2cpp_stack_frame_get_method");
    RESOLVE(P_method_get_name, "il2cpp_method_get_name");
    RESOLVE(P_method_get_class, "il2cpp_method_get_class");

    void* dom = NULL;
    for (int i = 0; i < 600 && !dom; i++) { dom = ((fn_domain_get)P_domain_get)(); if (!dom) Sleep(100); }
    if (!dom) { L("no domain"); return 0; }
    ((fn_thread_attach)P_thread_attach)(dom);

    size_t n = 0;
    const void** asms = ((fn_domain_get_assemblies)P_domain_get_assemblies)(dom, &n);
    void* k = NULL;
    for (size_t a = 0; a < n && !k; a++) {
        void* img = asms[a] ? ((fn_assembly_get_image)P_assembly_get_image)(asms[a]) : NULL;
        if (!img) continue;
        k = ((fn_class_from_name)P_class_from_name)(img, "MoleMole", "MonoInLevelLimitRegion");
    }
    if (!k) { L("no MonoInLevelLimitRegion"); return 0; }
    if (P_runtime_class_init) ((fn_runtime_class_init)P_runtime_class_init)(k);
    void* m_on = ((fn_class_get_method_from_name)P_class_get_method_from_name)(k, "OnEnable", 0);
    void* m_init = ((fn_class_get_method_from_name)P_class_get_method_from_name)(k, "InitBlackScreen", 1);
    L("OnEnable methodInfo=%p ptr=%p", m_on, m_on ? *(void**)m_on : NULL);
    L("InitBlackScreen methodInfo=%p ptr=%p", m_init, m_init ? *(void**)m_init : NULL);
    if (m_on) InstallJump(*(void**)m_on, (void*)&Hook_OnEnable);
    if (m_init) InstallJump(*(void**)m_init, (void*)&Hook_InitBlackScreen);
    L("=== armed ===");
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
