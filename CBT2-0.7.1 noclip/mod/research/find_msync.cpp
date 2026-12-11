// find_msync.cpp - find live MoleMole.MoveSyncTask instances in the heap and
// dump their movement fields.  MoveSyncTask looks like the struct the engine
// hands to the network layer: position @0x10, velocity @0x1c, forward @0x28,
// up @0x34, rotation @0x40, motion @0x50, time @0x88, clientSequenceId @0x90.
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
static void Dump(const char* tag, void* p) {
    const unsigned char* b = (const unsigned char*)p;
    float* pos = (float*)(b + 0x10);
    float* vel = (float*)(b + 0x1c);
    float* fwd = (float*)(b + 0x28);
    float* up = (float*)(b + 0x34);
    float* rot = (float*)(b + 0x40);
    double t = *(double*)(b + 0x88);
    unsigned seq = *(unsigned*)(b + 0x90);
    L("%s %p pos %.3f %.3f %.3f vel %.3f %.3f %.3f fwd %.3f %.3f %.3f up %.3f %.3f %.3f rot %.3f %.3f %.3f %.3f t=%.6f seq=%u",
      tag, p, pos[0], pos[1], pos[2], vel[0], vel[1], vel[2],
      fwd[0], fwd[1], fwd[2], up[0], up[1], up[2],
      rot[0], rot[1], rot[2], rot[3], t, seq);
}
static void* g_klass;
static int CollectOne(uintptr_t start, uintptr_t end, void* klass, int maxhits, int* total) {
    uintptr_t p = (start + 7) & ~(uintptr_t)7;
    int hits = 0;
    __try {
        for (; p + 8 <= end; p += 8) {
            if (*(void**)p != klass) continue;
            if (!Readable((void*)p, 0x100)) continue;
            (*total)++;
            if (hits < maxhits) { Dump("hit", (void*)p); hits++; }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { }
    return NULL;
}
static int Scan(void* klass, const char* tag) {
    SYSTEM_INFO si; GetSystemInfo(&si);
    uintptr_t addr = (uintptr_t)si.lpMinimumApplicationAddress;
    uintptr_t maxAddr = (uintptr_t)si.lpMaximumApplicationAddress;
    int total = 0;
    L("-- scan %s klass=%p", tag, klass);
    while (addr < maxAddr) {
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery((LPCVOID)addr, &mbi, sizeof(mbi))) break;
        uintptr_t rstart = (uintptr_t)mbi.BaseAddress;
        uintptr_t rend = rstart + mbi.RegionSize;
        if (mbi.State == MEM_COMMIT && mbi.Type != MEM_IMAGE &&
            !(mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD | PAGE_EXECUTE_READ | PAGE_EXECUTE))) {
            CollectOne(rstart, rend, klass, 8, &total);
        }
        addr = rend;
        if (rend <= rstart) break;
    }
    L("-- %s total=%d", tag, total);
    return total;
}
static DWORD WINAPI Run(LPVOID) {
    InitializeCriticalSection(&g_cs);
    char path[MAX_PATH];
    if (!GetEnvironmentVariableA("TEMP", path, MAX_PATH)) GetTempPathA(MAX_PATH, path);
    strncat(path, "\\opencode\\find_msync.log", MAX_PATH - strlen(path) - 1);
    g_log = fopen(path, "w");
    if (!g_log) return 0;
    L("=== find_msync pid=%lu ===", GetCurrentProcessId());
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
    void* cs = NULL;
    for (size_t a = 0; a < na && !cs; a++) {
        void* im = asms[a] ? agi(asms[a]) : NULL;
        if (!im) continue;
        // Assembly-CSharp has MoleMole types
        void* k = cfn(im, "MoleMole", "MoveSyncTask");
        if (k) { cs = im; g_klass = k; }
    }
    L("image=%p klass MoveSyncTask=%p", cs, g_klass);
    if (!g_klass) { L("MoveSyncTask not found by il2cpp_class_from_name"); return 0; }
    for (int i = 0; i < 4; i++) {
        Scan(g_klass, i == 0 ? "first" : "again");
        Sleep(1500);
    }
    L("=== done ===");
    return 0;
}
BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) { DisableThreadLibraryCalls(inst);
        HANDLE h = CreateThread(NULL, 0, Run, NULL, 0, NULL); if (h) CloseHandle(h); }
    return TRUE;
}
