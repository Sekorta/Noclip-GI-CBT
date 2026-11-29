// noclip3.cpp - Genshin CBT 1.3 client-side noclip / free-fly (v2).
//
// v1 fix: key polling moved to the loader thread (GetAsyncKeyState is
// thread-independent for the 0x8000 bit), plus diagnostics:
//   * heartbeat with hook call count,
//   * re-verify the deltaTime patch byte and re-install it if it vanished,
//   * log every toggle with the avatar position.
//
// Toggle: F8 (or Numpad 0).  Move: WASD, Space/Ctrl up/down, Shift = fast.
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <math.h>

#pragma comment(lib, "user32.lib")

#define LOGPATH "noclip10.log"

typedef void* (*fn_domain_get)();
typedef const void** (*fn_domain_get_assemblies)(const void*, size_t*);
typedef void* (*fn_assembly_get_image)(const void*);
typedef const char* (*fn_image_get_name)(void*);
typedef void* (*fn_class_from_name)(void*, const char*, const char*);
typedef const void* (*fn_class_get_method_from_name)(void*, const char*, int);
typedef void* (*fn_runtime_invoke)(const void*, void*, void**, void**);
typedef void* (*fn_object_unbox)(void*);
typedef void* (*fn_object_get_class)(void*);
typedef const char* (*fn_class_get_name)(void*);
typedef const char* (*fn_class_get_namespace)(void*);
typedef void* (*fn_class_get_type)(void*);
typedef void* (*fn_type_get_object)(const void*);
typedef uint32_t (*fn_array_length)(void*);
typedef void* (*fn_thread_attach)(void*);
typedef void* (*fn_class_get_parent)(void*);
typedef int32_t (*fn_string_length)(void*);
typedef uint16_t* (*fn_string_chars)(void*);

static FILE* g_log;
static CRITICAL_SECTION g_logcs;
static volatile LONG g_cs_ready = 0;
static void L(const char* fmt, ...) {
    if (!g_log) return;
    if (g_cs_ready) EnterCriticalSection(&g_logcs);
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
    if (g_cs_ready) LeaveCriticalSection(&g_logcs);
}

static HMODULE g_mod;
static void* P_domain_get;
static void* P_domain_get_assemblies;
static void* P_assembly_get_image;
static void* P_image_get_name;
static void* P_class_from_name;
static void* P_class_get_method_from_name;
static void* P_runtime_invoke;
static void* P_object_unbox;
static void* P_object_get_class;
static void* P_class_get_name;
static void* P_class_get_namespace;
static void* P_class_get_type;
static void* P_type_get_object;
static void* P_array_length;
static void* P_thread_attach;
static void* P_class_get_parent;
static void* P_string_chars;
static void* P_string_length;

#define RESOLVE(v, n) do { v = (void*)GetProcAddress(g_mod, n); if (!v) L("  !! missing %s", n); } while (0)

static void* g_unity;
static void* g_objcls;
static DWORD g_worker_tid;
static DWORD g_main_tid;
static volatile LONG g_setup_done;
static volatile LONG g_in_hook;
static volatile LONG g_calls;

static void* g_trcls;
static void* g_rbcls;
static void* M_cam_get_main;
static void* M_find_objects;
static void* M_tr_setpos;
static void* M_tr_getpos;
static void* M_tr_getfwd;
static void* M_tr_getright;
static void* M_go_get_name;
static void* M_comp_get_transform;
static void* M_comp_get_gameobject;
static void* M_rb_set_kinematic;
static void* M_rb_set_gravity;
static void* M_rb_set_collisions;
static void* M_rb_set_velocity;

static void* g_fn = NULL;              // Time.get_deltaTime methodPointer
static volatile LONG g_on = 0;
static volatile LONG g_applied = 0;
static volatile LONG g_moves = 0;
static double g_lastTarget[3] = { 0, 0, 0 };
static void* g_camtr = NULL;
static void* g_tr = NULL;
static void* g_rb = NULL;

// --- per-thread trust: only the thread Unity allows managed calls from (the
// main thread) may run the mod logic.  Determined by trial, cached per tid.
static LONG g_tids[16];
static volatile LONG g_tstate[16];

