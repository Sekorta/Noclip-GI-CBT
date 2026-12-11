// scan_data2.cpp - list every EntityCommonMoveData in the heap with id/state/pos
// and mark the ones nhits a target position (the local avatar's server position).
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
static float g_t[3];
static int g_hits;
static DWORD WINAPI Run(LPVOID) {
    InitializeCriticalSection(&g_cs);
    char path[MAX_PATH];
    if (!GetEnvironmentVariableA("TEMP", path, MAX_PATH)) GetTempPathA(MAX_PATH, path);
    strncat(path, "\\opencode\\scan_data2.log", MAX_PATH - strlen(path) - 1);
    g_log = fopen(path, "w");
    if (!g_log) return 0;
    L("=== scan_data2 pid=%lu ===", GetCurrentProcessId());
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
    if (!klass) { L("no class"); return 0; }
    g_t[0] = 2393.7f; g_t[1] = 250.1f; g_t[2] = -650.0f;
    SYSTEM_INFO si; GetSystemInfo(&si);
    uintptr_t addr = (uintptr_t)si.lpMinimumApplicationAddress;
    uintptr_t maxAddr = (uintptr_t)si.lpMaximumApplicationAddress;
    int total = 0, nhits = 0;
    while (addr < maxAddr) {
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery((LPCVOID)addr, &mbi, sizeof(mbi))) break;
        uintptr_t rstart = (uintptr_t)mbi.BaseAddress;
        uintptr_t rend = rstart + mbi.RegionSize;
        if (mbi.State == MEM_COMMIT && mbi.Type != MEM_IMAGE &&
            !(mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD | PAGE_EXECUTE_READ | PAGE_EXECUTE))) {
            uintptr_t p = (rstart + 7) & ~(uintptr_t)7;
            __try {
                for (; p + 8 <= rend; p += 8) {
                    if (*(void**)p != klass) continue;
                    if (!Readable((void*)p, 0x200)) continue;
                    const unsigned char* b = (const unsigned char*)p;
                    total++;
                    float x = *(float*)(b + 0x154), y = *(float*)(b + 0x158), z = *(float*)(b + 0x15c);
                    double d = sqrt((x - g_t[0]) * (x - g_t[0]) + (y - g_t[1]) * (y - g_t[1]) + (z - g_t[2]) * (z - g_t[2]));
                    if (d > 60) {
                        if (total <= 40)
                            L("obj %p id=%u auth=%u alive=%u canSync=%u type=%d pos %.2f %.2f %.2f d=%.0f",
                              (void*)p, *(unsigned*)(b + 0x40), (unsigned)b[0x48], (unsigned)b[0xcc],
                              (unsigned)b[0x10d], *(int*)(b + 0x4c), x, y, z, d);
                        continue;
                    }
                    nhits++;
                    L("nhits %p id=%u auth=%u alive=%u canSync=%u type=%d pos %.2f %.2f %.2f d=%.1f",
                      (void*)p, *(unsigned*)(b + 0x40), (unsigned)b[0x48], (unsigned)b[0xcc],
                      (unsigned)b[0x10d], *(int*)(b + 0x4c), x, y, z, d);
                }
            } __except (EXCEPTION_EXECUTE_HANDLER) { }
        }
        addr = rend;
        if (rend <= rstart) break;
    }
    L("=== total=%d nhits=%d ===", total, nhits);
    return 0;
}
BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) { DisableThreadLibraryCalls(inst);
        HANDLE h = CreateThread(NULL, 0, Run, NULL, 0, NULL); if (h) CloseHandle(h); }
    return TRUE;
}

