// hook_hp.cpp - hook candidate HP-change methods on the avatar entity, log args, skip original.
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define LOGPATH "hook_hp.log"

typedef void* (*fn_domain_get)();
typedef const void** (*fn_domain_get_assemblies)(const void*, size_t*);
typedef void* (*fn_assembly_get_image)(const void*);
typedef const char* (*fn_image_get_name)(void*);
typedef void* (*fn_class_from_name)(void*, const char*, const char*);
typedef const char* (*fn_class_get_name)(void*);
typedef void* (*fn_class_get_methods)(void*, void**);
typedef const char* (*fn_method_get_name)(const void*);
typedef uint32_t (*fn_method_get_param_count)(const void*);
typedef void* (*fn_method_get_param)(const void*, uint32_t);
typedef const char* (*fn_type_get_name)(const void*);
typedef void* (*fn_thread_attach)(void*);
typedef void (*fn_runtime_class_init)(void*);
typedef void* (*fn_class_get_method_from_name)(void*, const char*, int);

static FILE* g_log;
static CRITICAL_SECTION g_cs; static volatile LONG g_cs_ok = 0;
static void L(const char* fmt, ...) {
    if (!g_log) return;
    if (g_cs_ok) EnterCriticalSection(&g_cs);
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
    if (g_cs_ok) LeaveCriticalSection(&g_cs);
}
static HMODULE g_mod;
#define RESOLVE(v, n) do { v = (void*)GetProcAddress(g_mod, n); if (!v) L("  !! missing %s", n); } while (0)

static volatile LONG g_on = 0;

// stubs: we log first few calls per method and skip original
static volatile LONG g_hits[8];
static const char* g_names[8] = { "DDMONAOKJPM", "MLIHPBCDJAC", "OFMKNKGPAHP", "HDPAJDJGMBL",
                                   "GGJMNNFNEOG", "FEOGAPJGFPK", "GLFPPDDIMAD", "ABKLMHNPCND" };
extern "C" void __cdecl Hk0(float v, int r) { LONG n = InterlockedIncrement(&g_hits[0]); if (n <= 30) L("HIT %s v=%.3f r=%d (on=%ld)", g_names[0], v, r, g_on); }
extern "C" void __cdecl Hk1(float v) { LONG n = InterlockedIncrement(&g_hits[1]); if (n <= 30) L("HIT %s v=%.3f (on=%ld)", g_names[1], v, g_on); }
extern "C" void __cdecl Hk2(float v) { LONG n = InterlockedIncrement(&g_hits[2]); if (n <= 30) L("HIT %s v=%.3f (on=%ld)", g_names[2], v, g_on); }
extern "C" void __cdecl Hk3(int a, float v) { LONG n = InterlockedIncrement(&g_hits[3]); if (n <= 30) L("HIT %s a=%d v=%.3f (on=%ld)", g_names[3], a, v, g_on); }
extern "C" void __cdecl Hk4(int a, float v, int b) { LONG n = InterlockedIncrement(&g_hits[4]); if (n <= 30) L("HIT %s a=%d v=%.3f b=%d (on=%ld)", g_names[4], a, v, b, g_on); }
extern "C" void __cdecl Hk5(float v, int b) { LONG n = InterlockedIncrement(&g_hits[5]); if (n <= 30) L("HIT %s v=%.3f b=%d (on=%ld)", g_names[5], v, b, g_on); }
extern "C" void __cdecl Hk6(float v) { LONG n = InterlockedIncrement(&g_hits[6]); if (n <= 30) L("HIT %s v=%.3f (on=%ld)", g_names[6], v, g_on); }
extern "C" void __cdecl Hk7(float v) { LONG n = InterlockedIncrement(&g_hits[7]); if (n <= 30) L("HIT %s v=%.3f (on=%ld)", g_names[7], v, g_on); }
static void* g_stubs[8] = { (void*)&Hk0, (void*)&Hk1, (void*)&Hk2, (void*)&Hk3, (void*)&Hk4, (void*)&Hk5, (void*)&Hk6, (void*)&Hk7 };
static int g_argc[8] = { 2, 1, 1, 2, 3, 2, 1, 1 };