static const void* FindMethod(void* klass, const char* name, int argc) {
    void* k = klass;
    for (int d = 0; k && d < 16; d++) {
        const void* m = ((fn_class_get_method_from_name)P_class_get_method_from_name)(k, name, argc);
        if (m) return m;
        k = ((fn_class_get_parent)P_class_get_parent)(k);
    }
    return NULL;
}

static void* Call0(void* obj, const void* m) {
    if (!m) return NULL;
    void* exc = NULL;
    return ((fn_runtime_invoke)P_runtime_invoke)(m, obj, NULL, &exc);
}
static void* Call0Exc(void* obj, const void* m, void** out_exc) {
    void* exc = NULL;
    void* r = m ? ((fn_runtime_invoke)P_runtime_invoke)(m, obj, NULL, &exc) : NULL;
    if (out_exc) *out_exc = exc;
    return r;
}

static int ThreadTrusted(DWORD tid) {
    int slot = -1;
    for (int i = 0; i < 16; i++) {
        if (g_tids[i] == (LONG)tid) { slot = i; break; }
        if (g_tids[i] == 0) {
            if (InterlockedCompareExchange(&g_tids[i], (LONG)tid, 0) == 0) { slot = i; break; }
            if (g_tids[i] == (LONG)tid) { slot = i; break; }
        }
    }
    if (slot < 0) return 0;
    LONG st = g_tstate[slot];
    if (st == 0) {
        void* exc = NULL;
        void* cam = Call0Exc(NULL, M_cam_get_main, &exc);
        st = (exc == NULL && cam != NULL) ? 1 : 2;
        InterlockedExchange(&g_tstate[slot], st);
        L("thread %lu trust=%ld cam=%p exc=%p", tid, st, cam, exc);
    }
    return st == 1;
}
static void* Call1(void* obj, const void* m, void* a0) {
    if (!m) return NULL;
    void* args[1] = { a0 };
    void* exc = NULL;
    return ((fn_runtime_invoke)P_runtime_invoke)(m, obj, args, &exc);
}
static void* OnObj(void* obj, const void* m) {
    if (!obj || !m) return NULL;
    void* exc = NULL;
    return ((fn_runtime_invoke)P_runtime_invoke)(m, obj, NULL, &exc);
}
static int InvokeVec3(void* obj, const void* m, double out[3]) {
    if (!obj || !m) return 0;
    void* exc = NULL;
    void* r = ((fn_runtime_invoke)P_runtime_invoke)(m, obj, NULL, &exc);
    if (!r) return 0;
    float* v = (float*)((fn_object_unbox)P_object_unbox)(r);
    if (!v) return 0;
    out[0] = v[0]; out[1] = v[1]; out[2] = v[2];
    return 1;
}
static void SetBool(const void* m, void* obj, int v) {
    if (!m || !obj) return;
    unsigned char b = v ? 1 : 0;
    void* args[1] = { &b };
    void* exc = NULL;
    ((fn_runtime_invoke)P_runtime_invoke)(m, obj, args, &exc);
}
static void SetVec3(const void* m, void* obj, float x, float y, float z) {
    if (!m || !obj) return;
    float v[3] = { x, y, z };
    void* args[1] = { v };
    void* exc = NULL;
    ((fn_runtime_invoke)P_runtime_invoke)(m, obj, args, &exc);
}
static void StrOf(void* str, char* out, int cap) {
    out[0] = 0;
    if (!str || !P_string_chars || !P_string_length) return;
    int32_t len = ((fn_string_length)P_string_length)(str);
    uint16_t* ch = ((fn_string_chars)P_string_chars)(str);
    if (!ch || len < 0) return;
    if (len > cap - 1) len = cap - 1;
    for (int i = 0; i < len; i++) out[i] = (char)(ch[i] & 0xFF);
    out[len] = 0;
}

