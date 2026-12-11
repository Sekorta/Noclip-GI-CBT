// noclip_v2.cpp - Genshin CBT 1.3 client-side noclip / free-fly (v2).
//
// New in v2:
//   * auto-land: toggling the mod off in mid-air gently lowers the avatar to
//     the ground before physics is restored (fixes "hangs in the air"),
//   * input suppression: while flying, attack / glide / skill keys are
//     swallowed by low-level OS hooks, so the character does not attack or
//     deploy the glider (works regardless of the game's input backend),
//   * limit-region patch: MoleMole.LuaLimitRegionTask.TickInternal is
//     neutralised while flying, which disables the "leaving the area"
//     warning and the teleport-back.
//
// Toggle: F8 (or Numpad 0).  Move: WASD, Space/Ctrl up/down, Shift = fast.
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <math.h>
#include <string.h>

#pragma comment(lib, "user32.lib")

#define LOGPATH "noclip_v8.log"

typedef void* (*fn_domain_get)();
typedef const void** (*fn_domain_get_assemblies)(const void*, size_t*);
typedef void* (*fn_assembly_get_image)(const void*);
typedef const char* (*fn_image_get_name)(void*);
typedef void* (*fn_class_from_name)(void*, const char*, const char*);
typedef const void* (*fn_class_get_method_from_name)(void*, const char*, int);
typedef void* (*fn_runtime_invoke)(const void*, void*, void**, void**);
typedef void* (*fn_object_unbox)(void*);
typedef const char* (*fn_class_get_name)(void*);
typedef void* (*fn_class_get_type)(void*);
typedef void* (*fn_type_get_object)(const void*);
typedef uint32_t (*fn_array_length)(void*);
typedef void* (*fn_thread_attach)(void*);
typedef void* (*fn_class_get_parent)(void*);
typedef int32_t (*fn_string_length)(void*);
typedef uint16_t* (*fn_string_chars)(void*);
typedef void* (*fn_class_get_methods)(void*, void**);
typedef const char* (*fn_method_get_name)(const void*);
typedef uint32_t (*fn_method_get_param_count)(const void*);
typedef void* (*fn_method_get_param)(const void*, uint32_t);
typedef const char* (*fn_type_get_name)(const void*);
typedef void (*fn_runtime_class_init)(void*);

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
static HMODULE g_self;
static void* P_domain_get;
static void* P_domain_get_assemblies;
static void* P_assembly_get_image;
static void* P_image_get_name;
static void* P_class_from_name;
static void* P_class_get_method_from_name;
static void* P_runtime_invoke;
static void* P_object_unbox;
static void* P_class_get_name;
static void* P_class_get_type;
static void* P_type_get_object;
static void* P_array_length;
static void* P_thread_attach;
static void* P_class_get_parent;
static void* P_string_chars;
static void* P_string_length;
static void* P_class_get_methods;
static void* P_method_get_name;
static void* P_method_get_param_count;
static void* P_method_get_param;
static void* P_type_get_name;
static void* P_runtime_class_init;

#define RESOLVE(v, n) do { v = (void*)GetProcAddress(g_mod, n); if (!v) L("  !! missing %s", n); } while (0)

static void* g_unity;
static void* g_asmcsharp;
static void* g_objcls;
static DWORD g_worker_tid;
static DWORD g_main_tid;
static volatile LONG g_setup_done;
static volatile LONG g_in_hook;
static volatile LONG g_calls;

static void* g_trcls;
static void* g_rbcls;
static void* g_physcls;
static void* g_cursorcls;
static void* M_cam_get_main;
static void* M_find_objects;
static void* M_tr_setpos;
static void* M_tr_getpos;
static void* M_tr_getfwd;
static void* M_tr_getright;
static void* M_go_get_name;
static void* M_go_get_layer;
static void* M_comp_get_transform;
static void* M_comp_get_gameobject;
static void* M_rb_set_kinematic;
static void* M_rb_set_gravity;
static void* M_rb_set_collisions;
static void* M_rb_set_velocity;
static void* M_phys_raycast;
static void* M_cursor_getlock;
static void* M_cursor_getvisible;

