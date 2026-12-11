// region1.cpp - neutralise the out-of-bounds / limit-region logic of GlobalActor:
//   GetLimitRegionDis(Vector3,float) -> 0     (pretend we are at the border)
//   CheckNeedTrans(Vector3,float)->Vector3     (return same position = no teleport)
//   StopLocalAvatar()                          (no-op)
// Logs first N calls of each.
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define LOGPATH "region1.log"

typedef void* (*fn_domain_get)();
typedef const void** (*fn_domain_get_assemblies)(const void*, size_t*);
typedef void* (*fn_assembly_get_image)(const void*);
typedef void* (*fn_class_from_name)(void*, const char*, const char*);
typedef void* (*fn_class_get_method_from_name)(void*, const char*, int);
typedef void* (*fn_thread_attach)(void*);

static FILE* g_log;
static CRITICAL_SECTION g_cs;
static void L(const char* fmt, ...) {
    if (!g_log) return;
    EnterCriticalSection(&g_cs);
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
    LeaveCriticalSection(&g_cs);
}
static volatile LONG g_n_dis = 0, g_n_trans = 0, g_n_stop = 0;

typedef struct { float x, y, z; } Vec3;

extern "C" float Hk_GetLimitRegionDis(void* self, Vec3* pos, float radius) {
    LONG n = InterlockedIncrement(&g_n_dis);
    if (n <= 40) L("GetLimitRegionDis #%ld self=%p pos=%.1f %.1f %.1f r=%.1f -> 0", n, self, pos ? pos->x : 0, pos ? pos->y : 0, pos ? pos->z : 0, radius);
    return 0.0f;
}
extern "C" void Hk_CheckNeedTrans(Vec3* ret, void* self, Vec3* pos, float r) {
    LONG n = InterlockedIncrement(&g_n_trans);
    if (ret) { if (pos) *ret = *pos; else { ret->x = ret->y = ret->z = 0; } }
    if (n <= 40) L("CheckNeedTrans #%ld self=%p pos=%.1f %.1f %.1f r=%.1f -> same", n, self, pos ? pos->x : 0, pos ? pos->y : 0, pos ? pos->z : 0, r);
}
extern "C" void Hk_StopLocalAvatar(void* self) {
    LONG n = InterlockedIncrement(&g_n_stop);
    if (n <= 40) L("StopLocalAvatar #%ld self=%p (skipped)", n, self);
}

static void* AllocNear(uintptr_t target, size_t size) {
    SYSTEM_INFO si; GetSystemInfo(&si);
    uintptr_t gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
    uintptr_t base = target & ~(gran - 1);
    for (int i = 1; i < 2000; i++) {
        uintptr_t a = base - (uintptr_t)i * gran;
        if (a < 0x10000) break;
        void* p = VirtualAlloc((LPVOID)a, size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (p) return p;
    }
    for (int i = 1; i < 2000; i++) {
        void* p = VirtualAlloc((LPVOID)(base + (uintptr_t)i * gran), size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (p) return p;
    }
    return NULL;
}
static BOOL Hook(void* target, void* hookfn, const char* name) {
    if (!target) { L("hook %s: null target", name); return FALSE; }
    void* cave = AllocNear((uintptr_t)target, 0x1000);
    if (!cave) { L("hook %s: no cave", name); return FALSE; }
    unsigned char* c = (unsigned char*)cave;
    c[0] = 0x48; c[1] = 0xB8; *(void**)(c + 2) = hookfn; c[10] = 0xFF; c[11] = 0xE0;
    int64_t rel = (int64_t)cave - (int64_t)((uintptr_t)target + 5);
    if (rel < INT32_MIN || rel > INT32_MAX) { L("hook %s: rel out of range", name); return FALSE; }
    unsigned char patch[5]; patch[0] = 0xE9; *(int32_t*)(patch + 1) = (int32_t)rel;
    DWORD old = 0;
    if (!VirtualProtect(target, 5, PAGE_EXECUTE_READWRITE, &old)) return FALSE;
    memcpy(target, patch, 5);
    VirtualProtect(target, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), target, 5);
    L("hooked %s at %p", name, target);
    return TRUE;
}

static DWORD WINAPI Run(LPVOID) {
    InitializeCriticalSection(&g_cs);
    g_log = fopen(LOGPATH, "w");
    if (!g_log) return 0;
    L("=== region1 pid=%lu ===", GetCurrentProcessId());
    HMODULE mod = GetModuleHandleA("UserAssembly.dll");
    if (!mod) return 0;
    fn_domain_get dg = (fn_domain_get)GetProcAddress(mod, "il2cpp_domain_get");
    fn_domain_get_assemblies dga = (fn_domain_get_assemblies)GetProcAddress(mod, "il2cpp_domain_get_assemblies");
    fn_assembly_get_image agi = (fn_assembly_get_image)GetProcAddress(mod, "il2cpp_assembly_get_image");
    fn_class_from_name cfn = (fn_class_from_name)GetProcAddress(mod, "il2cpp_class_from_name");
    fn_class_get_method_from_name mfn = (fn_class_get_method_from_name)GetProcAddress(mod, "il2cpp_class_get_method_from_name");
    fn_thread_attach ta = (fn_thread_attach)GetProcAddress(mod, "il2cpp_thread_attach");

    void* dom = NULL;
    for (int i = 0; i < 900 && !dom; i++) { dom = dg(); if (!dom) Sleep(200); }
    if (!dom) { L("no domain"); return 0; }
    ta(dom);
    size_t n = 0;
    const void** asms = dga(dom, &n);
    void* cls = NULL;
    for (size_t a = 0; a < n && !cls; a++) {
        void* img = asms[a] ? agi(asms[a]) : NULL;
        if (!img) continue;
        cls = cfn(img, "MoleMole", "GlobalActor");
    }
    L("GlobalActor=%p", cls);
    if (!cls) return 0;

    void* m1 = mfn(cls, "GetLimitRegionDis", 2);
    void* m2 = mfn(cls, "CheckNeedTrans", 2);
    void* m3 = mfn(cls, "StopLocalAvatar", 0);
    L("m1=%p m2=%p m3=%p", m1, m2, m3);
    if (m1) Hook(*(void**)m1, (void*)&Hk_GetLimitRegionDis, "GetLimitRegionDis");
    if (m2) Hook(*(void**)m2, (void*)&Hk_CheckNeedTrans, "CheckNeedTrans");
    if (m3) Hook(*(void**)m3, (void*)&Hk_StopLocalAvatar, "StopLocalAvatar");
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