static int Resolve(void) {
    void* camobj = Call0(NULL, M_cam_get_main);
    if (!camobj) { static LONG c = 0; if (InterlockedIncrement(&c) < 6) L("resolve: camera null"); g_tr = NULL; g_rb = NULL; return 0; }
    g_camtr = OnObj(camobj, M_comp_get_transform);
    double cam[3] = { 0, 0, 0 };
    if (g_camtr) InvokeVec3(g_camtr, M_tr_getpos, cam);

    void* rbtype = ((fn_type_get_object)P_type_get_object)(((fn_class_get_type)P_class_get_type)(g_rbcls));
    void* arr = Call1(NULL, M_find_objects, rbtype);
    if (!arr) { static LONG c = 0; if (InterlockedIncrement(&c) < 6) L("resolve: no rb array (cam=%p)", camobj); g_tr = NULL; g_rb = NULL; return 0; }
    uint32_t n = ((fn_array_length)P_array_length)(arr);
    char** elems = (char**)((char*)arr + 32);

    void* besttr = NULL; void* bestrb = NULL; double bestd = 1e18;
    char bestname[160] = "?";
    int nav = 0;
    for (uint32_t i = 0; i < n; i++) {
        void* rb = elems[i]; if (!rb) continue;
        void* tr = OnObj(rb, M_comp_get_transform); if (!tr) continue;
        void* go = OnObj(rb, M_comp_get_gameobject);
        char name[160] = "?";
        StrOf(OnObj(go, M_go_get_name), name, sizeof(name));
        if (!strstr(name, "Avatar")) continue;
        nav++;
        double p[3];
        if (!InvokeVec3(tr, M_tr_getpos, p)) continue;
        double d = sqrt((p[0]-cam[0])*(p[0]-cam[0]) + (p[1]-cam[1])*(p[1]-cam[1]) + (p[2]-cam[2])*(p[2]-cam[2]));
        if (d < bestd) { bestd = d; besttr = tr; bestrb = rb; _snprintf_s(bestname, sizeof(bestname), _TRUNCATE, "%s", name); }
    }
    if (!besttr) {
        static LONG c = 0;
        if (InterlockedIncrement(&c) < 6) L("resolve: no Avatar rb (count=%u cam=%p campos %.1f %.1f %.1f)", n, camobj, cam[0], cam[1], cam[2]);
        g_tr = NULL; g_rb = NULL; return 0;
    }
    g_tr = besttr; g_rb = bestrb;
    static LONG okc = 0;
    if (InterlockedIncrement(&okc) < 4) L("resolve ok: '%s' d=%.1f nav=%d", bestname, bestd, nav);
    return 1;
}

static void ApplyDisable(void) {
    if (!g_rb) return;
    SetBool(M_rb_set_kinematic, g_rb, 1);
    SetBool(M_rb_set_gravity, g_rb, 0);
    SetBool(M_rb_set_collisions, g_rb, 0);
    SetVec3(M_rb_set_velocity, g_rb, 0, 0, 0);
}
static void ApplyRestore(void) {
    if (!g_rb) return;
    SetBool(M_rb_set_kinematic, g_rb, 0);
    SetBool(M_rb_set_gravity, g_rb, 1);
    SetBool(M_rb_set_collisions, g_rb, 1);
}