static void* g_fn = NULL;              // Time.get_deltaTime methodPointer
static volatile LONG g_on = 0;
static volatile LONG g_applied = 0;
static volatile LONG g_moves = 0;
static double g_target[3] = { 0, 0, 0 };
static volatile LONG g_haveTarget = 0;
static void* g_lastTr = NULL;
static void* g_camtr = NULL;
static void* g_tr = NULL;
static void* g_rb = NULL;
static int g_avatar_layer = -1;

// limit-region task patch
static void* g_limit_fn = NULL;
static unsigned char g_limit_save[16];
static volatile LONG g_limit_patched = 0;

// transmit / teleport method hooks (MoleMole.BaseActor)
#define TP_COUNT 5
static void* g_tp_fn[TP_COUNT] = { NULL, NULL, NULL, NULL, NULL };
static unsigned char g_tp_save[TP_COUNT][16];
static volatile LONG g_tp_patched = 0;
static volatile LONG g_tp_hits[TP_COUNT];
static const char* g_tp_name[TP_COUNT] = {
    "TryTransmitPlayer", "RequestTransmitInternal", "TransmitPlayerInternal",
    "SetAvatarPos", "AvatarGotoPoint"
};
static int g_tp_argc[TP_COUNT] = { 8, 9, 9, 1, 2 };

// input suppression
static volatile LONG g_swallow = 0;
static volatile LONG g_hooks_ready = 0;
static HHOOK g_hook_kb = NULL;
static HHOOK g_hook_ms = NULL;
// physical key/button state tracked by the low-level hooks (swallowed keys never
// reach GetAsyncKeyState, so we keep our own copy)
static volatile LONG g_vk[256];
static volatile LONG g_mbtn[4];   // 0=L 1=R 2=M 3=X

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

