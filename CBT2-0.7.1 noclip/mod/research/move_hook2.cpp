// move_hook2.cpp - read-only recon, second attempt: hook DrawAddTask and
// CopyComparablePart of MoleMole.MoveSyncTask and log what they carry.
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

typedef void* (*fn_domain_get)();
typedef const void** (*fn_domain_get_assemblies)(const void*, size_t*);
typedef void* (*fn_assembly_get_image)(const void*);
typedef void* (*fn_class_from_name)(void*, const char*, const char*);
typedef void* (*fn_thread_attach)(void*);
typedef void* (*fn_class_get_methods)(void*, void**);
typedef const char* (*fn_method_get_name)(void*);
typedef uint32_t (*fn_method_get_param_count)(void*);
typedef void* (*fn_method_get_param)(void*, uint32_t);
typedef const char* (*fn_type_get_name)(void*);

struct Slot {
    void* target;
    void* cave;
    void* hookfn;
    unsigned char saved[5];
    volatile LONG busy;
    volatile LONG calls;
    const char* label;
};

static void WriteBytes(void* at, const unsigned char* b, size_t n) {
    DWORD old = 0;
    VirtualProtect(at, n, PAGE_EXECUTE_READWRITE, &old);
    memcpy(at, b, n);
    VirtualProtect(at, n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, n);
}

static void PatchJump(Slot* s) {
    unsigned char p[5];
    p[0] = 0xE9;
    *(int32_t*)(p + 1) = (int32_t)((uintptr_t)s->cave - ((uintptr_t)s->target + 5));
    WriteBytes(s->target, p, 5);
}

static int Install(Slot* s) {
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
    if (!s->cave) { L("no cave for %s", s->label); return 0; }
    unsigned char* c = (unsigned char*)s->cave;
    c[0] = 0x48; c[1] = 0xB8; *(void**)(c + 2) = s->hookfn; c[10] = 0xFF; c[11] = 0xE0;
    memcpy(s->saved, s->target, 5);
    PatchJump(s);
    L("hook %-20s target=%p cave=%p", s->label, s->target, s->cave);
    return 1;
}

static void CallOrig1(Slot* s, void* self, void* a) {
    if (InterlockedCompareExchange(&s->busy, 1, 0) != 0) return;
    WriteBytes(s->target, s->saved, 5);
    ((void(*)(void*, void*, void*))s->target)(self, a, NULL);
    PatchJump(s);
    InterlockedExchange(&s->busy, 0);
}

static Slot g_add, g_copy;

static void DumpBytes(const unsigned char* b, int n) {
    char line[400];
    int o = 0;
    for (int i = 0; i < n && o < (int)sizeof(line) - 6; i++)
        o += snprintf(line + o, sizeof(line) - o, "%02x", b[i]);
    L("  raw %s", line);
}

static void Hk_Add(void* self, void* v, void* mi) {
    (void)mi;
    LONG n = InterlockedIncrement(&g_add.calls);
    if (n <= 6 || (n % 300) == 0) {
        const unsigned char* b = (const unsigned char*)v;
        L("DrawAddTask #%ld self=%p v=%p", n, self, v);
        if (b) {
            __try {
                L("  floats@0 : %.2f %.2f %.2f", *(float*)(b + 0x10), *(float*)(b + 0x14), *(float*)(b + 0x18));
                L("  floats@4 : %.2f %.2f %.2f", *(float*)(b + 0x50), *(float*)(b + 0x54), *(float*)(b + 0x58));
                L("  tail      : t=%u seq=%u cs=%u rel=%u", *(uint32_t*)(b + 0x88), *(uint32_t*)(b + 0x8c), *(uint32_t*)(b + 0x90), (unsigned)b[0x94]);
                if (n <= 6) DumpBytes(b, 0x60);
            } __except (EXCEPTION_EXECUTE_HANDLER) { L("  read fault"); }
        }
    }
    CallOrig1(&g_add, self, v);
}