static void Tick(void) {
    LARGE_INTEGER q, f;
    QueryPerformanceCounter(&q);
    static LONGLONG freq = 0;
    static LONGLONG last = 0;
    static LONGLONG lastScan = 0;
    if (!freq) { QueryPerformanceFrequency(&f); freq = f.QuadPart; }

    LONGLONG now = q.QuadPart;
    if (!last) last = now;
    double dt = (double)(now - last) / (double)freq;
    if (dt < 0.004) return;
    last = now;
    if (dt > 0.1) dt = 0.1;

    { static LONG tc = 0; LONG t2 = InterlockedIncrement(&tc);
      if ((t2 % 200) == 0) L("dbg tick %ld on=%ld applied=%ld freq=%lld", t2, g_on, g_applied, (long long)freq); }

    if (!g_on) {
        if (InterlockedCompareExchange(&g_applied, 0, 0) == 1) {
            InterlockedExchange(&g_applied, 0);
            if (Resolve()) ApplyRestore();
            L("restored physics");
        }
        return;
    }

    { static LONG ent2 = 0; LONG e2 = InterlockedIncrement(&ent2); if (e2 <= 6) L("dbg on-body #%ld applied=%ld", e2, g_applied); }

    if (!g_applied) {
        static LONG ent = 0;
        LONG e = InterlockedIncrement(&ent);
        if (e <= 6) L("dbg applied-branch #%ld: on=%ld camtr=%p rbres=%d", e, g_on, g_camtr, 0);
        if (Resolve()) {
            double p[3];
            InvokeVec3(g_tr, M_tr_getpos, p);
            ApplyDisable();
            InterlockedExchange(&g_applied, 1);
            L("applied: pos %.2f %.2f %.2f", p[0], p[1], p[2]);
        } else {
            if (e <= 6) L("dbg applied-branch #%ld: Resolve failed", e);
            return;
        }
    }

    if (q.QuadPart - lastScan > freq / 6) {
        lastScan = q.QuadPart;
        if (Resolve()) ApplyDisable(); else return;
    }
    if (!g_tr) return;

    int kW = (GetAsyncKeyState('W') & 0x8000) != 0;
    int kS = (GetAsyncKeyState('S') & 0x8000) != 0;
    int kA = (GetAsyncKeyState('A') & 0x8000) != 0;
    int kD = (GetAsyncKeyState('D') & 0x8000) != 0;
    int kUp = (GetAsyncKeyState(VK_SPACE) & 0x8000) != 0;
    int kDn = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
    int kFast = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;

    double cur[3];
    if (!InvokeVec3(g_tr, M_tr_getpos, cur)) return;

    float F = (float)(kW - kS);
    float R = (float)(kD - kA);
    float U = (float)(kUp - kDn);
    if (F == 0 && R == 0 && U == 0) { ApplyDisable(); return; }

    double fwd[3] = { 0, 0, 1 }, right[3] = { 1, 0, 0 };
    if (g_camtr) {
        InvokeVec3(g_camtr, M_tr_getfwd, fwd);
        InvokeVec3(g_camtr, M_tr_getright, right);
    }
    double fx = fwd[0], fz = fwd[2];
    double flen = sqrt(fx*fx + fz*fz);
    if (flen < 1e-3) { fx = 0; fz = 1; flen = 1; }
    fx /= flen; fz /= flen;
    double rx = right[0], rz = right[2];
    double rlen = sqrt(rx*rx + rz*rz);
    if (rlen < 1e-3) { rx = 1; rz = 0; rlen = 1; }
    rx /= rlen; rz /= rlen;

    double dx = fx * F + rx * R;
    double dy = U;
    double dz = fz * F + rz * R;
    double dlen = sqrt(dx*dx + dy*dy + dz*dz);
    if (dlen < 1e-6) return;
    dx /= dlen; dy /= dlen; dz /= dlen;

    double speed = kFast ? 60.0 : 15.0;
    double step = speed * dt;
    float nx = (float)(cur[0] + dx*step);
    float ny = (float)(cur[1] + dy*step);
    float nz = (float)(cur[2] + dz*step);
    SetVec3(M_tr_setpos, g_tr, nx, ny, nz);

    double drift = sqrt((cur[0]-g_lastTarget[0])*(cur[0]-g_lastTarget[0]) +
                        (cur[1]-g_lastTarget[1])*(cur[1]-g_lastTarget[1]) +
                        (cur[2]-g_lastTarget[2])*(cur[2]-g_lastTarget[2]));
    g_lastTarget[0] = nx; g_lastTarget[1] = ny; g_lastTarget[2] = nz;
    LONG mv = InterlockedIncrement(&g_moves);
    if ((mv % 30) == 0)
        L("move #%ld F%.0f R%.0f U%.0f dt=%.3f cur %.2f %.2f %.2f -> %.2f %.2f %.2f drift_from_last=%.2f",
          mv, F, R, U, dt, cur[0], cur[1], cur[2], nx, ny, nz, drift);

    ApplyDisable();
}

