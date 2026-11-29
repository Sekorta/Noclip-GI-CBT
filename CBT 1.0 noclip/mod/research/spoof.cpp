// spoof.cpp - TEST build.
// Hooks Proto.EntityMoveInfo.WriteTo, and while the flag file says "1",
// rewrites the motion position to a fixed safe point before the protobuf
// serialisation runs. This keeps the server's position check happy while the
// local avatar flies wherever it wants.
//
// Layout (il2cpp, x64):
//   EntityMoveInfo: entityId_ @0x10, motionInfo_ @0x18, sceneTime_ @0x20, reliableSeq_ @0x24
//   MotionInfo:     pos_ @0x10, rot_ @0x18, speed_ @0x20, state_ @0x28
//   Vector:         x_ @0x10, y_ @0x14, z_ @0x18   (floats)
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define LOGPATH "spoof.log"
#define FLAGPATH "boundary_want.txt"

static FILE* g_log;
static CRITICAL_SECTION g_cs;
static void L(const char* fmt, ...) {
    if (!g_log) return;
    EnterCriticalSection(&g_cs);
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
    LeaveCriticalSection(&g_cs);
}

static void* g_target = NULL;
static unsigned char g_saved[5];
static volatile LONG g_busy = 0;
static volatile LONG g_on = 0;
static volatile LONG g_calls = 0, g_spoofed = 0;

// safe point: original spawn
static volatile float g_sx = 2120.33f, g_sy = 205.12f, g_sz = -1157.94f;

typedef void (*fn_write)(void*, void*);

static void PatchRestore(BOOL hook_on) {
    DWORD old = 0;
    VirtualProtect(g_target, 5, PAGE_EXECUTE_READWRITE, &old);
    if (hook_on) {
        unsigned char patch[5];
        patch[0] = 0xE9;
        int64_t rel = (int64_t)((uintptr_t)g_target) - (int64_t)((uintptr_t)g_target + 5);
        // placeholder; caller passes real cave below (we store it globally)
        (void)patch; (void)rel;
    }
    VirtualProtect(g_target, 5, old, &old);
}

static void* g_hookfn = NULL;

static void WriteBytes(const unsigned char* b) {
    DWORD old = 0;
    VirtualProtect(g_target, 5, PAGE_EXECUTE_READWRITE, &old);
    memcpy(g_target, b, 5);
    VirtualProtect(g_target, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), g_target, 5);
}

