// find_humanoid.cpp - locate MoleMole.VCHumanoidMoveData through managed
// reflection, then scan the heap for live instances and dump their state.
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
    L("%s %p id=%u auth=%u alive=%u canSync=%u type=%d pos %.2f %.2f %.2f last %.2f %.2f %.2f start %.2f %.2f %.2f",
      tag, p, *(unsigned*)(b + 0x40), (unsigned)b[0x48], (unsigned)b[0xcc], (unsigned)b[0x10d],
      *(int*)(b + 0x4c),
      *(float*)(b + 0x154), *(float*)(b + 0x158), *(float*)(b + 0x15c),
      *(float*)(b + 0x130), *(float*)(b + 0x134), *(float*)(b + 0x138),
      *(float*)(b + 0x124), *(float*)(b + 0x128), *(float*)(b + 0x12c));
}
static DWORD WINAPI Run(LPVOID) {
    InitializeCriticalSection(&g_cs);
    char path[MAX_PATH];
    if (!GetEnvironmentVariableA("TEMP", path, MAX_PATH)) GetTempPathA(MAX_PATH, path);
    strncat(path, "\\opencode\\find_humanoid.log", MAX_PATH - strlen(path) - 1);
    g_log = fopen(path, "w");
    if (!g_log) return 0;
    L("=== find_humanoid pid=%lu ===", GetCurrentProcessId());
    HMODULE mod = GetModuleHandleA("UserAssembly.dll");
    if (!mod) return 0;
    typedef void* (*fn_dg)();
    typedef const void** (*fn_dga)(const void*, size_t*);
    typedef void* (*fn_agi)(const void*);
    typedef void* (*fn_cfn)(void*, const char*, const char*);
    typedef void* (*fn_ta)(void*);
    typedef void* (*fn_mfn)(void*, const char*, int);
    typedef void* (*fn_inv)(void*, void*, void**, void**);
    typedef int (*fn_alen)(void*);
    typedef void* (*fn_cfst)(void*);
    typedef const char* (*fn_cname)(void*);
    typedef const char* (*fn_cns)(void*);
    fn_dg dg = (fn_dg)GetProcAddress(mod, "il2cpp_domain_get");
    fn_dga dga = (fn_dga)GetProcAddress(mod, "il2cpp_domain_get_assemblies");
    fn_agi agi = (fn_agi)GetProcAddress(mod, "il2cpp_assembly_get_image");
    fn_cfn cfn = (fn_cfn)GetProcAddress(mod, "il2cpp_class_from_name");
    fn_ta ta = (fn_ta)GetProcAddress(mod, "il2cpp_thread_attach");
    fn_mfn mfn = (fn_mfn)GetProcAddress(mod, "il2cpp_class_get_method_from_name");
    fn_inv inv = (fn_inv)GetProcAddress(mod, "il2cpp_runtime_invoke");
    fn_alen alen = (fn_alen)GetProcAddress(mod, "il2cpp_array_length");
    fn_cfst cfst = (fn_cfst)GetProcAddress(mod, "il2cpp_class_from_system_type");
    fn_cname cname = (fn_cname)GetProcAddress(mod, "il2cpp_class_get_name");
    fn_cns cns = (fn_cns)GetProcAddress(mod, "il2cpp_class_get_namespace");
    void* dom = NULL;
    for (int i = 0; i < 900 && !dom; i++) { dom = dg(); if (!dom) Sleep(200); }
    if (!dom) return 0;
    ta(dom);
    size_t na = 0; const void** asms = dga(dom, &na);
    void* mscor = NULL;
    for (size_t a = 0; a < na && !mscor; a++) {
        void* im = asms[a] ? agi(asms[a]) : NULL;
        if (im && cfn(im, "System", "String")) mscor = im;
    }
    if (!mscor) { L("no mscorlib"); return 0; }
    void* appdomain = cfn(mscor, "System", "AppDomain");
    void* assembly = cfn(mscor, "System.Reflection", "Assembly");
    void* m_current = mfn(appdomain, "get_CurrentDomain", 0);
    void* m_getasms = mfn(appdomain, "GetAssemblies", 0);
    void* m_gettypes = mfn(assembly, "GetTypes", 0);
    void* exc = NULL;
    void* domobj = inv(m_current, NULL, NULL, &exc);
    void* arr = domobj ? inv(m_getasms, domobj, NULL, &exc) : NULL;
    if (!arr) { L("no assemblies"); return 0; }
    int an = alen(arr);
    void** vec = (void**)((unsigned char*)arr + 0x20);
    void* klass = NULL;
    int types = 0;
    for (int i = 0; i < an && !klass; i++) {
        exc = NULL;
        void* ts = inv(m_gettypes, vec[i], NULL, &exc);
        if (!ts) continue;
        int tn = alen(ts);
        void** tv = (void**)((unsigned char*)ts + 0x20);
        for (int j = 0; j < tn; j++) {
            if (!tv[j]) continue;
            void* k = cfst(tv[j]);
            if (!k) continue;
            types++;
            const char* ns = cns(k);
            const char* nm = cname(k);
            if (nm && strcmp(nm, "VCHumanoidMoveData") == 0) {
                klass = k;
                L("class found: %s.%s = %p", ns ? ns : "", nm, k);
                break;
            }
        }
    }
    if (!klass) { L("VCHumanoidMoveData not found (%d types)", types); return 0; }
    SYSTEM_INFO si; GetSystemInfo(&si);
    uintptr_t addr = (uintptr_t)si.lpMinimumApplicationAddress;
    uintptr_t maxAddr = (uintptr_t)si.lpMaximumApplicationAddress;
    int hits = 0;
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
                    hits++;
                    if (hits <= 40) Dump("hit", (void*)p);
                }
            } __except (EXCEPTION_EXECUTE_HANDLER) { }
        }
        addr = rend;
        if (rend <= rstart) break;
    }
    L("=== hits=%d ===", hits);
    return 0;
}
BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) { DisableThreadLibraryCalls(inst);
        HANDLE h = CreateThread(NULL, 0, Run, NULL, 0, NULL); if (h) CloseHandle(h); }
    return TRUE;
}