static void SelfTest(void) {
    if (!Resolve()) { L("selftest: no avatar found"); return; }
    double a[3] = { 0, 0, 0 }, b[3] = { 0, 0, 0 };
    double fwd[3] = { 0, 0, 0 }, right[3] = { 0, 0, 0 };
    if (!InvokeVec3(g_tr, M_tr_getpos, a)) { L("selftest: getpos failed"); return; }
    InvokeVec3(g_camtr, M_tr_getfwd, fwd);
    InvokeVec3(g_camtr, M_tr_getright, right);
    SetVec3(M_tr_setpos, g_tr, (float)a[0], (float)a[1], (float)a[2]);
    if (!InvokeVec3(g_tr, M_tr_getpos, b)) { L("selftest: getpos#2 failed"); return; }
    L("selftest: pos %.2f %.2f %.2f -> %.2f %.2f %.2f", a[0], a[1], a[2], b[0], b[1], b[2]);
    L("selftest: cam fwd %.2f %.2f %.2f right %.2f %.2f %.2f",
      fwd[0], fwd[1], fwd[2], right[0], right[1], right[2]);
    L("selftest: %s", (fabs(a[0]-b[0]) < 0.01 && fabs(a[1]-b[1]) < 0.01 && fabs(a[2]-b[2]) < 0.01)
                        ? "OK" : "MISMATCH");
}

extern "C" float __cdecl Hook_deltaTime() {
    LONG in = InterlockedIncrement(&g_in_hook);
    if (in == 1) {
        DWORD tid = GetCurrentThreadId();
        InterlockedIncrement(&g_calls);
        if (ThreadTrusted(tid)) {
            if (g_main_tid == 0) InterlockedExchange((LONG*)&g_main_tid, (LONG)tid);
            if (InterlockedCompareExchange(&g_setup_done, 0, 0) == 0) {
                InterlockedExchange(&g_setup_done, 1);
                L("hook is live on trusted thread %lu", tid);
                SelfTest();
            }
            Tick();
        }
    }
    InterlockedDecrement(&g_in_hook);
    return 0.0166667f;
}

