// move_hook_probe.cpp - read-only recon: hook the MoveSyncTask packing methods
// and log the positions they carry, to find where the client takes the avatar
// position that is later sent to the server.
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
typedef const char* (*fn_class_get_name)(void*);
typedef const char* (*fn_class_get_namespace)(void*);
typedef void* (*fn_class_get_fields)(void*, void**);
typedef const char* (*fn_field_get_name)(const void*);
typedef void* (*fn_field_get_type)(const void*);
typedef size_t (*fn_field_get_offset)(const void*);
typedef void* (*fn_type_get_class_or_element_class)(const void*);
typedef void* (*fn_method_get_return_type)(const void*);
typedef size_t (*fn_class_instance_size)(void*);

// ---- tiny 5-byte jmp hooks -------------------------------------------------
struct Slot {
    void* target;
    void* cave;
    void* hookfn;
    unsigned char saved[5];
    volatile LONG busy;
    volatile LONG calls;
    const char* label;
};
static Slot g_slots[6];
static int g_nslots = 0;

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
    if (!s->cave) { L("no cave for %s", s->label); return; }
    unsigned char* c = (unsigned char*)s->cave;
    c[0] = 0x48; c[1] = 0xB8; *(void**)(c + 2) = s->hookfn; c[10] = 0xFF; c[11] = 0xE0;
    memcpy(s->saved, s->target, 5);
    PatchJump(s);
    L("hook %-28s target=%p cave=%p", s->label, s->target, s->cave);
}

static void CallOrig0(Slot* s, void* self) {
    if (InterlockedCompareExchange(&s->busy, 1, 0) != 0) return;
    WriteBytes(s->target, s->saved, 5);
    ((void(*)(void*, void*))s->target)(self, NULL);
    PatchJump(s);
    InterlockedExchange(&s->busy, 0);
}
static void CallOrig1(Slot* s, void* self, void* a) {
    if (InterlockedCompareExchange(&s->busy, 1, 0) != 0) return;
    WriteBytes(s->target, s->saved, 5);
    ((void(*)(void*, void*, void*))s->target)(self, a, NULL);
    PatchJump(s);
    InterlockedExchange(&s->busy, 0);
}

static void LogPos(const char* what, void* p, int isNullable) {
    if (!p) { L("  %s = null", what); return; }
    float* v = (float*)((unsigned char*)p + 0x10);
    L("  %s ptr=%p pos %.2f %.2f %.2f%s", what, p, v[0], v[1], v[2], isNullable ? " (nullable)" : "");
}

// ---- hooks ----------------------------------------------------------------
static Slot* g_s_add;
static Slot* g_s_copy;
static Slot* g_s_same;

static void Hk_Add(void* self, void* nullable, void* mi) {
    (void)mi;
    LONG n = InterlockedIncrement(&g_s_add->calls);
    if (n <= 12 || (n % 200) == 0) {
        L("DrawAddTask #%ld self=%p", n, self);
        LogPos("nullable", nullable, 1);
        if (n <= 12) {
            unsigned char* b = (unsigned char*)nullable;
            if (b) L("  nullable bytes: %02x %02x %02x %02x ... tail %02x", b[0x90], b[0x91], b[0x92], b[0x93], b[0x98]);
        }
    }
    CallOrig1(g_s_add, self, nullable);
}

static void Hk_Copy(void* self, void* other, void* mi) {
    (void)mi;
    LONG n = InterlockedIncrement(&g_s_copy->calls);
    if (n <= 20 || (n % 300) == 0) {
        L("CopyComparablePart #%ld", n);
        LogPos("self ", self, 0);
        LogPos("other", other, 0);
    }
    CallOrig1(g_s_copy, self, other);
}

static void Hk_Same(void* self, void* other, void* mi) {
    (void)mi;
    InterlockedIncrement(&g_s_same->calls);
    CallOrig1(g_s_same, self, other);
}