// find a method whose params 0/1 type names contain p0/p1
static const void* FindMethodTyped(void* klass, const char* name, int argc, const char* p0, const char* p1) {
    void* k = klass;
    for (int d = 0; k && d < 16; d++) {
        void* it = NULL; const void* m;
        while ((m = ((fn_class_get_methods)P_class_get_methods)(k, &it))) {
            const char* mn = ((fn_method_get_name)P_method_get_name)(m);
            if (!mn || strcmp(mn, name)) continue;
            if ((int)((fn_method_get_param_count)P_method_get_param_count)(m) != argc) continue;
            if (argc > 0 && p0) {
                const void* t0 = ((fn_method_get_param)P_method_get_param)(m, 0);
                const char* n0 = t0 ? ((fn_type_get_name)P_type_get_name)(t0) : "";
                if (!n0 || !strstr(n0, p0)) continue;
            }
            if (argc > 1 && p1) {
                const void* t1 = ((fn_method_get_param)P_method_get_param)(m, 1);
                const char* n1 = t1 ? ((fn_type_get_name)P_type_get_name)(t1) : "";
                if (!n1 || !strstr(n1, p1)) continue;
            }
            return m;
        }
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
static int InvokeInt(void* obj, const void* m) {
    if (!m) return 0;
    void* exc = NULL;
    void* r = ((fn_runtime_invoke)P_runtime_invoke)(m, obj, NULL, &exc);
    if (!r) return 0;
    int32_t* p = (int32_t*)((fn_object_unbox)P_object_unbox)(r);
    return p ? *p : 0;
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
    if (!camobj) { static LONG c = 0; if (InterlockedIncrement(&c) < 4) L("resolve: camera null"); return 0; }
    g_camtr = OnObj(camobj, M_comp_get_transform);
    double cam[3] = { 0, 0, 0 };
    if (g_camtr) InvokeVec3(g_camtr, M_tr_getpos, cam);

    void* rbtype = ((fn_type_get_object)P_type_get_object)(((fn_class_get_type)P_class_get_type)(g_rbcls));
    void* arr = Call1(NULL, M_find_objects, rbtype);
    if (!arr) { static LONG c = 0; if (InterlockedIncrement(&c) < 4) L("resolve: no rb array (cam=%p)", camobj); return 0; }
    uint32_t n = ((fn_array_length)P_array_length)(arr);
    char** elems = (char**)((char*)arr + 32);

    void* besttr = NULL; void* bestrb = NULL; double bestd = 1e18;
    char bestname[160] = "?";
    double bestpos[3] = { 0, 0, 0 };
    void* cachedrb = NULL;
    int nav = 0;
    char names[512]; names[0] = 0;
    for (uint32_t i = 0; i < n; i++) {
        void* rb = elems[i]; if (!rb) continue;
        void* tr = OnObj(rb, M_comp_get_transform); if (!tr) continue;
        void* go = OnObj(rb, M_comp_get_gameobject);
        char name[160] = "?";
        StrOf(OnObj(go, M_go_get_name), name, sizeof(name));
        if (!strstr(name, "Avatar")) continue;
        nav++;
        if (nav <= 4) {
            int used = (int)strlen(names);
            _snprintf_s(names + used, sizeof(names) - used, _TRUNCATE, "%s%s", used ? " | " : "", name);
        }
        double p[3];
        if (!InvokeVec3(tr, M_tr_getpos, p)) continue;
        if (tr == g_tr) { cachedrb = rb; continue; }
        double d = sqrt((p[0]-cam[0])*(p[0]-cam[0]) + (p[1]-cam[1])*(p[1]-cam[1]) + (p[2]-cam[2])*(p[2]-cam[2]));
        if (d < bestd) { bestd = d; besttr = tr; bestrb = rb; _snprintf_s(bestname, sizeof(bestname), _TRUNCATE, "%s", name);
                         bestpos[0]=p[0]; bestpos[1]=p[1]; bestpos[2]=p[2]; }
    }
    if (g_tr && cachedrb) {
        g_rb = cachedrb;
        return 1;
    }
    if (!besttr) {
        static LONG c = 0;
        if (InterlockedIncrement(&c) < 4) L("resolve: no Avatar rb (count=%u cam=%p campos %.1f %.1f %.1f)", n, camobj, cam[0], cam[1], cam[2]);
        return 0;
    }
    g_tr = besttr; g_rb = bestrb;
    void* go = OnObj(bestrb, M_comp_get_gameobject);
    if (go) g_avatar_layer = InvokeInt(go, M_go_get_layer);
    static LONG okc = 0;
    LONG oc = InterlockedIncrement(&okc);
    if (oc < 6 || oc % 600 == 0)
        L("resolve ok: '%s' d=%.1f nav=%d layer=%d names=[%s]", bestname, bestd, nav, g_avatar_layer, names);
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
    SetVec3(M_rb_set_velocity, g_rb, 0, 0, 0);
}

// ---------------------------------------------------------------- raycast ---
struct RayS { float ox, oy, oz, dx, dy, dz; };
static int GroundBelow(double x, double y, double z, double* outY) {
    if (!M_phys_raycast) return 0;
    for (int attempt = 0; attempt < 2; attempt++) {
        RayS ray;
        ray.ox = (float)x;
        ray.oy = (float)(y + (attempt == 0 ? 1.0 : -0.6));
        ray.oz = (float)z;
        ray.dx = 0.0f; ray.dy = -1.0f; ray.dz = 0.0f;
        unsigned char hit[256];
        memset(hit, 0, sizeof(hit));
        float maxd = 6000.0f;
        int mask = (attempt == 0 && g_avatar_layer > 0) ? ~(1 << g_avatar_layer) : -1;
        void* args[4] = { &ray, hit, &maxd, &mask };
        void* exc = NULL;
        void* r = ((fn_runtime_invoke)P_runtime_invoke)(M_phys_raycast, NULL, args, &exc);
        if (!r || exc) continue;
        unsigned char ok = *(unsigned char*)((fn_object_unbox)P_object_unbox)(r);
        if (!ok) continue;
        float* p = (float*)hit;
        double hy = p[1];
        if (attempt == 0 && hy > y + 0.2) continue;   // probably our own collider
        *outY = hy;
        return 1;
    }
    return 0;
}

// ---------------------------------------------------------- limit region ---
static void PatchLimitRegion(int on) {
    if (!g_limit_fn) return;
    if (on && InterlockedCompareExchange(&g_limit_patched, 0, 0) == 0) {
        DWORD old = 0;
        if (!VirtualProtect(g_limit_fn, 16, PAGE_EXECUTE_READWRITE, &old)) return;
        memcpy(g_limit_save, g_limit_fn, 16);
        ((unsigned char*)g_limit_fn)[0] = 0xC3;   // ret
        VirtualProtect(g_limit_fn, 16, old, &old);
        FlushInstructionCache(GetCurrentProcess(), g_limit_fn, 16);
        InterlockedExchange(&g_limit_patched, 1);
        L("limit-region TickInternal neutralised at %p", g_limit_fn);
    } else if (!on && InterlockedCompareExchange(&g_limit_patched, 0, 0) == 1) {
        DWORD old = 0;
        if (!VirtualProtect(g_limit_fn, 16, PAGE_EXECUTE_READWRITE, &old)) return;
        memcpy(g_limit_fn, g_limit_save, 16);
        VirtualProtect(g_limit_fn, 16, old, &old);
        FlushInstructionCache(GetCurrentProcess(), g_limit_fn, 16);
        InterlockedExchange(&g_limit_patched, 0);
        L("limit-region TickInternal restored");
    }
}

// ------------------------------------------------- transmit / teleport hooks ---
extern "C" uint64_t __cdecl Hk_tp0() {
    LONG n = InterlockedIncrement(&g_tp_hits[0]);
    if (n <= 50) L("TP hook %s BLOCKED (on=%ld)", g_tp_name[0], g_on);
    return 0;
}
extern "C" uint64_t __cdecl Hk_tp1() {
    LONG n = InterlockedIncrement(&g_tp_hits[1]);
    if (n <= 50) L("TP hook %s BLOCKED (on=%ld)", g_tp_name[1], g_on);
    return 0;
}
extern "C" uint64_t __cdecl Hk_tp2() {
    LONG n = InterlockedIncrement(&g_tp_hits[2]);
    if (n <= 50) L("TP hook %s BLOCKED (on=%ld)", g_tp_name[2], g_on);
    return 0;
}
extern "C" uint64_t __cdecl Hk_tp3() {
    LONG n = InterlockedIncrement(&g_tp_hits[3]);
    if (n <= 50) L("TP hook %s BLOCKED (on=%ld)", g_tp_name[3], g_on);
    return 0;
}
extern "C" uint64_t __cdecl Hk_tp4() {
    LONG n = InterlockedIncrement(&g_tp_hits[4]);
    if (n <= 50) L("TP hook %s BLOCKED (on=%ld)", g_tp_name[4], g_on);
    return 0;
}
static void* g_tp_stub[TP_COUNT] = { NULL, NULL, NULL, NULL, NULL };
static void* g_tp_mi[TP_COUNT] = { NULL, NULL, NULL, NULL, NULL };      // MethodInfo*
static void* g_tp_inv_save[TP_COUNT] = { NULL, NULL, NULL, NULL, NULL };
static void EnsureTpStubs(void) {
    g_tp_stub[0] = (void*)&Hk_tp0;
    g_tp_stub[1] = (void*)&Hk_tp1;
    g_tp_stub[2] = (void*)&Hk_tp2;
    g_tp_stub[3] = (void*)&Hk_tp3;
    g_tp_stub[4] = (void*)&Hk_tp4;
}
static void PatchTransmit(int on) {
    if (on) {
        if (InterlockedCompareExchange(&g_tp_patched, 0, 0) == 1) return;
        EnsureTpStubs();
        for (int i = 0; i < TP_COUNT; i++) {
            void* fn = g_tp_fn[i];
            if (fn) {
                DWORD old = 0;
                if (VirtualProtect(fn, 16, PAGE_EXECUTE_READWRITE, &old)) {
                    memcpy(g_tp_save[i], fn, 16);
                    unsigned char* p = (unsigned char*)fn;
                    p[0] = 0x48; p[1] = 0xB8;                 // mov rax, imm64
                    *(void**)(p + 2) = g_tp_stub[i];
                    p[10] = 0xFF; p[11] = 0xE0;                // jmp rax
                    VirtualProtect(fn, 16, old, &old);
                    FlushInstructionCache(GetCurrentProcess(), fn, 16);
                }
            }
            // reflection / Lua-binding path goes through invoker_method
            void* mi = g_tp_mi[i];
            if (mi) {
                void** slot = (void**)((unsigned char*)mi + sizeof(void*));
                DWORD old = 0;
                if (VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) {
                    g_tp_inv_save[i] = *slot;
                    *slot = g_tp_stub[i];
                    VirtualProtect(slot, sizeof(void*), old, &old);
                }
            }
        }
        InterlockedExchange(&g_tp_patched, 1);
        L("transmit/teleport methods blocked");
    } else {
        if (InterlockedCompareExchange(&g_tp_patched, 0, 0) == 0) return;
        for (int i = 0; i < TP_COUNT; i++) {
            void* fn = g_tp_fn[i];
            if (fn) {
                DWORD old = 0;
                if (VirtualProtect(fn, 16, PAGE_EXECUTE_READWRITE, &old)) {
                    memcpy(fn, g_tp_save[i], 16);
                    VirtualProtect(fn, 16, old, &old);
                    FlushInstructionCache(GetCurrentProcess(), fn, 16);
                }
            }
            void* mi = g_tp_mi[i];
            if (mi && g_tp_inv_save[i]) {
                void** slot = (void**)((unsigned char*)mi + sizeof(void*));
                DWORD old = 0;
                if (VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) {
                    *slot = g_tp_inv_save[i];
                    VirtualProtect(slot, sizeof(void*), old, &old);
                }
            }
        }
        InterlockedExchange(&g_tp_patched, 0);
        L("transmit/teleport methods restored");
    }
}

// ------------------------------------------------------- input suppression ---
static int ForegroundIsOurs(void) {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}
static LRESULT CALLBACK LowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION) {
        KBDLLHOOKSTRUCT* k = (KBDLLHOOKSTRUCT*)lParam;
        if (k) {
            int vk = k->vkCode & 0xFF;
            int down = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
            int up = (wParam == WM_KEYUP || wParam == WM_SYSKEYUP);
            if (down) InterlockedExchange(&g_vk[vk], 1);
            else if (up) InterlockedExchange(&g_vk[vk], 0);
            if (g_swallow && down && ForegroundIsOurs()) {
                switch (k->vkCode) {
                    case VK_SPACE:
                    case 'E': case 'Q': case 'R': case 'F':
                        return 1;
                    default: break;
                }
            }
        }
    }
    return CallNextHookEx(g_hook_kb, nCode, wParam, lParam);
}
static LRESULT CALLBACK LowLevelMouseProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION) {
        int btn = -1, down = 0;
        switch (wParam) {
            case WM_LBUTTONDOWN: btn = 0; down = 1; break;
            case WM_LBUTTONUP:   btn = 0; break;
            case WM_RBUTTONDOWN: btn = 1; down = 1; break;
            case WM_RBUTTONUP:   btn = 1; break;
            case WM_MBUTTONDOWN: btn = 2; down = 1; break;
            case WM_MBUTTONUP:   btn = 2; break;
            default: break;
        }
        if (btn >= 0) {
            InterlockedExchange(&g_mbtn[btn], down);
            if (g_swallow && down && ForegroundIsOurs()) return 1;
        }
    }
    return CallNextHookEx(g_hook_ms, nCode, wParam, lParam);
}
static DWORD WINAPI HookThread(LPVOID) {
    g_hook_kb = SetWindowsHookExA(WH_KEYBOARD_LL, LowLevelKeyboardProc, g_self, 0);
    g_hook_ms = SetWindowsHookExA(WH_MOUSE_LL, LowLevelMouseProc, g_self, 0);
    int init[] = { 'W', 'A', 'S', 'D', VK_SPACE, VK_CONTROL, VK_SHIFT };
    for (int i = 0; i < (int)(sizeof(init) / sizeof(init[0])); i++)
        InterlockedExchange(&g_vk[init[i] & 0xFF], (GetAsyncKeyState(init[i]) & 0x8000) ? 1 : 0);
    InterlockedExchange(&g_hooks_ready, 1);
    L("input hooks: kb=%p ms=%p", g_hook_kb, g_hook_ms);
    MSG msg;
    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    return 0;
}
static int KeyDown(int vk) {
    if (g_vk[vk & 0xFF]) return 1;
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}
static void UpdateSwallow(void) {
    int locked = 1, lockState = -1, visible = -1;
    void* exc = NULL;
    if (M_cursor_getlock) {
        void* r = ((fn_runtime_invoke)P_runtime_invoke)(M_cursor_getlock, NULL, NULL, &exc);
        if (r) {
            int32_t* p = (int32_t*)((fn_object_unbox)P_object_unbox)(r);
            if (p) { lockState = *p; locked = (lockState != 0); }
        }
    }
    exc = NULL;
    if (M_cursor_getvisible) {
        void* r = ((fn_runtime_invoke)P_runtime_invoke)(M_cursor_getvisible, NULL, NULL, &exc);
        if (r) {
            int32_t* p = (int32_t*)((fn_object_unbox)P_object_unbox)(r);
            if (p) { visible = *p; if (!visible) locked = 1; }
        }
    }
    static LONG lastLog = -1;
    LONG sw = (g_on && locked) ? 1 : 0;
    if (sw != lastLog) { lastLog = sw; L("swallow=%ld (lockState=%d visible=%d)", sw, lockState, visible); }
    InterlockedExchange(&g_swallow, sw);
}

