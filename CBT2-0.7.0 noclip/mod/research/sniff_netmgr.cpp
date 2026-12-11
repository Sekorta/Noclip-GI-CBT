// sniff_netmgr.cpp - hook EGBPMHGECCB::KGJDHENIFBF (network flush) and dump the
// MemoryStream buffer that holds the outgoing messages (plaintext, pre-encode).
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
static void* g_target;
static void* g_cave;
static unsigned char g_saved[5];
static CRITICAL_SECTION g_lock;
static volatile LONG g_calls;

static void WriteBytes(void* at, const unsigned char* b, size_t n) {
    DWORD old = 0; VirtualProtect(at, n, PAGE_EXECUTE_READWRITE, &old);
    memcpy(at, b, n); VirtualProtect(at, n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, n);
}
static void PatchJump() {
    unsigned char p[5]; p[0] = 0xE9;
    *(int32_t*)(p + 1) = (int32_t)((uintptr_t)g_cave - ((uintptr_t)g_target + 5));
    WriteBytes(g_target, p, 5);
}
static int Readable(const void* p, size_t n) {
    if (!p || (uintptr_t)p < 0x10000) return 0;
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery(p, &mbi, sizeof(mbi))) return 0;
    if (mbi.State != MEM_COMMIT) return 0;
    if (mbi.Protect & PAGE_NOACCESS || mbi.Protect & PAGE_GUARD) return 0;
    return (uintptr_t)p + n <= (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
}
static void InspectStream(LONG n, void* self) {
    if (!Readable((unsigned char*)self + 0x70, 8)) { L("#%ld self=%p unreadable", n, self); return; }
    void* ms = *(void**)((unsigned char*)self + 0x70);
    if (!ms || !Readable(ms, 0x40)) { L("#%ld ms=%p unreadable", n, ms); return; }
    int length = *(int*)((unsigned char*)ms + 0x18);
    int pos = *(int*)((unsigned char*)ms + 0x30);
    void* buf = *(void**)((unsigned char*)ms + 0x20);
    L("#%ld ms=%p len=%d pos=%d buf=%p", n, ms, length, pos, buf);
    if (!buf || !Readable(buf, 0x20)) return;
    int alen = *(int*)((unsigned char*)buf + 24);
    unsigned char* d = (unsigned char*)buf + 32;
    if (alen > 0 && alen < 65536 && Readable(d, alen)) {
        int lim = alen < 256 ? alen : 256;
        char hex[1200]; int o = 0;
        for (int i = 0; i < lim; i++) {
            o += snprintf(hex + o, sizeof(hex) - o, "%02X ", d[i]);
            if ((i % 32) == 31) { L("   %s", hex); o = 0; hex[0] = 0; }
        }
        if (o) L("   %s", hex);
        for (int off = 0; off + 12 <= alen; off += 4) {
            float x = *(float*)(d + off), y = *(float*)(d + off + 4), z = *(float*)(d + off + 8);
            if (x > -20000 && x < 20000 && y > -20000 && y < 20000 && z > -20000 && z < 20000 &&
                !(x == 0 && y == 0 && z == 0) && (x > 300 || x < -300 || z > 300 || z < -300))
                L("   f +0x%03x: %.3f %.3f %.3f", off, x, y, z);
        }
    }
}
static void Hooked(void* self) {
    LONG n = InterlockedIncrement(&g_calls);
    if (n <= 6 || (n % 200) == 0) InspectStream(n, self);
    EnterCriticalSection(&g_lock);
    WriteBytes(g_target, g_saved, 5);
    ((void(*)(void*))g_target)(self);
    PatchJump();
    LeaveCriticalSection(&g_lock);
}
static DWORD WINAPI Run(LPVOID) {
    InitializeCriticalSection(&g_cs);
    InitializeCriticalSection(&g_lock);
    char path[MAX_PATH];
    if (!GetEnvironmentVariableA("TEMP", path, MAX_PATH)) GetTempPathA(MAX_PATH, path);
    strncat(path, "\\opencode\\sniff_netmgr.log", MAX_PATH - strlen(path) - 1);
    g_log = fopen(path, "w");
    if (!g_log) return 0;
    L("=== sniff_netmgr pid=%lu ===", GetCurrentProcessId());
    HMODULE mod = GetModuleHandleA("UserAssembly.dll");
    if (!mod) return 0;
    typedef void* (*fn_dg)();
    typedef const void** (*fn_dga)(const void*, size_t*);
    typedef void* (*fn_agi)(const void*);
    typedef void* (*fn_cfn)(void*, const char*, const char*);
    typedef void* (*fn_ta)(void*);
    typedef void* (*fn_gm)(void*, void**);
    typedef const char* (*fn_mn)(void*);
    typedef uint32_t (*fn_pc)(void*);
    fn_dg dg = (fn_dg)GetProcAddress(mod, "il2cpp_domain_get");
    fn_dga dga = (fn_dga)GetProcAddress(mod, "il2cpp_domain_get_assemblies");
    fn_agi agi = (fn_agi)GetProcAddress(mod, "il2cpp_assembly_get_image");
    fn_cfn cfn = (fn_cfn)GetProcAddress(mod, "il2cpp_class_from_name");
    fn_ta ta = (fn_ta)GetProcAddress(mod, "il2cpp_thread_attach");
    fn_gm gm = (fn_gm)GetProcAddress(mod, "il2cpp_class_get_methods");
    fn_mn mn = (fn_mn)GetProcAddress(mod, "il2cpp_method_get_name");
    fn_pc pc = (fn_pc)GetProcAddress(mod, "il2cpp_method_get_param_count");
    void* dom = NULL;
    for (int i = 0; i < 900 && !dom; i++) { dom = dg(); if (!dom) Sleep(200); }
    if (!dom) return 0;
    ta(dom);
    size_t na = 0; const void** asms = dga(dom, &na);
    void* k = NULL;
    for (size_t a = 0; a < na && !k; a++) {
        void* im = asms[a] ? agi(asms[a]) : NULL;
        if (im) k = cfn(im, "", "EGBPMHGECCB");
    }
    if (!k) { L("no class"); return 0; }
    void* it = NULL;
    for (;;) {
        void* m = gm(k, &it);
        if (!m) break;
        const char* nm = mn(m);
        if (!nm || strcmp(nm, "KGJDHENIFBF") != 0) continue;
        if (pc(m) != 0) continue;
        g_target = *(void**)m;
        break;
    }
    if (!g_target) { L("method not found"); return 0; }
    SYSTEM_INFO si; GetSystemInfo(&si);
    uintptr_t gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
    uintptr_t base = (uintptr_t)g_target & ~(uintptr_t)(gran - 1);
    for (int i = 1; i < 4000 && !g_cave; i++) {
        uintptr_t a = base - (uintptr_t)i * gran;
        if (a < 0x10000) break;
        g_cave = VirtualAlloc((LPVOID)a, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    }
    for (int i = 1; i < 4000 && !g_cave; i++)
        g_cave = VirtualAlloc((LPVOID)(base + (uintptr_t)i * gran), 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!g_cave) { L("no cave"); return 0; }
    unsigned char* c = (unsigned char*)g_cave;
    c[0] = 0x48; c[1] = 0xB8; *(void**)(c + 2) = (void*)&Hooked; c[10] = 0xFF; c[11] = 0xE0;
    memcpy(g_saved, g_target, 5);
    PatchJump();
    L("hooked KGJDHENIFBF at %p", g_target);
    for (;;) {
        Sleep(5000);
        L("counts %ld", g_calls);
    }
}
BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) { DisableThreadLibraryCalls(inst);
        HANDLE h = CreateThread(NULL, 0, Run, NULL, 0, NULL); if (h) CloseHandle(h); }
    return TRUE;
}
