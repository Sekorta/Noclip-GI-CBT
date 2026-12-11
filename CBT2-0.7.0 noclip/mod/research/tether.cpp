// tether.cpp - keep the outgoing avatar position inside the scene's limit
// region, so the server's checkPosition() never fails and never kills us.
//
// Hooked function: Proto.EntityMoveInfo::WriteTo(Google.Protobuf.CodedOutputStream)
// Layout:
//   EntityMoveInfo: entityId_ @0x10, motionInfo_ @0x18, sceneTime_ @0x20
//   MotionInfo:     pos_ @0x10 (Proto.Vector*)
//   Vector:         x_ @0x10, y_ @0x14, z_ @0x18
//
// Rule (while the flag is on): keep an anchor A. If the position is within R of
// A, send it as is and move A forward. If it is further away, send A instead
// (the player "stands still" from the server's point of view).
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <math.h>

#define LOGPATH "tether.log"
#define FLAGPATH "tether_want.txt"

static FILE* g_log;
static CRITICAL_SECTION g_cs;
static void L(const char* fmt, ...) {
    if (!g_log) return;
    EnterCriticalSection(&g_cs);
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
    LeaveCriticalSection(&g_cs);
}

static void* g_target = NULL;          // original WriteTo entry
static unsigned char g_saved[32];
static int g_saved_len = 0;            // prologue bytes copied
static void* g_tramp = NULL;           // executes prologue + jumps to target+len
static void* g_stub = NULL;            // near jump to our hook

static volatile LONG g_on = 0;
static volatile LONG g_calls = 0, g_spoof = 0, g_miss = 0;
static double g_R = 20.0;
static double g_A[3];
static volatile LONG g_haveA = 0;

typedef void (*fn_write)(void*, void*);

// ------------------------------------------------------- insn length ------
// Minimal x86-64 length decoder, good enough for function prologues.
static int ModRmLen(const unsigned char* p, int* rip) {
    unsigned char m = p[0];
    int mod = m >> 6, rm = m & 7;
    int len = 1;
    if (mod == 3) return len;
    if (rm == 4) {
        unsigned char sib = p[1];
        len++;
        int base = sib & 7;
        if (mod == 0 && base == 5) len += 4;      // disp32
    }
    if (mod == 1) len += 1;
    else if (mod == 2) len += 4;
    else if (mod == 0 && rm == 5) { len += 4; *rip = 1; }
    return len;
}

static int InsnLen(const unsigned char* p, int* rip, int* rel) {
    int i = 0;
    *rip = 0; *rel = 0;
    for (int guard = 0; guard < 8; guard++) {
        unsigned char b = p[i];
        if (b == 0x66 || b == 0x67 || b == 0xF2 || b == 0xF3 || b == 0xF0 ||
            (b >= 0x40 && b <= 0x4F)) { i++; continue; }
        break;
    }
    unsigned char op = p[i];
    if ((op >= 0x50 && op <= 0x5F) || op == 0x90 || op == 0xC3 || op == 0xCC) return i + 1;
    if (op >= 0xB8 && op <= 0xBF) return i + 5;
    if (op == 0x6A) return i + 2;
    if (op == 0x68) return i + 5;
    if (op == 0xE8 || op == 0xE9) { *rel = 1; return i + 5; }
    if (op == 0xEB) { *rel = 1; return i + 2; }
    if (op >= 0x70 && op <= 0x7F) { *rel = 1; return i + 2; }
    if (op == 0x0F) {
        unsigned char o2 = p[i + 1];
        if (o2 >= 0x80 && o2 <= 0x8F) { *rel = 1; return i + 6; }
        if (o2 == 0x05 || o2 == 0x31 || o2 == 0x1F || o2 == 0x10 || o2 == 0x11 ||
            o2 == 0x28 || o2 == 0x29 || o2 == 0x57 || o2 == 0x6E || o2 == 0x7E ||
            o2 == 0xB6 || o2 == 0xB7 || o2 == 0xBE || o2 == 0xBF || o2 == 0xB1) {
            int r = 0; int ml = ModRmLen(p + i + 2, &r);
            if (r) *rip = 1;
            return i + 2 + ml;
        }
        return -1;
    }
    switch (op) {
    case 0x00: case 0x01: case 0x02: case 0x03: case 0x08: case 0x09:
    case 0x0A: case 0x0B: case 0x10: case 0x11: case 0x18: case 0x19:
    case 0x20: case 0x21: case 0x28: case 0x29: case 0x30: case 0x31:
    case 0x38: case 0x39: case 0x3A: case 0x3B: case 0x63: case 0x84:
    case 0x85: case 0x86: case 0x87: case 0x88: case 0x89: case 0x8A:
    case 0x8B: case 0x8D: case 0x8F: case 0xFF:
        { int r = 0; int ml = ModRmLen(p + i + 1, &r); if (r) *rip = 1; return i + 1 + ml; }
    case 0x80: case 0x83: case 0xC0: case 0xC1: case 0xC6: case 0x6B:
        { int r = 0; int ml = ModRmLen(p + i + 1, &r); return i + 1 + ml + 1; }
    case 0x81: case 0xC7: case 0x69: case 0xF7:
        { int r = 0; int ml = ModRmLen(p + i + 1, &r); return i + 1 + ml + 4; }
    case 0xA8: return i + 2;
    case 0xA9: return i + 5;
    }
    return -1;
}