static DWORD WINAPI Run(LPVOID) {
    InitializeCriticalSection(&g_cs);
    char path[MAX_PATH];
    DWORD n = GetEnvironmentVariableA("TEMP", path, MAX_PATH);
    if (!n) n = GetTempPathA(MAX_PATH, path);
    strncat(path, "\\opencode\\move_hook.log", MAX_PATH - strlen(path) - 1);
    g_log = fopen(path, "w");
    if (!g_log) return 0;
    L("=== move_hook pid=%lu ===", GetCurrentProcessId());
    HMODULE mod = GetModuleHandleA("UserAssembly.dll");
    if (!mod) { L("no UserAssembly"); return 0; }
    fn_domain_get dg = (fn_domain_get)GetProcAddress(mod, "il2cpp_domain_get");
    fn_domain_get_assemblies dga = (fn_domain_get_assemblies)GetProcAddress(mod, "il2cpp_domain_get_assemblies");
    fn_assembly_get_image agi = (fn_assembly_get_image)GetProcAddress(mod, "il2cpp_assembly_get_image");
    fn_class_from_name cfn = (fn_class_from_name)GetProcAddress(mod, "il2cpp_class_from_name");
    fn_thread_attach ta = (fn_thread_attach)GetProcAddress(mod, "il2cpp_thread_attach");
    fn_class_get_methods gm = (fn_class_get_methods)GetProcAddress(mod, "il2cpp_class_get_methods");
    fn_method_get_name mn = (fn_method_get_name)GetProcAddress(mod, "il2cpp_method_get_name");
    fn_method_get_param_count pc = (fn_method_get_param_count)GetProcAddress(mod, "il2cpp_method_get_param_count");
    fn_method_get_param pm = (fn_method_get_param)GetProcAddress(mod, "il2cpp_method_get_param");
    fn_type_get_name tn = (fn_type_get_name)GetProcAddress(mod, "il2cpp_type_get_name");
    fn_class_get_fields gf = (fn_class_get_fields)GetProcAddress(mod, "il2cpp_class_get_fields");
    fn_field_get_name fname = (fn_field_get_name)GetProcAddress(mod, "il2cpp_field_get_name");
    fn_field_get_type ftype = (fn_field_get_type)GetProcAddress(mod, "il2cpp_field_get_type");
    fn_field_get_offset foff = (fn_field_get_offset)GetProcAddress(mod, "il2cpp_field_get_offset");
    fn_type_get_class_or_element_class tcls = (fn_type_get_class_or_element_class)GetProcAddress(mod, "il2cpp_type_get_class_or_element_class");
    if (!gm || !cfn || !pc || !pm) { L("missing api"); return 0; }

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
    L("MoveSyncTask=%p", ms);
    if (!ms) return 0;

    void* it = NULL;
    for (;;) {
        void* m = gm(ms, &it);
        if (!m) break;
        uint32_t c = pc(m);
        void* p0 = c ? pm(m, 0) : NULL;
        const char* p0n = p0 && tn(p0) ? tn(p0) : "-";
        const char* name = mn(m);
        L("m %-24s argc=%u p0=%s fn=%p", name, c, p0n, *(void**)m);
        if (c == 1 && strstr(p0n, "Nullable")) {
            void* nc = tcls(p0);
            L("  nullable class=%p", nc);
            if (nc) {
                void* fit = NULL;
                for (;;) {
                    void* f = gf(nc, &fit);
                    if (!f) break;
                    const char* fn = fname(f);
                    void* ft = ftype(f);
                    L("  nfield %-20s off=0x%llx type=%s", fn ? fn : "?", (unsigned long long)(foff ? foff(f) : 0), ft && tn(ft) ? tn(ft) : "?");
                }
            }
        }
    }

    // resolve by structure: CopyComparablePart = 1 struct param, ret Void;
    // DrawAddTask = 1 Nullable<MoveSyncTask> param, ret Void.
    it = NULL;
    void* m_copy = NULL, *m_add = NULL, *m_same = NULL;
    for (;;) {
        void* m = gm(ms, &it);
        if (!m) break;
        uint32_t c = pc(m);
        if (c != 1) continue;
        void* p0 = pm(m, 0);
        const char* p0n = p0 && tn(p0) ? tn(p0) : "";
        if (strstr(p0n, "Nullable")) m_add = m;
        else if (strstr(p0n, "MoveSyncTask")) m_copy = m;
        (void)m_same;
        const char* name = mn(m);
        if (strstr(name, "AJHIEJPOEAG")) m_same = m;
    }
    L("resolved add=%p copy=%p", m_add, m_copy);

    static Slot s_add, s_copy, s_same;
    if (m_add) {
        s_add.label = "DrawAddTask"; s_add.target = *(void**)m_add; s_add.hookfn = (void*)&Hk_Add;
        g_s_add = &s_add; Install(&s_add);
    }
    if (m_copy) {
        s_copy.label = "CopyComparablePart"; s_copy.target = *(void**)m_copy; s_copy.hookfn = (void*)&Hk_Copy;
        g_s_copy = &s_copy; Install(&s_copy);
    }
    (void)Hk_Same; (void)g_s_same; (void)s_same;
    L("=== hooks live ===");
    for (;;) {
        Sleep(2000);
        L("counts add=%ld copy=%ld", g_s_add ? g_s_add->calls : 0, g_s_copy ? g_s_copy->calls : 0);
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