static void* AllocNear(uintptr_t target, size_t size) {
    SYSTEM_INFO si; GetSystemInfo(&si);
    uintptr_t gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
    uintptr_t base = target & ~(gran - 1);
    for (int i = 1; i < 2000; i++) {
        void* p = VirtualAlloc((LPVOID)(base - (uintptr_t)i * gran), size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (p) return p;
    }
    for (int i = 1; i < 2000; i++) {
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
    L("hooked %p -> %p", target, hookfn);
    return TRUE;
}

static DWORD WINAPI Run(LPVOID) {
    g_log = fopen(LOGPATH, "a");
    if (!g_log) return 0;
    InitializeCriticalSection(&g_cs); InterlockedExchange(&g_cs_ok, 1);
    L("=== hook_hp pid=%lu ===", GetCurrentProcessId());
    g_mod = GetModuleHandleA("UserAssembly.dll");
    if (!g_mod) return 0;
    fn_domain_get dg = (fn_domain_get)GetProcAddress(g_mod, "il2cpp_domain_get");
    fn_domain_get_assemblies dga = (fn_domain_get_assemblies)GetProcAddress(g_mod, "il2cpp_domain_get_assemblies");
    fn_assembly_get_image agi = (fn_assembly_get_image)GetProcAddress(g_mod, "il2cpp_assembly_get_image");
    fn_image_get_name ign = (fn_image_get_name)GetProcAddress(g_mod, "il2cpp_image_get_name");
    fn_class_from_name cfn = (fn_class_from_name)GetProcAddress(g_mod, "il2cpp_class_from_name");
    fn_class_get_method_from_name mfn = (fn_class_get_method_from_name)GetProcAddress(g_mod, "il2cpp_class_get_method_from_name");
    fn_runtime_class_init rci = (fn_runtime_class_init)GetProcAddress(g_mod, "il2cpp_runtime_class_init");
    fn_thread_attach ta = (fn_thread_attach)GetProcAddress(g_mod, "il2cpp_thread_attach");

    void* dom = NULL;
    for (int i = 0; i < 600 && !dom; i++) { dom = dg(); if (!dom) Sleep(100); }
    if (!dom) { L("no domain"); return 0; }
    ta(dom);
    size_t n = 0;
    const void** asms = dga(dom, &n);
    void* acs = NULL;
    for (size_t a = 0; a < n; a++) {
        void* img = asms[a] ? agi(asms[a]) : NULL;
        if (!img) continue;
        const char* inm = ign(img);
        if (inm && !strcmp(inm, "Assembly-CSharp.dll")) { acs = img; break; }
    }
    if (!acs) { L("no Assembly-CSharp"); return 0; }
    void* ba = cfn(acs, "MoleMole", "BaseActor");
    if (!ba) { L("no BaseActor"); return 0; }
    rci(ba);
    void* m_ent = mfn(ba, "get_entity", 0);
    if (!m_ent) { L("no get_entity"); return 0; }
    // return type class
    typedef void* (*fn_rt)(const void*);
    typedef void* (*fn_tc)(const void*);
    fn_rt mrt = (fn_rt)GetProcAddress(g_mod, "il2cpp_method_get_return_type");
    fn_tc tc = (fn_tc)GetProcAddress(g_mod, "il2cpp_type_get_class_or_element_class");
    void* ent = tc(((fn_rt)mrt)(m_ent));
    L("entity=%p", ent);
    if (!ent) return 0;
    rci(ent);
    for (int i = 0; i < 6; i++) {
        void* mi = mfn(ent, g_names[i], g_argc[i]);
        if (!mi) { L("[%d] %s not found argc=%d", i, g_names[i], g_argc[i]); continue; }
        void* fn = *(void**)mi;
        L("[%d] %s fn=%p", i, g_names[i], fn);
        InstallJump(fn, g_stubs[i]);
    }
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