static void* AllocNear(uintptr_t target, size_t size) {
    SYSTEM_INFO si; GetSystemInfo(&si);
    uintptr_t gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
    uintptr_t base = target & ~(gran - 1);
    for (int i = 1; i < 4000; i++) {
        uintptr_t a = base - (uintptr_t)i * gran;
        if (a < 0x10000) break;
        void* p = VirtualAlloc((LPVOID)a, size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (p) return p;
    }
    for (int i = 1; i < 4000; i++) {
        void* p = VirtualAlloc((LPVOID)(base + (uintptr_t)i * gran), size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (p) return p;
    }
    return NULL;
}

extern "C" void Hk_WriteTo(void* self, void* out);

static int InstallTrampolineHook(void* target, void* hookfn, const char* name) {
    unsigned char* t = (unsigned char*)target;
    int total = 0, rip = 0, rel = 0;
    L("%s prologue:", name);
    char hex[3 * 24 + 1]; int hp = 0;
    for (int i = 0; i < 24; i++) hp += sprintf_s(hex + hp, sizeof(hex) - hp, "%02X ", t[i]);
    L("  %s", hex);
    while (total < 5) {
        int r = 0, rl = 0;
        int len = InsnLen(t + total, &r, &rl);
        if (len <= 0) { L("  decoder stuck at +%d (byte %02X)", total, t[total]); return 0; }
        if (r || rl) { L("  cannot relocate instruction at +%d (rip=%d rel=%d)", total, r, rl); return 0; }
        total += len;
    }
    L("  need %d prologue bytes", total);

    unsigned char* tramp = (unsigned char*)AllocNear((uintptr_t)target, 0x1000);
    if (!tramp) { L("  no memory near target"); return 0; }
    memcpy(tramp, t, total);
    unsigned char* p = tramp + total;
    *p++ = 0x48; *p++ = 0xB8; *(void**)p = (void*)((uintptr_t)target + total); p += 8;
    *p++ = 0xFF; *p++ = 0xE0;
    g_tramp = tramp;

    unsigned char* stub = (unsigned char*)AllocNear((uintptr_t)target, 0x1000);
    if (!stub) { L("  no memory near target (stub)"); return 0; }
    unsigned char* s = stub;
    *s++ = 0x48; *s++ = 0xB8; *(void**)s = hookfn; s += 8;
    *s++ = 0xFF; *s++ = 0xE0;
    g_stub = stub;

    memcpy(g_saved, t, total);
    g_saved_len = total;

    unsigned char patch[5];
    patch[0] = 0xE9;
    *(int32_t*)(patch + 1) = (int32_t)((int64_t)stub - (int64_t)((uintptr_t)target + 5));
    DWORD old = 0;
    if (!VirtualProtect(target, 5, PAGE_EXECUTE_READWRITE, &old)) { L("  VirtualProtect failed"); return 0; }
    memcpy(target, patch, 5);
    VirtualProtect(target, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), target, 5);
    L("  hooked %s target=%p tramp=%p stub=%p", name, target, tramp, stub);
    return 1;
}

static void Note(const char* tag, void* self) {
    uint32_t id = self ? *(uint32_t*)((unsigned char*)self + 0x10) : 0;
    void* mi = self ? *(void**)((unsigned char*)self + 0x18) : NULL;
    void* pv = mi ? *(void**)((unsigned char*)mi + 0x10) : NULL;
    if (!pv) { L("%s id=%u no-pos", tag, id); return; }
    float* f = (float*)((unsigned char*)pv + 0x10);
    L("%s id=%u pos %.2f %.2f %.2f", tag, id, f[0], f[1], f[2]);
}

extern "C" void Hk_WriteTo(void* self, void* out) {
    LONG n = InterlockedIncrement(&g_calls);
    if (g_on) {
        void* mi = *(void**)((unsigned char*)self + 0x18);
        void* pv = mi ? *(void**)((unsigned char*)mi + 0x10) : NULL;
        if (pv) {
            float* f = (float*)((unsigned char*)pv + 0x10);
            double x = f[0], y = f[1], z = f[2];
            EnterCriticalSection(&g_cs);
            if (!g_haveA) {
                g_A[0] = x; g_A[1] = y; g_A[2] = z;
                InterlockedExchange(&g_haveA, 1);
                L("anchor set %.2f %.2f %.2f", x, y, z);
            }
            double dx = x - g_A[0], dy = y - g_A[1], dz = z - g_A[2];
            double d = sqrt(dx*dx + dy*dy + dz*dz);
            int spoof = (d > g_R);
            if (!spoof) {
                g_A[0] = x; g_A[1] = y; g_A[2] = z;
            } else {
                f[0] = (float)g_A[0]; f[1] = (float)g_A[1]; f[2] = (float)g_A[2];
                InterlockedIncrement(&g_spoof);
            }
            LeaveCriticalSection(&g_cs);
            if (n <= 60 || (n % 600) == 0)
                L("move#%ld d=%.1f %s (%.1f %.1f %.1f)", n, d, spoof ? "SPOOF" : "pass", x, y, z);
        } else {
            InterlockedIncrement(&g_miss);
        }
    }
    ((fn_write)g_tramp)(self, out);
}

static DWORD WINAPI Run(LPVOID) {
    InitializeCriticalSection(&g_cs);
    g_log = fopen(LOGPATH, "w");
    if (!g_log) return 0;
    L("=== tether pid=%lu ===", GetCurrentProcessId());
    HMODULE ua = GetModuleHandleA("UserAssembly.dll");
    if (!ua) { L("no UA"); return 0; }
    typedef void* (*fn_dg)();
    typedef const void** (*fn_dga)(const void*, size_t*);
    typedef void* (*fn_agi)(const void*);
    typedef void* (*fn_cfn)(void*, const char*, const char*);
    typedef void* (*fn_mfn)(void*, const char*, int);
    typedef void* (*fn_ta)(void*);
    fn_dg dg = (fn_dg)GetProcAddress(ua, "il2cpp_domain_get");
    fn_dga dga = (fn_dga)GetProcAddress(ua, "il2cpp_domain_get_assemblies");
    fn_agi agi = (fn_agi)GetProcAddress(ua, "il2cpp_assembly_get_image");
    fn_cfn cfn = (fn_cfn)GetProcAddress(ua, "il2cpp_class_from_name");
    fn_mfn mfn = (fn_mfn)GetProcAddress(ua, "il2cpp_class_get_method_from_name");
    fn_ta ta = (fn_ta)GetProcAddress(ua, "il2cpp_thread_attach");
    if (!dg || !cfn || !mfn) { L("no api"); return 0; }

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
    void* cls = cfn(img, "Proto", "EntityMoveInfo");
    L("EntityMoveInfo=%p", cls);
    if (!cls) return 0;
    void* m = mfn(cls, "WriteTo", 1);
    if (!m) { L("no WriteTo"); return 0; }
    g_target = *(void**)m;
    L("WriteTo fn=%p", g_target);
    if (!InstallTrampolineHook(g_target, (void*)&Hk_WriteTo, "EntityMoveInfo.WriteTo")) return 0;

    for (;;) {
        char buf[32] = {0};
        FILE* f = fopen(FLAGPATH, "rb");
        if (f) { size_t r = fread(buf, 1, sizeof(buf) - 1, f); (void)r; fclose(f); }
        LONG was = g_on;
        InterlockedExchange(&g_on, (buf[0] == '1') ? 1 : 0);
        if (was != g_on) L("flag -> %ld", g_on);
        Sleep(300);
    }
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