static void InstallHookBytes() {
    void* cave = NULL;
    SYSTEM_INFO si; GetSystemInfo(&si);
    uintptr_t gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
    uintptr_t base = ((uintptr_t)g_target) & ~(gran - 1);
    for (int i = 1; i < 3000 && !cave; i++) {
        uintptr_t a = base - (uintptr_t)i * gran;
        if (a < 0x10000) break;
        cave = VirtualAlloc((LPVOID)a, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    }
    for (int i = 1; i < 3000 && !cave; i++)
        cave = VirtualAlloc((LPVOID)(base + (uintptr_t)i * gran), 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!cave) { L("no cave"); return; }
    unsigned char* c = (unsigned char*)cave;
    c[0] = 0x48; c[1] = 0xB8; *(void**)(c + 2) = g_hookfn; c[10] = 0xFF; c[11] = 0xE0;
    int64_t rel = (int64_t)cave - (int64_t)((uintptr_t)g_target + 5);
    unsigned char patch[5];
    patch[0] = 0xE9; *(int32_t*)(patch + 1) = (int32_t)rel;
    WriteBytes(patch);
    L("hook installed target=%p cave=%p", g_target, cave);
}

static void CallOriginal(void* self, void* out) {
    // temporarily restore the original first 5 bytes, call, re-hook
    if (InterlockedCompareExchange(&g_busy, 1, 0) != 0) {
        ((fn_write)g_target)(self, out);
        return;
    }
    WriteBytes(g_saved);
    ((fn_write)g_target)(self, out);
    InstallHookBytes();
    InterlockedExchange(&g_busy, 0);
}

extern "C" void Hk_EntityMoveInfo_WriteTo(void* self, void* out) {
    LONG n = InterlockedIncrement(&g_calls);
    int spoof = (g_on != 0);
    void* mi = self ? *(void**)((unsigned char*)self + 0x18) : NULL;
    void* pv = mi ? *(void**)((unsigned char*)mi + 0x10) : NULL;
    if (spoof && pv) {
        float* fx = (float*)((unsigned char*)pv + 0x10);
        float* fy = (float*)((unsigned char*)pv + 0x14);
        float* fz = (float*)((unsigned char*)pv + 0x18);
        float ox = *fx, oy = *fy, oz = *fz;
        if (n <= 30) L("move#%ld id=%u pos %.2f %.2f %.2f -> safe (%.2f %.2f %.2f)",
                       n, self ? *(uint32_t*)((unsigned char*)self + 0x10) : 0, ox, oy, oz, g_sx, g_sy, g_sz);
        *fx = g_sx; *fy = g_sy; *fz = g_sz;
        InterlockedIncrement(&g_spoofed);
        CallOriginal(self, out);
        *fx = ox; *fy = oy; *fz = oz;
        return;
    }
    CallOriginal(self, out);
}

static DWORD WINAPI Run(LPVOID) {
    InitializeCriticalSection(&g_cs);
    g_log = fopen(LOGPATH, "w");
    if (!g_log) return 0;
    L("=== spoof pid=%lu ===", GetCurrentProcessId());
    HMODULE mod = GetModuleHandleA("UserAssembly.dll");
    if (!mod) return 0;
    typedef void* (*fn_dg)();
    typedef const void** (*fn_dga)(const void*, size_t*);
    typedef void* (*fn_agi)(const void*);
    typedef void* (*fn_cfn)(void*, const char*, const char*);
    typedef void* (*fn_mfn)(void*, const char*, int);
    typedef void* (*fn_ta)(void*);
    fn_dg dg = (fn_dg)GetProcAddress(mod, "il2cpp_domain_get");
    fn_dga dga = (fn_dga)GetProcAddress(mod, "il2cpp_domain_get_assemblies");
    fn_agi agi = (fn_agi)GetProcAddress(mod, "il2cpp_assembly_get_image");
    fn_cfn cfn = (fn_cfn)GetProcAddress(mod, "il2cpp_class_from_name");
    fn_mfn mfn = (fn_mfn)GetProcAddress(mod, "il2cpp_class_get_method_from_name");
    fn_ta ta = (fn_ta)GetProcAddress(mod, "il2cpp_thread_attach");

    void* dom = NULL;
    for (int i = 0; i < 900 && !dom; i++) { dom = dg(); if (!dom) Sleep(200); }
    if (!dom) return 0;
    ta(dom);
    size_t n = 0;
    const void** asms = dga(dom, &n);
    void* img = NULL;
    for (size_t a = 0; a < n && !img; a++) {
        void* im = asms[a] ? agi(asms[a]) : NULL;
        if (!im) continue;
        if (cfn(im, "MoleMole", "GlobalActor")) img = im;
    }
    if (!img) return 0;
    void* cls = cfn(img, "Proto", "EntityMoveInfo");
    L("EntityMoveInfo=%p", cls);
    if (!cls) return 0;
    void* m = mfn(cls, "WriteTo", 1);
    L("WriteTo=%p fn=%p", m, m ? *(void**)m : 0);
    if (!m) return 0;
    g_target = *(void**)m;
    memcpy(g_saved, g_target, 5);
    g_hookfn = (void*)&Hk_EntityMoveInfo_WriteTo;
    InstallHookBytes();

    for (;;) {
        char buf[32] = {0};
        FILE* f = fopen(FLAGPATH, "rb");
        if (f) { size_t r = fread(buf, 1, sizeof(buf) - 1, f); (void)r; fclose(f); }
        InterlockedExchange(&g_on, (buf[0] == '1') ? 1 : 0);
        Sleep(500);
    }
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