// ------------------------------------------------------------------ tick ---
static double Dist3(const double a[3], const double b[3]) {
    double dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return sqrt(dx*dx + dy*dy + dz*dz);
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

    UpdateSwallow();

    if (!g_on) {
        if (InterlockedCompareExchange(&g_applied, 0, 0) == 1) {
            // leave the avatar exactly where it is, physics comes back so the
            // player can fall / glide
            double p[3] = { 0, 0, 0 };
            int ok = (g_tr && M_tr_getpos) ? InvokeVec3(g_tr, M_tr_getpos, p) : 0;
            ApplyRestore();
            InterlockedExchange(&g_applied, 0);
            g_haveTarget = 0;
            PatchLimitRegion(0);
            PatchTransmit(0);
            L("noclip off: physics restored in air at %.2f %.2f %.2f (ok=%d)", p[0], p[1], p[2], ok);
        }
        return;
    }

    if (!g_applied) {
        if (!Resolve()) return;
        double p[3];
        if (!InvokeVec3(g_tr, M_tr_getpos, p)) return;
        ApplyDisable();
        PatchLimitRegion(1);
        PatchTransmit(1);
        g_target[0] = p[0]; g_target[1] = p[1]; g_target[2] = p[2];
        g_haveTarget = 1;
        InterlockedExchange(&g_applied, 1);
        L("noclip applied: pos %.2f %.2f %.2f", p[0], p[1], p[2]);
    }

    if (now - lastScan > freq / 6) {
        lastScan = now;
        if (Resolve()) {
            if (g_tr != g_lastTr) {
                // avatar entity was replaced - follow the new one instead of
                // fighting for the old transform
                double p[3];
                if (InvokeVec3(g_tr, M_tr_getpos, p)) {
                    g_target[0] = p[0]; g_target[1] = p[1]; g_target[2] = p[2];
                    g_haveTarget = 1;
                    L("avatar transform changed %p -> %p, target reset to %.2f %.2f %.2f",
                      g_lastTr, g_tr, p[0], p[1], p[2]);
                }
            }
            g_lastTr = g_tr;
            ApplyDisable();
        }
    }
    if (!g_tr || !g_haveTarget) return;

    double cur[3];
    if (!InvokeVec3(g_tr, M_tr_getpos, cur)) {
        InterlockedExchange(&g_applied, 0);   // stale transform - re-resolve
        return;
    }

    double jump = Dist3(cur, g_target);
    if (jump > 2.0) {
        static LONG tj = 0;
        LONG n = InterlockedIncrement(&tj);
        if (n <= 200)
            L("TELEPORT #%ld: expected %.2f %.2f %.2f, game moved to %.2f %.2f %.2f (jump %.1f) tr=%p",
              n, g_target[0], g_target[1], g_target[2], cur[0], cur[1], cur[2], jump, g_tr);
    }

    int kW = KeyDown('W');
    int kS = KeyDown('S');
    int kA = KeyDown('A');
    int kD = KeyDown('D');
    int kUp = KeyDown(VK_SPACE);
    int kDn = KeyDown(VK_CONTROL);
    int kFast = KeyDown(VK_SHIFT);

    float F = (float)(kW - kS);
    float R = (float)(kD - kA);
    float U = (float)(kUp - kDn);

    if (F != 0 || R != 0 || U != 0) {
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
        if (dlen > 1e-6) {
            dx /= dlen; dy /= dlen; dz /= dlen;
            double speed = kFast ? 60.0 : 15.0;
            double step = speed * dt;
            g_target[0] += dx * step;
            g_target[1] += dy * step;
            g_target[2] += dz * step;

            LONG mv = InterlockedIncrement(&g_moves);
            if ((mv % 600) == 0)
                L("move #%ld F%.0f R%.0f U%.0f dt=%.3f cur %.2f %.2f %.2f -> %.2f %.2f %.2f jump=%.2f",
                  mv, F, R, U, dt, cur[0], cur[1], cur[2], g_target[0], g_target[1], g_target[2], jump);
        }
    }

    // position lock: always re-assert our target, so a game-side teleport is
    // undone on the very next frame
    SetVec3(M_tr_setpos, g_tr, (float)g_target[0], (float)g_target[1], (float)g_target[2]);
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
    double gy = 0;
    int hasg = GroundBelow(a[0], a[1], a[2], &gy);
    L("selftest: pos %.2f %.2f %.2f -> %.2f %.2f %.2f", a[0], a[1], a[2], b[0], b[1], b[2]);
    L("selftest: cam fwd %.2f %.2f %.2f right %.2f %.2f %.2f", fwd[0], fwd[1], fwd[2], right[0], right[1], right[2]);
    L("selftest: ground=%d y=%.2f dy=%.2f layer=%d raycast=%p", hasg, gy, a[1]-gy, g_avatar_layer, M_phys_raycast);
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
    g_physcls = ((fn_class_from_name)P_class_from_name)(g_unity, "UnityEngine", "Physics");
    g_cursorcls = ((fn_class_from_name)P_class_from_name)(g_unity, "UnityEngine", "Cursor");

    M_cam_get_main = (void*)FindMethod(cam_cls, "get_main", 0);
    M_find_objects = (void*)FindMethod(g_objcls, "FindObjectsOfType", 1);
    M_comp_get_transform = (void*)FindMethod(comp_cls, "get_transform", 0);
    M_comp_get_gameobject = (void*)FindMethod(comp_cls, "get_gameObject", 0);
    M_go_get_name = (void*)FindMethod(go_cls, "get_name", 0);
    M_go_get_layer = (void*)FindMethod(go_cls, "get_layer", 0);
    M_tr_setpos = (void*)FindMethod(g_trcls, "set_position", 1);
    M_tr_getpos = (void*)FindMethod(g_trcls, "get_position", 0);
    M_tr_getfwd = (void*)FindMethod(g_trcls, "get_forward", 0);
    M_tr_getright = (void*)FindMethod(g_trcls, "get_right", 0);
    M_rb_set_kinematic = (void*)FindMethod(g_rbcls, "set_isKinematic", 1);
    M_rb_set_gravity = (void*)FindMethod(g_rbcls, "set_useGravity", 1);
    M_rb_set_collisions = (void*)FindMethod(g_rbcls, "set_detectCollisions", 1);
    M_rb_set_velocity = (void*)FindMethod(g_rbcls, "set_velocity", 1);
    M_phys_raycast = (void*)FindMethodTyped(g_physcls, "Raycast", 4, "Ray", "RaycastHit");
    M_cursor_getlock = (void*)FindMethod(g_cursorcls, "get_lockState", 0);
    M_cursor_getvisible = (void*)FindMethod(g_cursorcls, "get_visible", 0);

    g_limit_fn = NULL;
    if (g_asmcsharp) {
        void* ba = ((fn_class_from_name)P_class_from_name)(g_asmcsharp, "MoleMole", "BaseActor");
        if (ba) {
            if (P_runtime_class_init) ((fn_runtime_class_init)P_runtime_class_init)(ba);
            for (int i = 0; i < TP_COUNT; i++) {
                const void* m = FindMethod(ba, g_tp_name[i], g_tp_argc[i]);
                if (m) {
                    g_tp_fn[i] = *(void**)m;
                    g_tp_mi[i] = (void*)m;
                    void* inv = *(void**)((const unsigned char*)m + sizeof(void*));
                    L("tp[%d] %s -> %p invoker=%p", i, g_tp_name[i], g_tp_fn[i], inv);
                } else {
                    L("tp[%d] %s not found (argc=%d)", i, g_tp_name[i], g_tp_argc[i]);
                }
            }
        } else {
            L("tp: MoleMole.BaseActor not found");
        }
        void* lr = ((fn_class_from_name)P_class_from_name)(g_asmcsharp, "MoleMole", "LuaLimitRegionTask");
        if (lr) {
            if (P_runtime_class_init) ((fn_runtime_class_init)P_runtime_class_init)(lr);
            const void* m = FindMethod(lr, "TickInternal", 0);
            if (m) {
                g_limit_fn = *(void**)m;
                L("limit-region class=%p method=%p fn=%p", lr, m, g_limit_fn);
            } else {
                L("limit-region: TickInternal not found");
            }
        } else {
            L("limit-region: class not found");
        }
    }
    L("methods: raycast=%p cursor=%p visible=%p layer=%p", M_phys_raycast, M_cursor_getlock, M_cursor_getvisible, M_go_get_layer);
}

