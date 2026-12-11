// probe_far.cpp - decisive pipeline test: take every live authoritative
// EntityCommonMoveData and push its position far outside the scene polygon for
// a few seconds.  If the server logs checkPosition fails, this object is what
// the client reports; if nothing happens, the sync reads something else.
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
typedef struct { void* p; float natural[3]; } Item;
static Item g_it[24];
static int g_n;
static volatile LONG g_on;

static void Scan(void* klass) {
    g_n = 0;
    SYSTEM_INFO si; GetSystemInfo(&si);
    uintptr_t addr = (uintptr_t)si.lpMinimumApplicationAddress;
    uintptr_t maxAddr = (uintptr_t)si.lpMaximumApplicationAddress;
    while (addr < maxAddr && g_n < 24) {
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery((LPCVOID)addr, &mbi, sizeof(mbi))) break;
        uintptr_t rstart = (uintptr_t)mbi.BaseAddress;
        uintptr_t rend = rstart + mbi.RegionSize;
        if (mbi.State == MEM_COMMIT && mbi.Type != MEM_IMAGE &&
            !(mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD | PAGE_EXECUTE_READ | PAGE_EXECUTE))) {
            uintptr_t p = (rstart + 7) & ~(uintptr_t)7;
            __try {
                for (; p + 8 <= rend && g_n < 24; p += 8) {
                    if (*(void**)p != klass) continue;
                    if (!Readable((void*)p, 0x200)) continue;
                    const unsigned char* b = (const unsigned char*)p;
                    if (b[0x48] != 1) continue;              /* isAuthority */
                    float x = *(float*)(b + 0x154), y = *(float*)(b + 0x158), z = *(float*)(b + 0x15c);
                    if (!(y > -100 && y < 6000)) continue;
                    if (!(x > -9000 && x < 9000 && z > -9000 && z < 9000)) continue;
                    Item* it = &g_it[g_n++];
                    it->p = (void*)p;
                    it->natural[0] = x; it->natural[1] = y; it->natural[2] = z;
                }
            } __except (EXCEPTION_EXECUTE_HANDLER) { }
        }
        addr = rend;
        if (rend <= rstart) break;
    }
}
static DWORD WINAPI Loop(LPVOID) {
    while (1) {
        if (InterlockedCompareExchange(&g_on, 0, 0)) {
            for (int i = 0; i < g_n; i++) {
                void* p = g_it[i].p;
                if (!Readable(p, 0x200)) continue;
                float* f = (float*)((unsigned char*)p + 0x154);
                f[0] = 5000.0f; f[1] = 300.0f; f[2] = -500.0f;
            }
        }
        Sleep(1);
    }
    return 0;
}
static DWORD WINAPI Run(LPVOID) {
    InitializeCriticalSection(&g_cs);
    char path[MAX_PATH];
    if (!GetEnvironmentVariableA("TEMP", path, MAX_PATH)) GetTempPathA(MAX_PATH, path);
    strncat(path, "\\opencode\\probe_far.log", MAX_PATH - strlen(path) - 1);
    g_log = fopen(path, "w");
    if (!g_log) return 0;
    L("=== probe_far pid=%lu ===", GetCurrentProcessId());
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
    if (!img) { L("no image"); return 0; }
    void* klass = cfn(img, "MoleMole.ThreadTask", "EntityCommonMoveData");
    if (!klass) { L("no class"); return 0; }
    Scan(klass);
    L("authority objects=%d", g_n);
    for (int i = 0; i < g_n; i++)
        L("  [%d] %p id=%u pos %.2f %.2f %.2f", i, g_it[i].p,
          *(unsigned*)((unsigned char*)g_it[i].p + 0x40),
          g_it[i].natural[0], g_it[i].natural[1], g_it[i].natural[2]);
    HANDLE h = CreateThread(NULL, 0, Loop, NULL, 0, NULL);
    if (h) CloseHandle(h);
    Sleep(10000);
    L("OVERRIDE ON -> 5000 300 -500");
    InterlockedExchange(&g_on, 1);
    Sleep(4000);
    InterlockedExchange(&g_on, 0);
    L("OVERRIDE OFF");
    for (int i = 0; i < 6; i++) { Sleep(1500); L("tick %d", i); }
    L("=== done ===");
    return 0;
}
BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) { DisableThreadLibraryCalls(inst);
        HANDLE h = CreateThread(NULL, 0, Run, NULL, 0, NULL); if (h) CloseHandle(h); }
    return TRUE;
}
