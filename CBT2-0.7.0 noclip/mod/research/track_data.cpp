// track_data.cpp - find live EntityCommonMoveData objects that hold a plausible
// world position and log how they change, so the local avatar's data can be
// identified while flying with noclip.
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
typedef struct { void* p; } Cand;
static Cand g_c[16];
static int g_n;

static int Plausible(void* obj) {
    const unsigned char* b = (const unsigned char*)obj;
    float x = *(float*)(b + 0x154), y = *(float*)(b + 0x158), z = *(float*)(b + 0x15c);
    float lx = *(float*)(b + 0x130), ly = *(float*)(b + 0x134), lz = *(float*)(b + 0x138);
    if (!(y > -100 && y < 6000)) return 0;
    if (!(x > -8000 && x < 8000 && z > -8000 && z < 8000)) return 0;
    if (fabsf(x) < 50 && fabsf(z) < 50) return 0;
    double dx = x - lx, dy = y - ly, dz = z - lz;
    if (dx * dx + dy * dy + dz * dz > 250000) return 0;
    return 1;
}
static void DumpCand(const char* tag, int i, void* obj) {
    const unsigned char* b = (const unsigned char*)obj;
    L("%s [%d] %p id=%u type=%d auth=%u tick=%u alive=%u canSync=%u pos %.2f %.2f %.2f last %.2f %.2f %.2f",
      tag, i, obj, *(unsigned*)(b + 0x40), *(int*)(b + 0x4c), (unsigned)b[0x48], (unsigned)b[0x50],
      (unsigned)b[0xcc], (unsigned)b[0x10d],
      *(float*)(b + 0x154), *(float*)(b + 0x158), *(float*)(b + 0x15c),
      *(float*)(b + 0x130), *(float*)(b + 0x134), *(float*)(b + 0x138));
}
static void Scan(void* klass) {
    SYSTEM_INFO si; GetSystemInfo(&si);
    uintptr_t addr = (uintptr_t)si.lpMinimumApplicationAddress;
    uintptr_t maxAddr = (uintptr_t)si.lpMaximumApplicationAddress;
    while (addr < maxAddr && g_n < 16) {
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery((LPCVOID)addr, &mbi, sizeof(mbi))) break;
        uintptr_t rstart = (uintptr_t)mbi.BaseAddress;
        uintptr_t rend = rstart + mbi.RegionSize;
        if (mbi.State == MEM_COMMIT && mbi.Type != MEM_IMAGE &&
            !(mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD | PAGE_EXECUTE_READ | PAGE_EXECUTE))) {
            uintptr_t p = (rstart + 7) & ~(uintptr_t)7;
            __try {
                for (; p + 8 <= rend && g_n < 16; p += 8) {
                    if (*(void**)p == klass && Readable((void*)p, 0x200) && Plausible((void*)p)) {
                        g_c[g_n].p = (void*)p;
                        g_n++;
                    }
                }
            } __except (EXCEPTION_EXECUTE_HANDLER) { }
        }
        addr = rend;
        if (rend <= rstart) break;
    }
}
static DWORD WINAPI Run(LPVOID) {
    InitializeCriticalSection(&g_cs);
    char path[MAX_PATH];
    if (!GetEnvironmentVariableA("TEMP", path, MAX_PATH)) GetTempPathA(MAX_PATH, path);
    strncat(path, "\\opencode\\track_data.log", MAX_PATH - strlen(path) - 1);
    g_log = fopen(path, "a");
    if (!g_log) return 0;
    L("=== track_data pid=%lu ===", GetCurrentProcessId());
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
    L("candidates=%d", g_n);
    for (int i = 0; i < g_n; i++) DumpCand("  cand", i, g_c[i].p);
    int tick = 0;
    for (;;) {
        Sleep(1000);
        tick++;
        L("-- tick %d", tick);
        for (int i = 0; i < g_n; i++) {
            if (!Readable(g_c[i].p, 0x200)) { L("  [%d] gone", i); continue; }
            DumpCand("  cand", i, g_c[i].p);
        }
        if (tick >= 240) break;
    }
    L("=== done ===");
    return 0;
}
BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) { DisableThreadLibraryCalls(inst);
        HANDLE h = CreateThread(NULL, 0, Run, NULL, 0, NULL); if (h) CloseHandle(h); }
    return TRUE;
}