static DWORD WINAPI Probe(LPVOID) {
    g_log = fopen(LOGPATH, "a");
    if (!g_log) return 0;
    g_worker_tid = GetCurrentThreadId();
    L("=== noclip v8 pid=%lu worker=%lu ===", GetCurrentProcessId(), g_worker_tid);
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
    RESOLVE(P_class_get_name, "il2cpp_class_get_name");
    RESOLVE(P_class_get_type, "il2cpp_class_get_type");
    RESOLVE(P_type_get_object, "il2cpp_type_get_object");
    RESOLVE(P_array_length, "il2cpp_array_length");
    RESOLVE(P_thread_attach, "il2cpp_thread_attach");
    RESOLVE(P_class_get_parent, "il2cpp_class_get_parent");
    RESOLVE(P_string_chars, "il2cpp_string_chars");
    RESOLVE(P_string_length, "il2cpp_string_length");
    RESOLVE(P_class_get_methods, "il2cpp_class_get_methods");
    RESOLVE(P_method_get_name, "il2cpp_method_get_name");
    RESOLVE(P_method_get_param_count, "il2cpp_method_get_param_count");
    RESOLVE(P_method_get_param, "il2cpp_method_get_param");
    RESOLVE(P_type_get_name, "il2cpp_type_get_name");
    RESOLVE(P_runtime_class_init, "il2cpp_runtime_class_init");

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
        if (!nm) continue;
        if (!strcmp(nm, "UnityEngine.dll")) g_unity = img;
        else if (!strcmp(nm, "Assembly-CSharp.dll")) g_asmcsharp = img;
    }
    if (!g_unity) { L("no UnityEngine"); return 0; }
    g_objcls = ((fn_class_from_name)P_class_from_name)(g_unity, "UnityEngine", "Object");
    CacheMethods();

    // low-level input hooks (own thread with a message pump)
    HANDLE ht = CreateThread(NULL, 0, HookThread, NULL, 0, NULL);
    if (ht) CloseHandle(ht);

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
            L("beat: calls=%ld (delta=%ld) on=%ld applied=%ld main=%lu fnbyte=%02X hooks=%ld swallow=%ld",
              c, lastCalls < 0 ? -1 : c - lastCalls, g_on, g_applied, g_main_tid,
              ((unsigned char*)g_fn)[0], g_hooks_ready, g_swallow);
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
        g_self = (HMODULE)inst;
        DisableThreadLibraryCalls(inst);
        InitializeCriticalSection(&g_logcs);
        InterlockedExchange(&g_cs_ready, 1);
        HANDLE h = CreateThread(NULL, 0, Probe, NULL, 0, NULL);
        if (h) CloseHandle(h);
    }
    return TRUE;
}
