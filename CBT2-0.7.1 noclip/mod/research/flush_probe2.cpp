// flush_probe2.cpp - hook all EntityCommonMoveTask flush methods and log the
// entity id + position they carry, so the local avatar's sync path is found.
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
typedef struct {
    const char* name;
    void* target;
    void* cave;
    unsigned char saved[5];
    CRITICAL_SECTION lock;
    volatile LONG calls;
    volatile LONG logged;
    int argc;
} Slot;
static Slot g_s[4];

static void WriteBytes(void* at, const unsigned char* b, size_t n) {
    DWORD old = 0; VirtualProtect(at, n, PAGE_EXECUTE_READWRITE, &old);
    memcpy(at, b, n); VirtualProtect(at, n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, n);
}
static void PatchJump(Slot* s) {
    unsigned char p[5]; p[0] = 0xE9;
    *(int32_t*)(p + 1) = (int32_t)((uintptr_t)s->cave - ((uintptr_t)s->target + 5));
    WriteBytes(s->target, p, 5);
}
static int Readable(const void* p, size_t n) {
    if (!p || (uintptr_t)p < 0x10000) return 0;
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery(p, &mbi, sizeof(mbi))) return 0;
    if (mbi.State != MEM_COMMIT) return 0;
    if (mbi.Protect & PAGE_NOACCESS || mbi.Protect & PAGE_GUARD) return 0;
    return (uintptr_t)p + n <= (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
}
static void DumpObj(const char* tag, void* obj) {
    const unsigned char* b = (const unsigned char*)obj;
    L("%-18s obj=%p id=%u type=%d auth=%u alive=%u canSync=%u pos %.2f %.2f %.2f last %.2f %.2f %.2f start %.2f %.2f %.2f",
      tag, obj, *(unsigned*)(b + 0x40), *(int*)(b + 0x4c), (unsigned)b[0x48], (unsigned)b[0xcc],
      (unsigned)b[0x10d],
      *(float*)(b + 0x154), *(float*)(b + 0x158), *(float*)(b + 0x15c),
      *(float*)(b + 0x130), *(float*)(b + 0x134), *(float*)(b + 0x138),
      *(float*)(b + 0x124), *(float*)(b + 0x128), *(float*)(b + 0x12c));
}
static void Note(Slot* s, void* a1) {
    LONG n = InterlockedIncrement(&s->calls);
    void* obj = Readable(a1, 8) ? *(void**)a1 : NULL;
    if (obj && Readable(obj, 0x200)) {
        LONG lg = InterlockedIncrement(&s->logged);
        if (lg <= 4 || (lg % 120) == 0) DumpObj(s->name, obj);
    }
}
static void Call2(Slot* s, void* a0, void* a1) {
    EnterCriticalSection(&s->lock);
    WriteBytes(s->target, s->saved, 5);
    ((void(*)(void*, void*))s->target)(a0, a1);
    PatchJump(s);
    LeaveCriticalSection(&s->lock);
}
static void Call3(Slot* s, void* a0, void* a1, void* a2) {
    EnterCriticalSection(&s->lock);
    WriteBytes(s->target, s->saved, 5);
    ((void(*)(void*, void*, void*))s->target)(a0, a1, a2);
    PatchJump(s);
    LeaveCriticalSection(&s->lock);
}
static void F0(void* a, void* b) { Note(&g_s[0], b); Call2(&g_s[0], a, b); }
static void F1(void* a, void* b) { Note(&g_s[1], b); Call2(&g_s[1], a, b); }
static void F2(void* a, void* b, void* c) { Note(&g_s[2], b); Call3(&g_s[2], a, b, c); }
static void F3(void* a, void* b, void* c) { Note(&g_s[3], b); Call3(&g_s[3], a, b, c); }

static void Install(Slot* s) {
    SYSTEM_INFO si; GetSystemInfo(&si);
    uintptr_t gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
    uintptr_t base = (uintptr_t)s->target & ~(uintptr_t)(gran - 1);
    for (int i = 1; i < 4000 && !s->cave; i++) {
        uintptr_t a = base - (uintptr_t)i * gran;
        if (a < 0x10000) break;
        s->cave = VirtualAlloc((LPVOID)a, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    }
    for (int i = 1; i < 4000 && !s->cave; i++)
        s->cave = VirtualAlloc((LPVOID)(base + (uintptr_t)i * gran), 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!s->cave) { L("no cave for %s", s->name); return; }
    InitializeCriticalSection(&s->lock);
    void* fn = (void*)&F0;
    if (s == &g_s[1]) fn = (void*)&F1;
    if (s == &g_s[2]) fn = (void*)&F2;
    if (s == &g_s[3]) fn = (void*)&F3;
    unsigned char* c = (unsigned char*)s->cave;
    c[0] = 0x48; c[1] = 0xB8; *(void**)(c + 2) = fn; c[10] = 0xFF; c[11] = 0xE0;
    memcpy(s->saved, s->target, 5);
    PatchJump(s);
    L("hooked %-18s argc=%d at %p", s->name, s->argc, s->target);
}

static DWORD WINAPI Run(LPVOID) {
    InitializeCriticalSection(&g_cs);
    char path[MAX_PATH];
    if (!GetEnvironmentVariableA("TEMP", path, MAX_PATH)) GetTempPathA(MAX_PATH, path);
    strncat(path, "\\opencode\\flush_probe2.log", MAX_PATH - strlen(path) - 1);
    g_log = fopen(path, "w");
    if (!g_log) return 0;
    L("=== flush_probe2 pid=%lu ===", GetCurrentProcessId());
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
    void* img = NULL;
    for (size_t a = 0; a < na && !img; a++) {
        void* im = asms[a] ? agi(asms[a]) : NULL;
        if (im && cfn(im, "MoleMole", "VCHumanoidMove")) img = im;
    }
    if (!img) { L("no image"); return 0; }
    void* k = cfn(img, "MoleMole.ThreadTask", "EntityCommonMoveTask");
    if (!k) { L("no class"); return 0; }
    /* FlushMove is already hooked by flush_probe.dll - hooking it twice would
       make both trampolines fight over the same 5 prologue bytes. */
    static const char* names[3] = { "FlushAnimatorMove", "FlushTransformMove", "FlushRigidbodyMove" };
    static const int args[3] = { 1, 2, 2 };
    for (int i = 0; i < 3; i++) {
        void* it = NULL;
        for (;;) {
            void* m = gm(k, &it);
            if (!m) break;
            const char* nm = mn(m);
            if (!nm || strcmp(nm, names[i]) != 0) continue;
            if ((int)pc(m) != args[i]) continue;
            g_s[i].name = names[i];
            g_s[i].argc = args[i];
            g_s[i].target = *(void**)m;
            Install(&g_s[i]);
            break;
        }
    }
    for (;;) {
        Sleep(4000);
        char line[256]; int o = 0; line[0] = 0;
        for (int i = 0; i < 4; i++) o += snprintf(line + o, sizeof(line) - o, "%s=%ld ", g_s[i].name ? g_s[i].name : "?", g_s[i].calls);
        L("counts %s", line);
    }
}
BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) { DisableThreadLibraryCalls(inst);
        HANDLE h = CreateThread(NULL, 0, Run, NULL, 0, NULL); if (h) CloseHandle(h); }
    return TRUE;
}
