// pin_pos.cpp - EXPERIMENT: keep writing the anchor position into the live
// EntityCommonMoveData objects of authoritative entities and see whether the
// server stops rejecting the player's position.
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <math.h>

static FILE* g_log;
static CRITICAL_SECTION g_cs;
static void L(const char* fmt, ...) {
    EnterCriticalSection(&g_cs);
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
    LeaveCriticalSection(&g_cs);
}
static int Readable(const void* p, size_t n) {
    if (!p || (uintptr_t)p < 0x10000) return 0;
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery(p, &mbi, sizeof(mbi))) return 0;
    if (mbi.State != MEM_COMMIT) return 0;
    if (mbi.Protect & PAGE_NOACCESS || mbi.Protect & PAGE_GUARD) return 0;
    return (uintptr_t)p + n <= (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
}
typedef struct { void* p; float a[3]; volatile LONG on; } Pin;
static Pin g_pin[8];
static int g_np;
static volatile LONG g_stop;

static void Dump(const char* tag, void* obj, Pin* pin) {
    const unsigned char* b = (const unsigned char*)obj;
    L("%s %p id=%u pos %.2f %.2f %.2f anchor %.2f %.2f %.2f", tag, obj,
      *(unsigned*)(b + 0x40),
      *(float*)(b + 0x154), *(float*)(b + 0x158), *(float*)(b + 0x15c),
      pin->a[0], pin->a[1], pin->a[2]);
}
static void Scan(void* klass) {
    SYSTEM_INFO si; GetSystemInfo(&si);
    uintptr_t addr = (uintptr_t)si.lpMinimumApplicationAddress;
    uintptr_t maxAddr = (uintptr_t)si.lpMaximumApplicationAddress;
    while (addr < maxAddr && g_np < 8) {
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery((LPCVOID)addr, &mbi, sizeof(mbi))) break;
        uintptr_t rstart = (uintptr_t)mbi.BaseAddress;
        uintptr_t rend = rstart + mbi.RegionSize;
        if (mbi.State == MEM_COMMIT && mbi.Type != MEM_IMAGE &&
            !(mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD | PAGE_EXECUTE_READ | PAGE_EXECUTE))) {
            uintptr_t p = (rstart + 7) & ~(uintptr_t)7;
            __try {
                for (; p + 8 <= rend && g_np < 8; p += 8) {
                    if (*(void**)p != klass) continue;
                    if (!Readable((void*)p, 0x200)) continue;
                    const unsigned char* b = (const unsigned char*)p;
                    if (b[0x48] != 1 || b[0xcc] != 1) continue;   /* isAuthority && isAlive */
                    float x = *(float*)(b + 0x154), y = *(float*)(b + 0x158), z = *(float*)(b + 0x15c);
                    if (!(y > -100 && y < 6000)) continue;
                    if (!(x > -9000 && x < 9000 && z > -9000 && z < 9000)) continue;
                    if (fabsf(x) < 20 && fabsf(z) < 20) continue;
                    Pin* pin = &g_pin[g_np];
                    pin->p = (void*)p;
                    pin->a[0] = x; pin->a[1] = y; pin->a[2] = z;
                    InterlockedExchange(&pin->on, 1);
                    g_np++;
                }
            } __except (EXCEPTION_EXECUTE_HANDLER) { }
        }
        addr = rend;
        if (rend <= rstart) break;
    }
}
static DWORD WINAPI PinLoop(LPVOID) {
    while (!InterlockedCompareExchange(&g_stop, 0, 0)) {
        for (int i = 0; i < g_np; i++) {
            if (!InterlockedCompareExchange(&g_pin[i].on, 0, 0)) continue;
            void* p = g_pin[i].p;
            if (!Readable(p, 0x200)) continue;
            float* f = (float*)((unsigned char*)p + 0x154);
            f[0] = g_pin[i].a[0];
            f[1] = g_pin[i].a[1];
            f[2] = g_pin[i].a[2];
        }
        Sleep(1);
    }
    return 0;
}
static DWORD WINAPI Run(LPVOID) {
    InitializeCriticalSection(&g_cs);
    char path[MAX_PATH];
    if (!GetEnvironmentVariableA("TEMP", path, MAX_PATH)) GetTempPathA(MAX_PATH, path);
    strncat(path, "\\opencode\\pin_pos.log", MAX_PATH - strlen(path) - 1);
    g_log = fopen(path, "a");
    if (!g_log) return 0;
    L("=== pin_pos pid=%lu ===", GetCurrentProcessId());
    HMODULE mod = GetModuleHandleA("UserAssembly.dll");
    if (!mod) return 0;
    typedef void* (*fn_dg)();
    typedef const void** (*fn_dga)(const void*, size_t*);
    typedef void* (*fn_agi)(const void*);
    typedef void* (*fn_cfn)(void*, const char*, const char*);
    typedef void* (*fn_ta)(void*);
    fn_dg dg = (fn_dg)GetProcAddress(mod, "il2cpp_domain_get");
    fn_dga dga = (fn_dga)GetProcAddress(mod, "il2cpp_domain_get_assemblies");
    fn_agi agi = (fn_agi)GetProcAddress(mod, "il2cpp_assembly_get_image");
    fn_cfn cfn = (fn_cfn)GetProcAddress(mod, "il2cpp_class_from_name");
    fn_ta ta = (fn_ta)GetProcAddress(mod, "il2cpp_thread_attach");
    void* dom = NULL;
    for (int i = 0; i < 900 && !dom; i++) { dom = dg(); if (!dom) Sleep(200); }
    if (!dom) return 0;
    ta(dom);
    size_t na = 0; const void** asms = dga(dom, &na);
    void* img = NULL;
    for (size_t a = 0; a < na && !img; a++) {
        void* im = asms[a] ? agi(asms[a]) : NULL;
        if (im && cfn(im, "MoleMole", "VCHumanoidMove")) img = im;
    }
    if (!img) return 0;
    void* klass = cfn(img, "MoleMole.ThreadTask", "EntityCommonMoveData");
    L("scanning for class %p", klass);
    Scan(klass);
    L("pinned entities=%d", g_np);
    for (int i = 0; i < g_np; i++) Dump("  pin", g_pin[i].p, &g_pin[i]);
    HANDLE h = CreateThread(NULL, 0, PinLoop, NULL, 0, NULL);
    if (h) CloseHandle(h);
    for (int t = 0; t < 300; t++) {
        Sleep(2000);
        L("-- tick %d", t);
        for (int i = 0; i < g_np; i++) Dump("  pin", g_pin[i].p, &g_pin[i]);
    }
    InterlockedExchange(&g_stop, 1);
    return 0;
}
BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) { DisableThreadLibraryCalls(inst);
        HANDLE h = CreateThread(NULL, 0, Run, NULL, 0, NULL); if (h) CloseHandle(h); }
    return TRUE;
}