static void* AllocNear(uintptr_t target, size_t size) {
    SYSTEM_INFO si; GetSystemInfo(&si);
    uintptr_t gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
    uintptr_t base = target & ~(gran - 1);
    for (int i = 1; i < 800; i++) {
        uintptr_t a = base - (uintptr_t)i * gran;
        if (a < 0x10000) break;
        void* p = VirtualAlloc((LPVOID)a, size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (p) return p;
    }
    for (int i = 1; i < 800; i++) {
        void* p = VirtualAlloc((LPVOID)(base + (uintptr_t)i * gran), size,
                               MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (p) return p;
    }
    return NULL;
}
static unsigned char* FindCave(size_t need) {
    unsigned char* base = (unsigned char*)g_mod;
    IMAGE_DOS_HEADER* dos = (IMAGE_DOS_HEADER*)base;
    IMAGE_NT_HEADERS* nt = (IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return NULL;
    IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    unsigned char* best = NULL; size_t best_len = 0;
    unsigned char* best_any = NULL; size_t best_any_len = 0;
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        if (!(sec[i].Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        unsigned char* s = base + sec[i].VirtualAddress;
        size_t len = sec[i].Misc.VirtualSize;
        size_t run = 0; unsigned char cur = 0; unsigned char* start = NULL;
        for (size_t j = 0; j < len; j++) {
            unsigned char b = s[j];
            if (b == 0xCC || b == 0x90 || b == 0x00) {
                if (run == 0 || b != cur) { cur = b; run = 1; start = s + j; }
                else run++;
                if (run > best_any_len) { best_any_len = run; best_any = start; }
                if (cur != 0x00 && run > best_len) { best_len = run; best = start; }
            } else run = 0;
        }
    }
    if (best_len >= need) return best;
    if (best_any_len >= need) return best_any;
    return NULL;
}

static BOOL InstallHook(void* fn) {
    uintptr_t target = (uintptr_t)fn;
    void* cave = AllocNear(target, 0x1000);
    if (!cave) {
        for (int i = 0; i < 512 && !cave; i++) {
            void* q = VirtualAlloc(NULL, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
            if (!q) break;
            int64_t d = (int64_t)q - (int64_t)(target + 5);
            if (d >= INT32_MIN && d <= INT32_MAX) cave = q;
            else VirtualFree(q, 0, MEM_RELEASE);
        }
    }
    if (!cave) {
        unsigned char* c = FindCave(16);
        if (c) { DWORD o = 0; if (VirtualProtect(c, 16, PAGE_EXECUTE_READWRITE, &o)) cave = c; }
    }
    if (!cave) { L("no code cave"); return FALSE; }
    unsigned char* c = (unsigned char*)cave;
    c[0] = 0x48; c[1] = 0xB8;
    *(void**)(c + 2) = (void*)&Hook_deltaTime;
    c[10] = 0xFF; c[11] = 0xE0;
    int64_t rel = (int64_t)cave - (int64_t)(target + 5);
    if (rel < INT32_MIN || rel > INT32_MAX) { L("out of range"); return FALSE; }
    unsigned char patch[5];
    patch[0] = 0xE9;
    *(int32_t*)(patch + 1) = (int32_t)rel;
    DWORD old = 0;
    if (!VirtualProtect(fn, 5, PAGE_EXECUTE_READWRITE, &old)) return FALSE;
    memcpy(fn, patch, 5);
    VirtualProtect(fn, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), fn, 5);
    L("hook installed at %p -> %p", fn, cave);
    return TRUE;
}

static void CacheMethods(void) {
    void* cam_cls = ((fn_class_from_name)P_class_from_name)(g_unity, "UnityEngine", "Camera");
    void* comp_cls = ((fn_class_from_name)P_class_from_name)(g_unity, "UnityEngine", "Component");
    void* go_cls = ((fn_class_from_name)P_class_from_name)(g_unity, "UnityEngine", "GameObject");
    g_trcls = ((fn_class_from_name)P_class_from_name)(g_unity, "UnityEngine", "Transform");
    g_rbcls = ((fn_class_from_name)P_class_from_name)(g_unity, "UnityEngine", "Rigidbody");

    M_cam_get_main = (void*)FindMethod(cam_cls, "get_main", 0);
    M_find_objects = (void*)FindMethod(g_objcls, "FindObjectsOfType", 1);
    M_comp_get_transform = (void*)FindMethod(comp_cls, "get_transform", 0);
    M_comp_get_gameobject = (void*)FindMethod(comp_cls, "get_gameObject", 0);
    M_go_get_name = (void*)FindMethod(go_cls, "get_name", 0);
    M_tr_setpos = (void*)FindMethod(g_trcls, "set_position", 1);
    M_tr_getpos = (void*)FindMethod(g_trcls, "get_position", 0);
    M_tr_getfwd = (void*)FindMethod(g_trcls, "get_forward", 0);
    M_tr_getright = (void*)FindMethod(g_trcls, "get_right", 0);
    M_rb_set_kinematic = (void*)FindMethod(g_rbcls, "set_isKinematic", 1);
    M_rb_set_gravity = (void*)FindMethod(g_rbcls, "set_useGravity", 1);
    M_rb_set_collisions = (void*)FindMethod(g_rbcls, "set_detectCollisions", 1);
    M_rb_set_velocity = (void*)FindMethod(g_rbcls, "set_velocity", 1);
}

static DWORD WINAPI Probe(LPVOID) {
    g_log = fopen(LOGPATH, "a");
    if (!g_log) return 0;
    g_worker_tid = GetCurrentThreadId();
    L("=== noclip10 pid=%lu worker=%lu ===", GetCurrentProcessId(), g_worker_tid);
    g_mod = GetModuleHandleA("UserAssembly.dll");
    if (!g_mod) return 0;

    RESOLVE(P_domain_get, "il2cpp_domain_get");
    RESOLVE(P_domain_get_assemblies, "il2cpp_domain_get_assemblies");
    RESOLVE(P_assembly_get_image, "il2cpp_assembly_get_image");
    RESOLVE(P_image_get_name, "il2cpp_image_get_name");
    RESOLVE(P_class_from_name, "il2cpp_class_from_name");
    RESOLVE(P_class_get_method_from_name, "il2cpp_class_get_method_from_name");
    RESOLVE(P_runtime_invoke, "il2cpp_runtime_invoke");
    RESOLVE(P_object_unbox, "il2cpp_object_unbox");
    RESOLVE(P_object_get_class, "il2cpp_object_get_class");
    RESOLVE(P_class_get_name, "il2cpp_class_get_name");
    RESOLVE(P_class_get_namespace, "il2cpp_class_get_namespace");
    RESOLVE(P_class_get_type, "il2cpp_class_get_type");
    RESOLVE(P_type_get_object, "il2cpp_type_get_object");
    RESOLVE(P_array_length, "il2cpp_array_length");
    RESOLVE(P_thread_attach, "il2cpp_thread_attach");
    RESOLVE(P_class_get_parent, "il2cpp_class_get_parent");
    RESOLVE(P_string_chars, "il2cpp_string_chars");
    RESOLVE(P_string_length, "il2cpp_string_length");

    void* dom = NULL;
    for (int i = 0; i < 600 && !dom; i++) { dom = ((fn_domain_get)P_domain_get)(); if (!dom) Sleep(100); }
    if (!dom) return 0;
    ((fn_thread_attach)P_thread_attach)(dom);
    size_t n = 0;
    const void** asms = ((fn_domain_get_assemblies)P_domain_get_assemblies)(dom, &n);
    for (size_t i = 0; i < n; i++) {
        void* img = asms[i] ? ((fn_assembly_get_image)P_assembly_get_image)(asms[i]) : NULL;
        if (!img) continue;
        const char* nm = ((fn_image_get_name)P_image_get_name)(img);
        if (nm && !strcmp(nm, "UnityEngine.dll")) g_unity = img;
    }
    if (!g_unity) { L("no UnityEngine"); return 0; }
    g_objcls = ((fn_class_from_name)P_class_from_name)(g_unity, "UnityEngine", "Object");
    CacheMethods();

    void* time_cls = ((fn_class_from_name)P_class_from_name)(g_unity, "UnityEngine", "Time");
    const void* m = FindMethod(time_cls, "get_deltaTime", 0);
    if (!m) { L("no deltaTime"); return 0; }
    g_fn = *(void**)m;
    InstallHook(g_fn);

    // ---- key polling + diagnostics (this thread) ----
    int prevF8 = 0, prevN0 = 0;
    LONG lastCalls = -1;
    DWORD lastBeat = GetTickCount();
    for (;;) {
        int f8 = (GetAsyncKeyState(VK_F8) & 0x8000) != 0;
        int n0 = (GetAsyncKeyState(VK_NUMPAD0) & 0x8000) != 0;
        if ((f8 && !prevF8) || (n0 && !prevN0)) {
            int on = !g_on;
            InterlockedExchange(&g_on, on);
            L("toggle -> %s (calls=%ld)", on ? "ON" : "OFF", g_calls);
        }
        prevF8 = f8; prevN0 = n0;

        DWORD now = GetTickCount();
        if (now - lastBeat > 5000) {
            lastBeat = now;
            LONG c = g_calls;
            L("beat: calls=%ld (delta=%ld) on=%ld main=%lu fnbyte=%02X",
              c, lastCalls < 0 ? -1 : c - lastCalls, g_on, g_main_tid,
              ((unsigned char*)g_fn)[0]);
            lastCalls = c;
            if (((unsigned char*)g_fn)[0] != 0xE9) {
                L("patch lost - reinstalling");
                InstallHook(g_fn);
            }
        }
        Sleep(25);
    }
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        InitializeCriticalSection(&g_logcs);
        InterlockedExchange(&g_cs_ready, 1);
        HANDLE h = CreateThread(NULL, 0, Probe, NULL, 0, NULL);
        if (h) CloseHandle(h);
    }
    return TRUE;
}
