// revive_probe.cpp - log who configures the death dialog (MonoReviveDialog) and a
// stack backtrace at that moment, so we can locate the client-side abyss/fail
// logic. Also logs MonoInLevelLimitRegion.SetBlackScreen calls.
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define LOGPATH "revive_probe.log"

typedef void* (*fn_domain_get)();
typedef const void** (*fn_domain_get_assemblies)(const void*, size_t*);
typedef void* (*fn_assembly_get_image)(const void*);
typedef void* (*fn_class_from_name)(void*, const char*, const char*);
typedef void* (*fn_class_get_method_from_name)(void*, const char*, int);
typedef void* (*fn_thread_attach)(void*);

static FILE* g_log;
static CRITICAL_SECTION g_cs;
static void L(const char* fmt, ...) {
    if (!g_log) return;
    EnterCriticalSection(&g_cs);
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
    LeaveCriticalSection(&g_cs);
}

static uintptr_t g_ua_base = 0, g_exe_base = 0;
static const char* modof(uintptr_t a) {
    if (g_ua_base && a >= g_ua_base && a < g_ua_base + 0x4000000ULL) return "UA";
    if (g_exe_base && a >= g_exe_base && a < g_exe_base + 0x4000000ULL) return "EXE";
    return "?";
}

static void DumpStack(const char* tag) {
    void* frames[40];
    USHORT n = RtlCaptureStackBackTrace(2, 40, frames, NULL);
    L("  stack(%s) n=%u", tag, n);
    for (USHORT i = 0; i < n; i++) {
        uintptr_t a = (uintptr_t)frames[i];
        const char* m = modof(a);
        uintptr_t base = (!strcmp(m, "UA")) ? g_ua_base : (!strcmp(m, "EXE") ? g_exe_base : 0);
        L("    [%02u] %p %s+0x%llX", i, (void*)a, m, (unsigned long long)(a - base));
    }
}

static void ReadCsString(void* s, char* out, int cap) {
    out[0] = 0;
    if (!s) { strcpy_s(out, cap, "<null>"); return; }
    int32_t len = *(int32_t*)((unsigned char*)s + 0x10);
    const uint16_t* p = (const uint16_t*)((unsigned char*)s + 0x14);
    if (len < 0 || len > 200) { strcpy_s(out, cap, "<bad len>"); return; }
    int j = 0;
    for (int i = 0; i < len && j < cap - 2; i++) out[j++] = (char)(p[i] < 128 ? p[i] : '?');
    out[j] = 0;
}

static volatile LONG g_nTips = 0, g_nCause = 0, g_nBlack = 0;

extern "C" void Hk_set_dieTips(void* self, void* value) {
    LONG n = InterlockedIncrement(&g_nTips);
    if (n <= 30) {
        char buf[256]; ReadCsString(value, buf, sizeof(buf));
        L("set_dieTips #%ld self=%p value='%s'", n, self, buf);
        DumpStack("dieTips");
    }
}
extern "C" void Hk_set_deathCause(void* self, void* value) {
    LONG n = InterlockedIncrement(&g_nCause);
    if (n <= 30) {
        char buf[256]; ReadCsString(value, buf, sizeof(buf));
        L("set_deathCauseTextID #%ld self=%p value='%s'", n, self, buf);
        DumpStack("deathCause");
    }
}
extern "C" void Hk_SetBlackScreen(void* self, float v) {
    LONG n = InterlockedIncrement(&g_nBlack);
    if (n <= 30) {
        L("SetBlackScreen #%ld self=%p v=%.3f", n, self, v);
        DumpStack("black");
    }
}