static void Hk_Copy(void* self, void* other, void* mi) {
    (void)mi;
    LONG n = InterlockedIncrement(&g_copy.calls);
    if (n <= 12 || (n % 300) == 0) {
        L("Copy #%ld", n);
        __try {
            L("  self  %.2f %.2f %.2f  v %.2f %.2f %.2f",
              *(float*)((unsigned char*)self + 0x10), *(float*)((unsigned char*)self + 0x14), *(float*)((unsigned char*)self + 0x18),
              *(float*)((unsigned char*)self + 0x1c), *(float*)((unsigned char*)self + 0x20), *(float*)((unsigned char*)self + 0x24));
            L("  other %.2f %.2f %.2f  v %.2f %.2f %.2f",
              *(float*)((unsigned char*)other + 0x10), *(float*)((unsigned char*)other + 0x14), *(float*)((unsigned char*)other + 0x18),
              *(float*)((unsigned char*)other + 0x1c), *(float*)((unsigned char*)other + 0x20), *(float*)((unsigned char*)other + 0x24));
            L("  self t=%u seq=%u | other t=%u seq=%u",
              *(uint32_t*)((unsigned char*)self + 0x88), *(uint32_t*)((unsigned char*)self + 0x8c),
              *(uint32_t*)((unsigned char*)other + 0x88), *(uint32_t*)((unsigned char*)other + 0x8c));
        } __except (EXCEPTION_EXECUTE_HANDLER) { L("  read fault"); }
    }
    CallOrig1(&g_copy, self, other);
}

static DWORD WINAPI Run(LPVOID) {
    InitializeCriticalSection(&g_cs);
    char path[MAX_PATH];
    DWORD n = GetEnvironmentVariableA("TEMP", path, MAX_PATH);
    if (!n) n = GetTempPathA(MAX_PATH, path);
    strncat(path, "\\opencode\\move_hook2.log", MAX_PATH - strlen(path) - 1);
    g_log = fopen(path, "w");
    if (!g_log) return 0;
    L("=== move_hook2 pid=%lu ===", GetCurrentProcessId());
    HMODULE mod = GetModuleHandleA("UserAssembly.dll");
    if (!mod) { L("no UserAssembly"); return 0; }
    fn_domain_get dg = (fn_domain_get)GetProcAddress(mod, "il2cpp_domain_get");
    fn_domain_get_assemblies dga = (fn_domain_get_assemblies)GetProcAddress(mod, "il2cpp_domain_get_assemblies");
    fn_assembly_get_image agi = (fn_assembly_get_image)GetProcAddress(mod, "il2cpp_assembly_get_image");
    fn_class_from_name cfn = (fn_class_from_name)GetProcAddress(mod, "il2cpp_class_from_name");
    fn_thread_attach ta = (fn_thread_attach)GetProcAddress(mod, "il2cpp_thread_attach");
    fn_class_get_methods gm = (fn_class_get_methods)GetProcAddress(mod, "il2cpp_class_get_methods");
    fn_method_get_param_count pc = (fn_method_get_param_count)GetProcAddress(mod, "il2cpp_method_get_param_count");
    fn_method_get_param pm = (fn_method_get_param)GetProcAddress(mod, "il2cpp_method_get_param");
    fn_type_get_name tn = (fn_type_get_name)GetProcAddress(mod, "il2cpp_type_get_name");

    void* dom = NULL;
    for (int i = 0; i < 900 && !dom; i++) { dom = dg(); if (!dom) Sleep(200); }
    if (!dom) { L("no domain"); return 0; }
    ta(dom);
    size_t na = 0;
    const void** asms = dga(dom, &na);
    void* img = NULL;
    for (size_t a = 0; a < na && !img; a++) {
        void* im = asms[a] ? agi(asms[a]) : NULL;
        if (!im) continue;
        if (cfn(im, "MoleMole", "GlobalActor")) img = im;
    }
    if (!img) { L("no image"); return 0; }
    void* ms = cfn(img, "MoleMole", "MoveSyncTask");
    if (!ms) { L("no MoveSyncTask"); return 0; }

    void* m_add = NULL, *m_copy = NULL;
    void* it = NULL;
    for (;;) {
        void* m = gm(ms, &it);
        if (!m) break;
        if (pc(m) != 1) continue;
        void* p0 = pm(m, 0);
        const char* p0n = p0 && tn(p0) ? tn(p0) : "";
        if (strstr(p0n, "Nullable")) m_add = m;
        else if (strstr(p0n, "MoveSyncTask")) m_copy = m;
    }
    L("add=%p copy=%p", m_add, m_copy);
    if (m_add) { g_add.label = "DrawAddTask"; g_add.target = *(void**)m_add; g_add.hookfn = (void*)&Hk_Add; Install(&g_add); }
    if (m_copy) { g_copy.label = "Copy"; g_copy.target = *(void**)m_copy; g_copy.hookfn = (void*)&Hk_Copy; Install(&g_copy); }
    L("=== hooks live ===");
    for (;;) {
        Sleep(3000);
        L("counts add=%ld copy=%ld", g_add.calls, g_copy.calls);
    }
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        HANDLE h = CreateThread(NULL, 0, Run, NULL, 0, NULL);
        if (h) CloseHandle(h);
    }
    return TRUE;
}