static void* AllocNear(uintptr_t target, size_t size) {
    SYSTEM_INFO si; GetSystemInfo(&si);
    uintptr_t gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
    uintptr_t base = target & ~(gran - 1);
    for (int i = 1; i < 3000; i++) {
        uintptr_t a = base - (uintptr_t)i * gran;
        if (a < 0x10000) break;
        void* p = VirtualAlloc((LPVOID)a, size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (p) return p;
    }
    for (int i = 1; i < 3000; i++) {
        void* p = VirtualAlloc((LPVOID)(base + (uintptr_t)i * gran), size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (p) return p;
    }
    return NULL;
}
static BOOL Hook(void* target, void* hookfn, const char* name) {
    if (!target) { L("hook %s: null", name); return FALSE; }
    void* cave = AllocNear((uintptr_t)target, 0x1000);
    if (!cave) { L("hook %s: no cave", name); return FALSE; }
    unsigned char* c = (unsigned char*)cave;
    c[0] = 0x48; c[1] = 0xB8; *(void**)(c + 2) = hookfn; c[10] = 0xFF; c[11] = 0xE0;
    int64_t rel = (int64_t)cave - (int64_t)((uintptr_t)target + 5);
    if (rel < INT32_MIN || rel > INT32_MAX) { L("hook %s: rel out of range", name); return FALSE; }
    unsigned char patch[5]; patch[0] = 0xE9; *(int32_t*)(patch + 1) = (int32_t)rel;
    DWORD old = 0;
    if (!VirtualProtect(target, 5, PAGE_EXECUTE_READWRITE, &old)) return FALSE;
    memcpy(target, patch, 5);
    VirtualProtect(target, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), target, 5);
    L("hooked %s at %p", name, target);
    return TRUE;
}

static DWORD WINAPI Run(LPVOID) {
    InitializeCriticalSection(&g_cs);
    g_log = fopen(LOGPATH, "w");
    if (!g_log) return 0;
    L("=== revive_probe pid=%lu ===", GetCurrentProcessId());
    g_exe_base = (uintptr_t)GetModuleHandleA(NULL);
    HMODULE ua = GetModuleHandleA("UserAssembly.dll");
    g_ua_base = (uintptr_t)ua;
    L("exe=%p UA=%p", (void*)g_exe_base, (void*)g_ua_base);
    if (!ua) return 0;
    fn_domain_get dg = (fn_domain_get)GetProcAddress(ua, "il2cpp_domain_get");
    fn_domain_get_assemblies dga = (fn_domain_get_assemblies)GetProcAddress(ua, "il2cpp_domain_get_assemblies");
    fn_assembly_get_image agi = (fn_assembly_get_image)GetProcAddress(ua, "il2cpp_assembly_get_image");
    fn_class_from_name cfn = (fn_class_from_name)GetProcAddress(ua, "il2cpp_class_from_name");
    fn_class_get_method_from_name mfn = (fn_class_get_method_from_name)GetProcAddress(ua, "il2cpp_class_get_method_from_name");
    fn_thread_attach ta = (fn_thread_attach)GetProcAddress(ua, "il2cpp_thread_attach");

    void* dom = NULL;
    for (int i = 0; i < 900 && !dom; i++) { dom = dg(); if (!dom) Sleep(200); }
    if (!dom) { L("no domain"); return 0; }
    ta(dom);
    size_t n = 0;
    const void** asms = dga(dom, &n);
    void* img = NULL;
    for (size_t a = 0; a < n && !img; a++) {
        void* im = asms[a] ? agi(asms[a]) : NULL;
        if (!im) continue;
        if (cfn(im, "MoleMole", "GlobalActor")) img = im;
    }
    if (!img) { L("no image"); return 0; }

    void* kd = cfn(img, "MoleMole", "MonoReviveDialog");
    L("MonoReviveDialog=%p", kd);
    if (kd) {
        void* m1 = mfn(kd, "set_dieTips", 1);
        void* m2 = mfn(kd, "set_deathCauseTextID", 1);
        L("set_dieTips=%p fn=%p", m1, m1 ? *(void**)m1 : 0);
        L("set_deathCauseTextID=%p fn=%p", m2, m2 ? *(void**)m2 : 0);
        if (m1) Hook(*(void**)m1, (void*)&Hk_set_dieTips, "set_dieTips");
        if (m2) Hook(*(void**)m2, (void*)&Hk_set_deathCause, "set_deathCauseTextID");
    }
    void* kl = cfn(img, "MoleMole", "MonoInLevelLimitRegion");
    L("MonoInLevelLimitRegion=%p", kl);
    if (kl) {
        void* m3 = mfn(kl, "SetBlackScreen", 1);
        L("SetBlackScreen=%p fn=%p", m3, m3 ? *(void**)m3 : 0);
        if (m3) Hook(*(void**)m3, (void*)&Hk_SetBlackScreen, "SetBlackScreen");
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
