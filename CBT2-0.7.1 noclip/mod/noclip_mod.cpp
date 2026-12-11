// noclip_mod.cpp - Genshin CBT2-0.7.1 client-side noclip / free-fly.
//
// CBT2-0.7.1 differences from the 1.0/1.3 builds:
//   * Unity 2017.1 IL2CPP, client process Genshin.exe;
//   * MoleMole.BaseActor exists, but the parameter counts of the transmit
//     methods differ, so the argc is taken from the metadata instead of a
//     hardcoded table;
//   * Proto.EntityMoveInfo (the 1.0/1.3 tether hook point) is absent in this
//     build, so the map-boundary tether is not available; F7 only reports that
//     and does not change the game state;
//   * the server returns a player who crossed the boundary with an authoritative
//     position jump followed by BeginEnterScene.  Blocking that (the way 1.0/1.3
//     blocked BaseActor teleports) leaves the client with an unloaded scene:
//     no collision and only LODs.  The mod therefore lets such a jump through,
//     turns noclip off and lets the client finish the scene transfer;
//   * SetWindowsHookExA(WH_KEYBOARD_LL, proc, g_self, 0) may fail with
//     ERROR_MOD_NOT_FOUND, so the hooks fall back to the EXE handle.
//
// Keys:
//   F8  - noclip / free-fly on/off (WASD, Space/Ctrl up/down, Shift = fast)
//   F7  - map-boundary return protection: not available in CBT2-0.7.1, because
//         the packet that carries the position (Proto.EntityMoveInfo in 1.0/1.3)
//         has no matching class here.  The key only writes an explanation to the
//         log instead of switching a broken tether on.
//   F6  - Paimon / abyss return protection.  While on, the client-side
//         limit-region task stays disabled, so the invisible border does not
//         push the player back.
//
// Extra: attack / glide / skill input is swallowed while flying; the avatar is
// fully kinematic and the position is re-asserted every frame.  A server-side
// teleport (boundary / abyss / scene transfer) is never fought: the mod turns
// noclip off and lets the client complete the transfer.
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <math.h>
#include <string.h>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")

// The log lives next to the DLL (the folder the mod is loaded from).
// Falls back to %TEMP%\opencode\noclip.log if the folder is not writable.
static char g_logpath[MAX_PATH];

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
static void InitLogPath(void) {
    char buf[MAX_PATH] = { 0 };
    DWORD n = g_self ? GetModuleFileNameA(g_self, buf, MAX_PATH) : 0;
    char* slash = (n > 0) ? strrchr(buf, '\\') : NULL;
    if (slash) {
        slash[1] = 0;
        strcat_s(buf, MAX_PATH, "noclip.log");
        FILE* probe = fopen(buf, "a");
        if (probe) { fclose(probe); strcpy_s(g_logpath, MAX_PATH, buf); return; }
    }
    char tmp[MAX_PATH] = { 0 };
    DWORD t = GetTempPathA(MAX_PATH, tmp);
    if (t) snprintf(g_logpath, MAX_PATH, "%sopencode\\noclip.log", tmp);
    else strcpy_s(g_logpath, MAX_PATH, "noclip.log");
}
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
static volatile LONG g_on = 0;          // F8 - noclip / free-fly
static volatile LONG g_nopaimon = 0;    // F6 - no Paimon / abyss return
static volatile LONG g_nobound = 0;     // F7 - no map-boundary return
static volatile LONG g_applied = 0;
static volatile LONG g_moves = 0;
static double g_target[3] = { 0, 0, 0 };
static volatile LONG g_haveTarget = 0;
static volatile LONG g_goto_grace = 0;   // frames where a deliberate goto is not a "server teleport"
static void* g_lastTr = NULL;
static void* g_camtr = NULL;
static void* g_tr = NULL;
static void* g_rb = NULL;
static int g_avatar_layer = -1;
static volatile LONG g_local_id = 0;    // entity id of the local avatar
// last position the player really stands at (kept also while noclip is off);
// used to undo the server-position rollback that happens on character switch
static double g_real[3] = { 0, 0, 0 };
static volatile LONG g_haveReal = 0;
// tether anchor (server-visible position) + origin it was seeded from
static double g_la[3], g_lo[3];
static volatile LONG g_lhave = 0;
static CRITICAL_SECTION g_mw_cs;
static double g_mw_R = 25.0;
static double g_mw_clamp = 120.0;
static volatile LONG g_pinned = 0;
// A game-side move larger than this is an authoritative scene teleport (map
// boundary return, abyss return, GM teleport), not the server's per-move
// correction (those are tens of metres).  Fighting a scene teleport leaves the
// client with an unloaded scene, so the mod lets it through.
#define YIELD_DIST 300.0
// How many consecutive failed avatar lookups mean the scene is being reloaded.
#define YIELD_MISSES 3

static void ResolveTether(void);
static void InstallSetPosHook(void);
static void OvSync(void);
static void EnsureSendHook(void);
static float g_send_pos[3] = { 0.0f, 0.0f, 0.0f };

// limit-region task patch
static void* g_limit_fn = NULL;
static unsigned char g_limit_save[16];
static volatile LONG g_limit_patched = 0;
// MonoInLevelLimitRegion (black screen + Paimon "let's not go there yet")
static void* g_limit_upd = NULL, *g_limit_en = NULL, *g_limit_bs = NULL;
static unsigned char g_limit_upd_save[16], g_limit_en_save[16], g_limit_bs_save[16];
static volatile LONG g_limit_upd_patched = 0, g_limit_en_patched = 0, g_limit_bs_patched = 0;

// transmit / teleport methods (MoleMole.BaseActor).  They are resolved only to
// log their real parameter counts; CBT2-0.7.1 is not patched here on purpose:
// blocking SetAvatarPos / AvatarGotoPoint stopped the client from applying the
// server's scene transfers and left the world unloaded.
#define TP_COUNT 5
static void* g_tp_fn[TP_COUNT] = { NULL, NULL, NULL, NULL, NULL };
static void* g_tp_mi[TP_COUNT] = { NULL, NULL, NULL, NULL, NULL };      // MethodInfo*
static const char* g_tp_name[TP_COUNT] = {
    "TryTransmitPlayer", "RequestTransmitInternal", "TransmitPlayerInternal",
    "SetAvatarPos", "AvatarGotoPoint"
};
static int g_tp_argc[TP_COUNT] = { 6, 9, 9, 1, 2 };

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

// Version-agnostic lookup: match by name only and read the real parameter
// count from the metadata.  Preferred count wins if several overloads exist.
static const void* FindMethodAnyArgc(void* klass, const char* name, int pref, int* out_argc) {
    void* k = klass;
    const void* best = NULL;
    int best_argc = -1;
    for (int d = 0; k && d < 16; d++) {
        void* it = NULL; const void* m;
        while ((m = ((fn_class_get_methods)P_class_get_methods)(k, &it))) {
            const char* mn = ((fn_method_get_name)P_method_get_name)(m);
            if (!mn || strcmp(mn, name)) continue;
            int a = (int)((fn_method_get_param_count)P_method_get_param_count)(m);
            if (a == pref) { if (out_argc) *out_argc = a; return m; }
            if (!best) { best = m; best_argc = a; }
        }
        k = ((fn_class_get_parent)P_class_get_parent)(k);
    }
    if (best && out_argc) *out_argc = best_argc;
    return best;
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

// avatar GameObject names end with the entity id: '...Tartaglia(Clone)16779334'
static unsigned ParseIdSuffix(const char* s) {
    size_t n = strlen(s), i = n;
    while (i > 0 && s[i - 1] >= '0' && s[i - 1] <= '9') i--;
    if (i == n) return 0;
    unsigned long long v = 0;
    for (size_t k = i; k < n; k++) {
        v = v * 10 + (unsigned)(s[k] - '0');
        if (v > 0xFFFFFFFFull) return 0;
    }
    return (unsigned)v;
}

static int Resolve(void) {    void* camobj = Call0(NULL, M_cam_get_main);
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
    unsigned nid = ParseIdSuffix(bestname);
    if (nid) {
        LONG old = InterlockedExchange(&g_local_id, (LONG)nid);
        if (old != (LONG)nid) L("local avatar entity id -> %u", nid);
    }
    void* go = OnObj(bestrb, M_comp_get_gameobject);
    if (go) g_avatar_layer = InvokeInt(go, M_go_get_layer);
    static LONG okc = 0;
    LONG oc = InterlockedIncrement(&okc);
    if (oc < 6 || oc % 600 == 0)
        L("resolve ok: '%s' d=%.1f nav=%d layer=%d names=[%s]", bestname, bestd, nav, g_avatar_layer, names);
    InstallSetPosHook();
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
static void PatchRet(void* fn, unsigned char* save, volatile LONG* flag, const char* name, int on) {
    if (!fn) return;
    if (on && InterlockedCompareExchange(flag, 0, 0) == 0) {
        DWORD old = 0;
        if (!VirtualProtect(fn, 16, PAGE_EXECUTE_READWRITE, &old)) return;
        memcpy(save, fn, 16);
        ((unsigned char*)fn)[0] = 0xC3;   // ret
        VirtualProtect(fn, 16, old, &old);
        FlushInstructionCache(GetCurrentProcess(), fn, 16);
        InterlockedExchange(flag, 1);
        L("limit-region %s neutralised at %p", name, fn);
    } else if (!on && InterlockedCompareExchange(flag, 0, 0) == 1) {
        DWORD old = 0;
        if (!VirtualProtect(fn, 16, PAGE_EXECUTE_READWRITE, &old)) return;
        memcpy(fn, save, 16);
        VirtualProtect(fn, 16, old, &old);
        FlushInstructionCache(GetCurrentProcess(), fn, 16);
        InterlockedExchange(flag, 0);
        L("limit-region %s restored", name);
    }
}

static void DiagnoseObjects(void) {
    if (!g_objcls || !M_find_objects || !M_go_get_name) return;
    void* t = ((fn_class_get_type)P_class_get_type)(g_objcls);
    if (!t) return;
    void* args[1] = { t };
    void* exc = NULL;
    void* arr = ((fn_runtime_invoke)P_runtime_invoke)(M_find_objects, NULL, args, &exc);
    if (!arr || exc) { L("diag: no object array"); return; }
    int n = (int)((fn_array_length)P_array_length)(arr);
    L("diag: %d objects", n);
    int hits = 0;
    for (int i = 0; i < n && hits < 60; i++) {
        void* o = *(void**)((char*)arr + 0x20 + i * 8);
        if (!o) continue;
        char nm[200] = "?";
        StrOf(Call0(o, M_go_get_name), nm, sizeof(nm));
        if (strstr(nm, "Paimon") || strstr(nm, "Limit") || strstr(nm, "Hint") ||
            strstr(nm, "Subtitle") || strstr(nm, "Dialog") || strstr(nm, "Message") ||
            strstr(nm, "Talk") || strstr(nm, "Toast")) {
            L("diag: obj '%s'", nm);
            hits++;
        }
    }
    L("diag: %d interesting objects", hits);
}

static void* g_lr_class = NULL;
static void* M_go_setactive = NULL;

static void HideLimitRegion(void) {
    if (!g_lr_class || !M_find_objects || !M_go_setactive) return;
    void* t = ((fn_class_get_type)P_class_get_type)(g_lr_class);
    if (!t) return;
    void* args[1] = { t };
    void* exc = NULL;
    void* arr = ((fn_runtime_invoke)P_runtime_invoke)(M_find_objects, NULL, args, &exc);
    if (!arr || exc) return;
    int n = (int)((fn_array_length)P_array_length)(arr);
    if (n <= 0) return;
    int hidden = 0;
    for (int i = 0; i < n; i++) {
        void* obj = *(void**)((char*)arr + 0x20 + i * 8);
        if (!obj) continue;
        void* go = Call0(obj, M_comp_get_gameobject);
        if (!go) continue;
        unsigned char f = 0;
        void* a[1] = { &f };
        void* exc2 = NULL;
        ((fn_runtime_invoke)P_runtime_invoke)(M_go_setactive, go, a, &exc2);
        if (!exc2) hidden++;
    }
    L("limit-region: hid %d / %d objects", hidden, n);
}

static void PatchLimitRegion(int on) {
    PatchRet(g_limit_fn, g_limit_save, &g_limit_patched, "TickInternal", on);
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
    // Some builds refuse a low-level hook whose hMod is the injected DLL
    // (ERROR_MOD_NOT_FOUND), so fall back to the EXE module handle.
    SetLastError(0);
    g_hook_kb = SetWindowsHookExA(WH_KEYBOARD_LL, LowLevelKeyboardProc, g_self, 0);
    DWORD e1 = g_hook_kb ? 0 : GetLastError();
    if (!g_hook_kb)
        g_hook_kb = SetWindowsHookExA(WH_KEYBOARD_LL, LowLevelKeyboardProc, GetModuleHandleA(NULL), 0);
    SetLastError(0);
    g_hook_ms = SetWindowsHookExA(WH_MOUSE_LL, LowLevelMouseProc, g_self, 0);
    DWORD e2 = g_hook_ms ? 0 : GetLastError();
    if (!g_hook_ms)
        g_hook_ms = SetWindowsHookExA(WH_MOUSE_LL, LowLevelMouseProc, GetModuleHandleA(NULL), 0);
    int init[] = { 'W', 'A', 'S', 'D', VK_SPACE, VK_CONTROL, VK_SHIFT };
    for (int i = 0; i < (int)(sizeof(init) / sizeof(init[0])); i++)
        InterlockedExchange(&g_vk[init[i] & 0xFF], (GetAsyncKeyState(init[i]) & 0x8000) ? 1 : 0);
    InterlockedExchange(&g_hooks_ready, 1);
    L("input hooks: kb=%p ms=%p (dll err=%lu/%lu)", g_hook_kb, g_hook_ms, e1, e2);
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

// While noclip is off we still watch the avatar: remember where the player
// really stands and undo the "jump back to the server position" that the game
// performs when the character is switched while the tether anchor is far away.
static volatile LONG g_switchFix = 0;
static void TrackIdle(LONGLONG now, LONGLONG freq) {
    static LONGLONG last = 0;
    static int armed = 0;
    if (!armed) { armed = 1; last = now - freq; }
    if (now - last > freq / 2) {
        last = now;
        if (!Resolve()) return;
    }
    if (!g_tr || !M_tr_getpos) return;
    double p[3];
    if (!InvokeVec3(g_tr, M_tr_getpos, p)) return;

    if (g_tr != g_lastTr) {
        g_lastTr = g_tr;
        g_switchFix = 60;   // a few frames to make the correction stick
    }
    // diagnostic: a big jump while physics is on usually means the server has
    // pulled the player back to the position it knows
    {
        static double prev[3] = { 0, 0, 0 };
        static LONG jumps = 0;
        if (InterlockedCompareExchange(&g_haveReal, 0, 0)) {
            double j = Dist3(p, prev);
            if (j > 40.0 && InterlockedIncrement(&jumps) <= 8)
                L("game moved the avatar %.1f %.1f %.1f -> %.1f %.1f %.1f (jump %.0f m)",
                  prev[0], prev[1], prev[2], p[0], p[1], p[2], j);
        }
        prev[0] = p[0]; prev[1] = p[1]; prev[2] = p[2];
    }
    // The server keeps the avatar at the tether anchor and periodically forces
    // the transform back there (checkPosition).  While F7 is on the client is
    // authoritative: put the avatar back where the player really is, otherwise
    // a sprint on the ground looks like a teleport.  Same undo as after a
    // character switch, but active for the whole F7 session.
    if (InterlockedCompareExchange(&g_haveReal, 0, 0) &&
        InterlockedCompareExchange(&g_lhave, 0, 0)) {
        int fixWindow = (InterlockedCompareExchange(&g_switchFix, 0, 0) > 0);
        int tethered = InterlockedCompareExchange(&g_nobound, 0, 0) &&
                       !InterlockedCompareExchange(&g_on, 0, 0);
        if (fixWindow || tethered) {
            double dReal = Dist3(p, g_real);
            double dAnchor = Dist3(p, g_la);
            double dRealAnchor = Dist3(g_real, g_la);
            if (dReal > 2.5 && (dRealAnchor - dAnchor) > 1.5 && dAnchor < 40.0) {
                SetVec3(M_tr_setpos, g_tr, (float)g_real[0], (float)g_real[1], (float)g_real[2]);
                static LONG fixedLogged = 0;
                if (InterlockedIncrement(&fixedLogged) <= 8)
                    L("server correction undone: game put the avatar at %.2f %.2f %.2f, kept %.2f %.2f %.2f (%.0f m back, %s)",
                      p[0], p[1], p[2], g_real[0], g_real[1], g_real[2], dReal,
                      tethered ? "tether" : "switch");
                p[0] = g_real[0]; p[1] = g_real[1]; p[2] = g_real[2];
            }
        }
        if (fixWindow) InterlockedDecrement(&g_switchFix);
    }
    g_real[0] = p[0]; g_real[1] = p[1]; g_real[2] = p[2];
    InterlockedExchange(&g_haveReal, 1);
}

// A server-forced return (map boundary, abyss, scene transfer) moves the avatar
// far away and starts a scene reload.  Blocking that transfer keeps the avatar
// at a point the client no longer streams, which is why the world used to end up
// with no collision and only LODs.  Yield instead: noclip goes off, physics comes
// back and the client is allowed to finish the transfer.
static void YieldToServerTeleport(const char* why, const double p[3]) {
    if (!InterlockedExchange(&g_on, 0)) return;
    InterlockedExchange(&g_haveTarget, 0);
    InterlockedExchange(&g_switchFix, 0);
    ApplyRestore();
    InterlockedExchange(&g_applied, 0);
    L("server teleport detected (%s) -> noclip OFF, letting the client finish the scene transfer at %.2f %.2f %.2f",
      why, p[0], p[1], p[2]);
}

// A scene transfer destroys the avatar for a moment.  One second without a
// resolvable avatar while noclip is on means the client is reloading the scene,
// so the mod has to get out of the way.
static volatile LONG64 g_miss_since = 0;
static int AvatarGoneTooLong(LONGLONG now, LONGLONG freq) {
    LONG64 since = InterlockedCompareExchange64(&g_miss_since, 0, 0);
    if (!since) {
        InterlockedExchange64(&g_miss_since, now);
        return 0;
    }
    return (now - since) > freq;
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
    OvSync();
    EnsureSendHook();

    // F6 / F8 keep the client-side limit-region task neutralised.  The BaseActor
    // teleports are deliberately not patched: in CBT2-0.7.1 they also carry the
    // server's scene transfers, and blocking them unloads the world.
    {
        int prot = (g_on || InterlockedCompareExchange(&g_nopaimon, 0, 0)) ? 1 : 0;
        PatchLimitRegion(prot);
    }

    if (!g_on) {
        if (InterlockedCompareExchange(&g_applied, 0, 0) == 1) {
            // leave the avatar exactly where it is, physics comes back so the
            // player can fall / glide
            double p[3] = { 0, 0, 0 };
            int ok = (g_tr && M_tr_getpos) ? InvokeVec3(g_tr, M_tr_getpos, p) : 0;
            ApplyRestore();
            InterlockedExchange(&g_applied, 0);
            g_haveTarget = 0;
            L("noclip off: physics restored in air at %.2f %.2f %.2f (ok=%d)", p[0], p[1], p[2], ok);
        }
        TrackIdle(now, freq);
        return;
    }

    if (!g_applied) {
        if (!Resolve()) {
            if (AvatarGoneTooLong(now, freq)) {
                double p[3] = { g_target[0], g_target[1], g_target[2] };
                YieldToServerTeleport("avatar lost", p);
            }
            return;
        }
        InterlockedExchange64(&g_miss_since, 0);
        double p[3];
        if (!InvokeVec3(g_tr, M_tr_getpos, p)) return;
        ApplyDisable();
        PatchLimitRegion(1);
        g_target[0] = p[0]; g_target[1] = p[1]; g_target[2] = p[2];
        g_haveTarget = 1;
        InterlockedExchange(&g_applied, 1);
        L("noclip applied: pos %.2f %.2f %.2f", p[0], p[1], p[2]);
    }

    if (now - lastScan > freq / 6) {
        lastScan = now;
        if (Resolve()) {
            InterlockedExchange64(&g_miss_since, 0);
            if (g_tr != g_lastTr) {
                // avatar entity was replaced - follow the new one instead of
                // fighting for the old transform
                double p[3];
                if (InvokeVec3(g_tr, M_tr_getpos, p)) {
                    if (g_on && g_haveTarget) {
                        if (Dist3(p, g_target) > YIELD_DIST) {
                            YieldToServerTeleport("avatar respawn", p);
                            return;
                        }
                        // character switch while flying: the game spawns the new
                        // avatar wherever the server thinks we are; keep our
                        // target so the switch does not teleport the player
                        SetVec3(M_tr_setpos, g_tr, (float)g_target[0], (float)g_target[1], (float)g_target[2]);
                        L("avatar transform changed %p -> %p, target kept at %.2f %.2f %.2f (switch pos %.2f %.2f %.2f)",
                          g_lastTr, g_tr, g_target[0], g_target[1], g_target[2], p[0], p[1], p[2]);
                    } else {
                        g_target[0] = p[0]; g_target[1] = p[1]; g_target[2] = p[2];
                        g_haveTarget = 1;
                        L("avatar transform changed %p -> %p, target reset to %.2f %.2f %.2f",
                          g_lastTr, g_tr, p[0], p[1], p[2]);
                    }
                }
            }
            g_lastTr = g_tr;
            ApplyDisable();
        } else if (g_on && AvatarGoneTooLong(now, freq)) {
            double p[3] = { g_target[0], g_target[1], g_target[2] };
            YieldToServerTeleport("avatar lost", p);
            return;
        }
    }
    if (!g_tr || !g_haveTarget) return;

    double cur[3];
    if (!InvokeVec3(g_tr, M_tr_getpos, cur)) {
        InterlockedExchange(&g_applied, 0);   // stale transform - re-resolve
        return;
    }

    double jump = Dist3(cur, g_target);
    g_real[0] = cur[0]; g_real[1] = cur[1]; g_real[2] = cur[2];
    g_send_pos[0] = (float)cur[0]; g_send_pos[1] = (float)cur[1]; g_send_pos[2] = (float)cur[2];
    InterlockedExchange(&g_haveReal, 1);
    if (InterlockedCompareExchange(&g_goto_grace, 0, 0) > 0) {
        InterlockedDecrement(&g_goto_grace);
        jump = 0;
    }
    if (jump > YIELD_DIST && InterlockedCompareExchange(&g_on, 0, 0)) {
        // the game moved the avatar far away while noclip was on: this is the
        // server's authoritative return (boundary / abyss / scene transfer)
        YieldToServerTeleport("position jump", cur);
        return;
    }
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
    for (int i = 1; i < 4000; i++) {
        uintptr_t a = base - (uintptr_t)i * gran;
        if (a < 0x10000) break;
        void* p = VirtualAlloc((LPVOID)a, size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (p) return p;
    }
    for (int i = 1; i < 4000; i++) {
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
    M_go_setactive = (void*)FindMethod(go_cls, "SetActive", 1);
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
                int argc = g_tp_argc[i];
                const void* m = FindMethodAnyArgc(ba, g_tp_name[i], argc, &argc);
                if (m) {
                    g_tp_fn[i] = *(void**)m;
                    g_tp_mi[i] = (void*)m;
                    g_tp_argc[i] = argc;
                    void* inv = *(void**)((const unsigned char*)m + sizeof(void*));
                    L("tp[%d] %s(argc=%d) -> %p invoker=%p", i, g_tp_name[i], argc, g_tp_fn[i], inv);
                } else {
                    L("tp[%d] %s not found", i, g_tp_name[i]);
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
        void* lr2 = ((fn_class_from_name)P_class_from_name)(g_asmcsharp, "MoleMole", "MonoInLevelLimitRegion");
        if (lr2) {
            if (P_runtime_class_init) ((fn_runtime_class_init)P_runtime_class_init)(lr2);
            const void* mu = FindMethod(lr2, "Update", 0);            const void* me = FindMethod(lr2, "OnEnable", 0);
            const void* mb = FindMethod(lr2, "SetBlackScreen", 1);
            if (mu) g_limit_upd = *(void**)mu;
            if (me) g_limit_en = *(void**)me;
            if (mb) g_limit_bs = *(void**)mb;
            L("limit-region2: class=%p update=%p onenable=%p black=%p", lr2, g_limit_upd, g_limit_en, g_limit_bs);
            g_lr_class = lr2;
        } else {
            L("limit-region2: MonoInLevelLimitRegion not found");
        }
    }
    L("methods: raycast=%p cursor=%p visible=%p layer=%p", M_phys_raycast, M_cursor_getlock, M_cursor_getvisible, M_go_get_layer);
    ResolveTether();
}

// ------------------------------------------------------- position tether ---
// The avatar position is sent to the server in Proto.EntityMoveInfo messages.
// While F7 is on we keep a per-entity anchor: positions within R of the anchor
// are forwarded (and move the anchor forward), anything further is replaced by
// the anchor itself.  The server therefore only ever sees positions it has
// already accepted, so its checkPosition() never fails and it never kills or
// reborns the player.
#define MW_MAX_ENT 8
typedef struct { unsigned int id; int used; double a[3]; double o[3]; } MwEnt;
static MwEnt g_mw_ent[MW_MAX_ENT];
static void* g_mw_fn = NULL;
static void* g_mw_tramp = NULL;
static void* g_mw_stub = NULL;
static int g_mw_hooked = 0;
static volatile LONG g_mw_calls = 0, g_mw_spoof = 0;
static volatile LONG g_mw_logged = 0;

static int MwModRmLen(const unsigned char* p, int* rip) {
    unsigned char m = p[0];
    int mod = m >> 6, rm = m & 7;
    int len = 1;
    if (mod == 3) return len;
    if (rm == 4) {
        unsigned char sib = p[1];
        len++;
        if (mod == 0 && (sib & 7) == 5) len += 4;
    }
    if (mod == 1) len += 1;
    else if (mod == 2) len += 4;
    else if (mod == 0 && rm == 5) { len += 4; *rip = 1; }
    return len;
}

static int MwInsnLen(const unsigned char* p, int* rip, int* rel) {
    int i = 0;
    *rip = 0; *rel = 0;
    for (int guard = 0; guard < 8; guard++) {
        unsigned char b = p[i];
        if (b == 0x66 || b == 0x67 || b == 0xF2 || b == 0xF3 || b == 0xF0 ||
            (b >= 0x40 && b <= 0x4F)) { i++; continue; }
        break;
    }
    unsigned char op = p[i];
    if ((op >= 0x50 && op <= 0x5F) || op == 0x90 || op == 0xC3) return i + 1;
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
            int r = 0;
            int ml = MwModRmLen(p + i + 2, &r);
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
        { int r = 0; int ml = MwModRmLen(p + i + 1, &r); if (r) *rip = 1; return i + 1 + ml; }
    case 0x80: case 0x83: case 0xC0: case 0xC1: case 0xC6: case 0x6B:
        { int r = 0; int ml = MwModRmLen(p + i + 1, &r); return i + 1 + ml + 1; }
    case 0x81: case 0xC7: case 0x69: case 0xF7:
        { int r = 0; int ml = MwModRmLen(p + i + 1, &r); return i + 1 + ml + 4; }
    case 0xA8: return i + 2;
    case 0xA9: return i + 5;
    }
    return -1;
}

static void MwReset(void) {
    EnterCriticalSection(&g_mw_cs);
    memset(g_mw_ent, 0, sizeof(g_mw_ent));
    InterlockedExchange(&g_mw_logged, 0);
    InterlockedExchange(&g_lhave, 0);
    InterlockedExchange(&g_pinned, 0);
    LeaveCriticalSection(&g_mw_cs);
}

extern "C" void Hk_MoveWriteTo(void* self, void* out) {
    LONG n = InterlockedIncrement(&g_mw_calls);
    int spoofed = 0;
    double d = 0, x = 0, y = 0, z = 0;
    if (InterlockedCompareExchange(&g_nobound, 0, 0) != 0 && self) {
        void* mi = *(void**)((unsigned char*)self + 0x18);
        void* pv = mi ? *(void**)((unsigned char*)mi + 0x10) : NULL;
        if (pv) {
            unsigned int id = *(unsigned int*)((unsigned char*)self + 0x10);
            float* f = (float*)((unsigned char*)pv + 0x10);
            x = f[0]; y = f[1]; z = f[2];
            LONG lid = InterlockedCompareExchange(&g_local_id, 0, 0);
            BOOL isLocal = (lid && (unsigned int)lid == id);
            EnterCriticalSection(&g_mw_cs);
            if (!g_lhave) {
                // first packet after F7 ON seeds the shared anchor
                g_la[0] = x; g_la[1] = y; g_la[2] = z;
                g_lo[0] = x; g_lo[1] = y; g_lo[2] = z;
                InterlockedExchange(&g_lhave, 1);
                isLocal = TRUE;
            }
            double dx = x - g_la[0], dy = y - g_la[1], dz = z - g_la[2];
            d = sqrt(dx * dx + dy * dy + dz * dz);
            if (isLocal) {
                // The anchor must stay at the valid point where F7 was pressed.
                // It used to follow the player while he was close to it, and
                // that is what broke ground movement near the border: the anchor
                // drifted past the map edge, the server rejected the reported
                // position (checkPosition fails) and snapped the avatar back.
                if (!InterlockedCompareExchange(&g_pinned, 0, 0) && d > g_mw_R) {
                    InterlockedExchange(&g_pinned, 1);
                    L("tether: local avatar left the anchor (%.1f m) -> reporting the anchor from now on", d);
                }
                if (InterlockedCompareExchange(&g_pinned, 0, 0)) {
                    f[0] = (float)g_la[0]; f[1] = (float)g_la[1]; f[2] = (float)g_la[2];
                    spoofed = 1;
                    InterlockedIncrement(&g_mw_spoof);
                }
            } else if (d > g_mw_clamp) {
                // any other entity (the previous avatar after a character
                // switch, team-mates, avatars spawned by the server) must not
                // leak a far-away position either - otherwise the server
                // checkPosition() fails and kills / teleports the player.
                // A generous radius keeps ordinary mobs / NPCs next to the
                // anchor untouched.
                f[0] = (float)g_la[0]; f[1] = (float)g_la[1]; f[2] = (float)g_la[2];
                spoofed = 1;
                InterlockedIncrement(&g_mw_spoof);
            }
            LeaveCriticalSection(&g_mw_cs);
        }
    }
    if (spoofed && InterlockedIncrement(&g_mw_logged) <= 20)
        L("tether(id=%u): %.1f %.1f %.1f is %.0f m away -> server keeps the anchor",
          *(unsigned int*)((unsigned char*)self + 0x10), x, y, z, d);
    ((void (*)(void*, void*))g_mw_tramp)(self, out);
}

// ---------------------------------------------- outgoing move packet ---
// CBT2 has no Proto.EntityMoveInfo, so the position cannot be pinned on the
// managed side.  The client still sends its own movement as a small packet
// through enet_peer_send.  The payload is obfuscated, so the position cannot be
// rewritten in place; instead the movement packets are dropped while the
// avatar is away from the anchor and the server keeps the last valid point.
static void* g_send_target = NULL;
static void* g_send_cave = NULL;
static unsigned char g_send_saved[5];
static CRITICAL_SECTION g_send_cs;
static volatile LONG g_send_cs_ready = 0;
static volatile LONG g_send_tried = 0;
static volatile LONG g_send_calls = 0;
static volatile LONG g_send_drop = 0;     // packets blocked by the pin
// Which outgoing packets the pin swallows.  The movement report is the only
// packet in this size range that carries the avatar position: the client sends
// it both reliable and unreliable, 40..200 bytes, about ten times per second.
// Dropping both kinds is what keeps the server from following the avatar out of
// the map; reliable-only was not enough (the unreliable copy still got through).
static volatile LONG g_pin_min = 40;
static volatile LONG g_pin_max = 200;
static volatile LONG g_pin_flags = -1;    // -1 any, 0 unreliable only, 1 reliable only
// The server keeps the avatar at the last point it was told about.  The mod
// remembers that point when F7 goes on and only swallows packets while the
// avatar is away from it, so walking around near the anchor is untouched.
static volatile LONG64 g_pin_anchor_x = 0, g_pin_anchor_y = 0, g_pin_anchor_z = 0;
static volatile LONG g_pin_anchor_ok = 0;
#define PIN_RADIUS 5.0
// After the avatar comes back to the anchor the client's own move state needs a
// moment to catch up: a packet sent right after a jump carries the old x/z with
// the new y, the server fails checkPosition and starts a scene transfer.  Keep
// swallowing the movement report for a short while after the last "away" frame.
static volatile LONG64 g_pin_last_away_ms = 0;
#define PIN_SETTLE_MS 4000

static LONG64 PinNowMs(void) {
    LARGE_INTEGER q, f;
    static LONG64 freq = 0;
    if (!freq) { QueryPerformanceFrequency(&f); freq = f.QuadPart ? f.QuadPart : 1; }
    QueryPerformanceCounter(&q);
    return (LONG64)(q.QuadPart * 1000 / freq);
}

static void PinAnchorSet(const double p[3]) {
    LONG64 bx, by, bz;
    memcpy(&bx, &p[0], 8); memcpy(&by, &p[1], 8); memcpy(&bz, &p[2], 8);
    InterlockedExchange64(&g_pin_anchor_x, bx);
    InterlockedExchange64(&g_pin_anchor_y, by);
    InterlockedExchange64(&g_pin_anchor_z, bz);
    InterlockedExchange(&g_pin_anchor_ok, 1);
}

static void SendWriteBytes(void* at, const unsigned char* b, size_t n) {
    DWORD old = 0;
    VirtualProtect(at, n, PAGE_EXECUTE_READWRITE, &old);
    memcpy(at, b, n);
    VirtualProtect(at, n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, n);
}
static void SendPatchJump(void) {
    unsigned char p[5];
    p[0] = 0xE9;
    *(int32_t*)(p + 1) = (int32_t)((uintptr_t)g_send_cave - ((uintptr_t)g_send_target + 5));
    SendWriteBytes(g_send_target, p, 5);
}

extern "C" int Hk_PeerSend(void* peer, unsigned char channel, void* packet) {
    LONG n = InterlockedIncrement(&g_send_calls);
    if (packet) {
        unsigned char* p = (unsigned char*)packet;
        size_t refc = *(size_t*)(p + 0);
        unsigned flags = *(unsigned*)(p + 8);
        unsigned char* data = *(unsigned char**)(p + 0x10);
        size_t dlen = *(size_t*)(p + 0x18);
        // Pin mode: the client must not report the avatar beyond the map, so
        // the movement packets are not sent at all.  The server keeps the last
        // valid position and never runs checkPosition on the far point.
        if (InterlockedCompareExchange(&g_nobound, 0, 0) && data && refc < 1000000) {
            double ax = 0, ay = 0, az = 0;
            LONG64 bx = InterlockedCompareExchange64(&g_pin_anchor_x, 0, 0);
            LONG64 by = InterlockedCompareExchange64(&g_pin_anchor_y, 0, 0);
            LONG64 bz = InterlockedCompareExchange64(&g_pin_anchor_z, 0, 0);
            memcpy(&ax, &bx, 8); memcpy(&ay, &by, 8); memcpy(&az, &bz, 8);
            double ddx = g_real[0] - ax, ddy = g_real[1] - ay, ddz = g_real[2] - az;
            int away = InterlockedCompareExchange(&g_pin_anchor_ok, 0, 0) &&
                       (ddx * ddx + ddy * ddy + ddz * ddz) > (PIN_RADIUS * PIN_RADIUS);
            LONG64 nowms = PinNowMs();
            int settling = 0;
            if (away) {
                InterlockedExchange64(&g_pin_last_away_ms, nowms);
            } else {
                LONG64 lastAway = InterlockedCompareExchange64(&g_pin_last_away_ms, 0, 0);
                if (lastAway && nowms - lastAway < PIN_SETTLE_MS) settling = 1;
            }
            LONG minlen = InterlockedCompareExchange(&g_pin_min, 0, 0);
            LONG maxlen = InterlockedCompareExchange(&g_pin_max, 0, 0);
            LONG flagsreq = InterlockedCompareExchange(&g_pin_flags, 0, 0);
            int matchlen = (LONG)dlen >= minlen && (LONG)dlen <= maxlen;
            int matchflags = flagsreq < 0 || (flagsreq == 0 ? flags == 0 : flags != 0);
            if ((away || settling) && matchlen && matchflags) {
                LONG d = InterlockedIncrement(&g_send_drop);
                if (d <= 8 || (d % 200) == 0)
                    L("pin: dropped packet #%ld len=%zu fl=%x (total=%ld%s)", n, dlen, flags, d,
                      settling ? ", settle" : "");
                return 0;
            }
        }
    }
    EnterCriticalSection(&g_send_cs);
    SendWriteBytes(g_send_target, g_send_saved, 5);
    int r = ((int(*)(void*, unsigned char, void*))g_send_target)(peer, channel, packet);
    SendPatchJump();
    LeaveCriticalSection(&g_send_cs);
    return r;
}

static void EnsureSendHook(void) {
    if (!g_send_cs_ready) return;
    if (InterlockedCompareExchange(&g_send_tried, 0, 0) != 0) return;
    HMODULE e = GetModuleHandleA("enet.dll");
    if (!e) return;                        // enet is loaded later - retry
    InterlockedExchange(&g_send_tried, 1);
    g_send_target = (void*)GetProcAddress(e, "enet_peer_send");
    if (!g_send_target) { L("send hook: enet_peer_send not found"); return; }
    g_send_cave = AllocNear((uintptr_t)g_send_target, 0x1000);
    if (!g_send_cave) { L("send hook: no code cave near enet"); return; }
    unsigned char* c = (unsigned char*)g_send_cave;
    c[0] = 0x48; c[1] = 0xB8;
    *(void**)(c + 2) = (void*)&Hk_PeerSend;
    c[10] = 0xFF; c[11] = 0xE0;
    memcpy(g_send_saved, g_send_target, 5);
    SendPatchJump();
    L("send hook: enet_peer_send %p -> %p", g_send_target, g_send_cave);
}

// -------------------------------------------- transform position guard ---
// While noclip is on, every game-side attempt to move the avatar's transform is
// replaced by our own target position.  Without this the client keeps applying
// the server's (tethered) position, which drags the avatar back and eats most of
// the flight speed.
static void* g_sp_tramp = NULL;
static void* g_sp_fn = NULL;
static volatile LONG g_sp_installed = 0;
static volatile LONG g_sp_blocked = 0;

extern "C" void Hk_SetPos(void* self, void* v) {
    if (g_on && self && v && self == g_tr) {
        float* f = (float*)v;
        double dx = f[0] - g_target[0];
        double dy = f[1] - g_target[1];
        double dz = f[2] - g_target[2];
        double d = sqrt(dx * dx + dy * dy + dz * dz);
        if (d > YIELD_DIST) {
            // authoritative teleport, not a physics nudge: let it through so the
            // scene transfer can complete (Tick will switch noclip off)
            static LONG passes = 0;
            if (InterlockedIncrement(&passes) <= 5)
                L("position guard: passing a game-side move of %.0f m through", d);
        } else {
            f[0] = (float)g_target[0];
            f[1] = (float)g_target[1];
            f[2] = (float)g_target[2];
            if (InterlockedIncrement(&g_sp_blocked) == 1)
                L("position guard: game-side moves of the avatar are overridden");
        }
    }
    ((void (*)(void*, void*))g_sp_tramp)(self, v);
}

static void InstallSetPosHook(void) {
    if (InterlockedCompareExchange(&g_sp_installed, 0, 0) || !g_trcls) return;
    const void* m = FindMethod(g_trcls, "INTERNAL_set_position", 1);
    if (!m) m = FindMethod(g_trcls, "INTERNAL_set_position", 2);
    if (!m) { L("guard: INTERNAL_set_position not found"); return; }
    void* target = *(void**)m;
    g_sp_fn = target;
    unsigned char* t = (unsigned char*)target;
    int total = 0;
    while (total < 5) {
        int r = 0, rl = 0;
        int len = MwInsnLen(t + total, &r, &rl);
        if (len <= 0 || r || rl) {
            L("guard: cannot decode prologue (+%d len=%d rip=%d rel=%d)", total, len, r, rl);
            return;
        }
        total += len;
    }
    unsigned char* tramp = (unsigned char*)AllocNear((uintptr_t)target, 0x1000);
    if (!tramp) { L("guard: no memory near target"); return; }
    memcpy(tramp, t, total);
    unsigned char* p = tramp + total;
    *p++ = 0x48; *p++ = 0xB8; *(void**)p = (void*)((uintptr_t)target + total); p += 8;
    *p++ = 0xFF; *p++ = 0xE0;
    unsigned char* stub = (unsigned char*)AllocNear((uintptr_t)target, 0x1000);
    if (!stub) { L("guard: no memory for stub"); return; }
    unsigned char* s = stub;
    *s++ = 0x48; *s++ = 0xB8; *(void**)s = (void*)&Hk_SetPos; s += 8;
    *s++ = 0xFF; *s++ = 0xE0;
    unsigned char patch[5];
    patch[0] = 0xE9;
    *(int32_t*)(patch + 1) = (int32_t)((int64_t)stub - (int64_t)((uintptr_t)target + 5));
    DWORD old = 0;
    if (!VirtualProtect(target, 5, PAGE_EXECUTE_READWRITE, &old)) { L("guard: VirtualProtect failed"); return; }
    memcpy(target, patch, 5);
    VirtualProtect(target, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), target, 5);
    g_sp_tramp = tramp;
    InterlockedExchange(&g_sp_installed, 1);
    L("guard: hooked Transform.INTERNAL_set_position at %p (%d prologue bytes)", target, total);
}

static int InstallMoveHook(void* target, void* hookfn) {    unsigned char* t = (unsigned char*)target;
    int total = 0;
    while (total < 5) {
        int r = 0, rl = 0;
        int len = MwInsnLen(t + total, &r, &rl);
        if (len <= 0 || r || rl) {
            L("tether: cannot decode prologue (+%d len=%d rip=%d rel=%d)", total, len, r, rl);
            return 0;
        }
        total += len;
    }
    unsigned char* tramp = (unsigned char*)AllocNear((uintptr_t)target, 0x1000);
    unsigned char* stub = (unsigned char*)AllocNear((uintptr_t)target, 0x1000);
    if (!tramp || !stub) { L("tether: no memory near target"); return 0; }
    memcpy(tramp, t, total);
    unsigned char* p = tramp + total;
    *p++ = 0x48; *p++ = 0xB8; *(void**)p = (void*)((uintptr_t)target + total); p += 8;
    *p++ = 0xFF; *p++ = 0xE0;
    unsigned char* s = stub;
    *s++ = 0x48; *s++ = 0xB8; *(void**)s = hookfn; s += 8;
    *s++ = 0xFF; *s++ = 0xE0;
    unsigned char patch[5];
    patch[0] = 0xE9;
    *(int32_t*)(patch + 1) = (int32_t)((int64_t)stub - (int64_t)((uintptr_t)target + 5));
    DWORD old = 0;
    if (!VirtualProtect(target, 5, PAGE_EXECUTE_READWRITE, &old)) return 0;
    memcpy(target, patch, 5);
    VirtualProtect(target, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), target, 5);
    g_mw_tramp = tramp;
    g_mw_stub = stub;
    L("tether: hooked Proto.EntityMoveInfo.WriteTo at %p (%d prologue bytes)", target, total);
    return 1;
}

static void ResolveTether(void) {
    if (g_mw_hooked || !g_asmcsharp) return;
    void* cls = ((fn_class_from_name)P_class_from_name)(g_asmcsharp, "Proto", "EntityMoveInfo");
    if (!cls) return;
    const void* m = FindMethod(cls, "WriteTo", 1);
    if (!m) { L("tether: WriteTo not found"); return; }
    g_mw_fn = *(void**)m;
    L("tether: EntityMoveInfo.WriteTo=%p", g_mw_fn);
    if (InstallMoveHook(g_mw_fn, (void*)&Hk_MoveWriteTo)) g_mw_hooked = 1;
}

// ------------------------------------------------------------------- HUD ---
// Small always-on-top click-through panel over the game window that shows the
// state of F6 / F7 / F8 and flashes for a moment when one of them changes.
#define OV_W 720
#define OV_H 52
static HWND g_ov = NULL;
static int g_ov_w = 220;
static volatile LONG g_ov_st[3] = { -1, -1, -1 };
static volatile LONG g_ov_t[3] = { 0, 0, 0 };
static volatile LONG g_ov_show = 0;   // tick of the last F-key toggle

static BOOL CALLBACK OvEnumProc(HWND h, LPARAM lp) {
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid != GetCurrentProcessId()) return TRUE;
    if (!IsWindowVisible(h)) return TRUE;
    wchar_t cls[64];
    if (!GetClassNameW(h, cls, 64)) return TRUE;
    if (wcscmp(cls, L"UnityWndClass") != 0) return TRUE;
    *(HWND*)lp = h;
    return FALSE;
}

static HWND OvFindGame(void) {
    HWND found = NULL;
    EnumWindows(OvEnumProc, (LPARAM)&found);
    return found;
}

static void OvPaint(HWND h) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT rc;
    GetClientRect(h, &rc);
    HBRUSH bg = CreateSolidBrush(RGB(1, 2, 3));
    FillRect(dc, &rc, bg);
    DeleteObject(bg);
    SetBkMode(dc, TRANSPARENT);
    HFONT f = CreateFontW(-18, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                          OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                          DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    HGDIOBJ of = SelectObject(dc, f);
    static const wchar_t* names[3] = { L"F6  Паймон", L"F7  Границы", L"F8  Полёт" };
    int x = 10;
    DWORD now = GetTickCount();
    for (int i = 0; i < 3; i++) {
        int na = 0;   // F7 is a real mode in CBT2: outgoing move packets are pinned
        int on = !na && g_ov_st[i] > 0;
        int flash = !na && (DWORD)(now - (DWORD)g_ov_t[i]) < 1500;
        wchar_t buf[64];
        if (na) _snwprintf_s(buf, 64, _TRUNCATE, L"%s  Н/Д", names[i]);
        else _snwprintf_s(buf, 64, _TRUNCATE, L"%s  %s", names[i], on ? L"ВКЛ" : L"ВЫКЛ");
        SIZE sz = { 0, 0 };
        GetTextExtentPoint32W(dc, buf, (int)wcslen(buf), &sz);
        RECT pill = { x, 9, x + sz.cx + 24, 9 + 34 };
        COLORREF c = na ? RGB(38, 40, 48)
                        : on ? (flash ? RGB(24, 150, 80) : RGB(18, 78, 46))
                             : (flash ? RGB(140, 74, 24) : RGB(38, 40, 48));
        HBRUSH pb = CreateSolidBrush(c);
        FillRect(dc, &pill, pb);
        DeleteObject(pb);
        SetTextColor(dc, na ? RGB(150, 152, 160) : (on ? RGB(210, 255, 225) : RGB(190, 192, 200)));
        DrawTextW(dc, buf, -1, &pill, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        x = pill.right + 10;
    }
    g_ov_w = x;
    SelectObject(dc, of);
    DeleteObject(f);
    EndPaint(h, &ps);
}

static LRESULT CALLBACK OvProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        OvPaint(h);
        return 0;
    case WM_TIMER: {
        DWORD now = GetTickCount();
        if ((DWORD)(now - (DWORD)g_ov_show) > 3000) {
            ShowWindow(h, SW_HIDE);
            return 0;
        }
        HWND g = OvFindGame();
        if (g) {
            RECT cr;
            GetClientRect(g, &cr);
            POINT p = { 0, 0 };
            ClientToScreen(g, &p);
            int ww = cr.right - cr.left;
            SetWindowPos(h, HWND_TOPMOST, p.x + (ww - g_ov_w) / 2, p.y + 92, g_ov_w, OV_H,
                         SWP_NOACTIVATE | SWP_SHOWWINDOW);
        }
        return 0;
    }
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    }
    return DefWindowProcW(h, m, w, l);
}

static DWORD WINAPI OvThread(LPVOID) {
    WNDCLASSW wc;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = OvProc;
    wc.hInstance = g_self;
    wc.lpszClassName = L"NoclipOverlay";
    RegisterClassW(&wc);
    g_ov = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST |
                           WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                           L"NoclipOverlay", L"noclip", WS_POPUP, 0, 0, OV_W, OV_H,
                           NULL, NULL, g_self, NULL);
    if (!g_ov) return 0;
    SetLayeredWindowAttributes(g_ov, RGB(1, 2, 3), 0, LWA_COLORKEY);
    SetTimer(g_ov, 1, 250, NULL);
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}

static void OvSync(void) {
    if (!g_ov) return;
    LONG s[3];
    s[0] = InterlockedCompareExchange(&g_nopaimon, 0, 0);
    s[1] = InterlockedCompareExchange(&g_nobound, 0, 0);
    s[2] = InterlockedCompareExchange(&g_on, 0, 0);
    int changed = 0;
    for (int i = 0; i < 3; i++) {
        if (g_ov_st[i] != s[i]) {
            int first = (g_ov_st[i] != -1);
            g_ov_st[i] = s[i];
            if (first) {
                g_ov_t[i] = (LONG)GetTickCount();
                g_ov_show = g_ov_t[i];
            }
            changed = 1;
        }
    }
    if (changed) InvalidateRect(g_ov, NULL, FALSE);
}

// Automation hook for the test scripts: %TEMP%\opencode\noclip_cmd.txt holds one
// word (f6 / f7 / f8 / status).  The file is deleted once the command is taken.
// The game keys do exactly the same thing, so this is only a convenience.
static void PollCommand(int* cF6, int* cF7, int* cF8) {
    char path[MAX_PATH];
    if (!GetEnvironmentVariableA("TEMP", path, MAX_PATH)) return;
    strncat(path, "\\opencode\\noclip_cmd.txt", MAX_PATH - strlen(path) - 1);
    FILE* f = fopen(path, "r");
    if (!f) return;
    char line[160] = { 0 };
    if (!fgets(line, sizeof(line), f)) line[0] = 0;
    fclose(f);
    DeleteFileA(path);
    char cmd[32] = { 0 };
    if (sscanf(line, "%31s", cmd) != 1) return;
    if (!_stricmp(cmd, "f6")) *cF6 = 1;
    else if (!_stricmp(cmd, "f7")) *cF7 = 1;
    else if (!_stricmp(cmd, "f8")) *cF8 = 1;
    else if (!_stricmp(cmd, "status"))
        L("status: noclip=%ld pin=%ld pos %.2f %.2f %.2f target %.2f %.2f %.2f drops=%ld",
          g_on, g_nobound, g_real[0], g_real[1], g_real[2],
          g_target[0], g_target[1], g_target[2], g_send_drop);
    else if (!_stricmp(cmd, "goto")) {
        double x = 0, y = 0, z = 0;
        if (sscanf(line, "%*s %lf %lf %lf", &x, &y, &z) == 3) {
            g_target[0] = x; g_target[1] = y; g_target[2] = z;
            InterlockedExchange(&g_haveTarget, 1);
            InterlockedExchange(&g_goto_grace, 120);   // ~2 s at 60 fps
            L("goto %.2f %.2f %.2f (noclip=%ld)", x, y, z, g_on);
        }
    }
}

static DWORD WINAPI Probe(LPVOID) {
    InitLogPath();
    g_log = fopen(g_logpath, "a");
    if (!g_log) return 0;
    g_worker_tid = GetCurrentThreadId();
    L("=== noclip mod pid=%lu worker=%lu log=%s ===", GetCurrentProcessId(), g_worker_tid, g_logpath);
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
    ResolveTether();

    // low-level input hooks (own thread with a message pump)
    HANDLE ht = CreateThread(NULL, 0, HookThread, NULL, 0, NULL);
    if (ht) CloseHandle(ht);

    void* time_cls = ((fn_class_from_name)P_class_from_name)(g_unity, "UnityEngine", "Time");
    const void* m = FindMethod(time_cls, "get_deltaTime", 0);
    if (!m) { L("no deltaTime"); return 0; }
    g_fn = *(void**)m;
    InstallHook(g_fn);

    // ---- key polling + diagnostics (this thread) ----
    int prevF8 = 0, prevF7 = 0, prevF6 = 0, prevN0 = 0;
    LONG lastCalls = -1;
    DWORD lastBeat = GetTickCount();
    DWORD tF8 = 0, tF7 = 0, tF6 = 0;
    for (;;) {
        int cF6 = 0, cF7 = 0, cF8 = 0;
        PollCommand(&cF6, &cF7, &cF8);
        int f8 = (GetAsyncKeyState(VK_F8) & 0x8000) != 0;
        int f7 = (GetAsyncKeyState(VK_F7) & 0x8000) != 0;
        int f6 = (GetAsyncKeyState(VK_F6) & 0x8000) != 0;
        int n0 = (GetAsyncKeyState(VK_NUMPAD0) & 0x8000) != 0;
        DWORD tick = GetTickCount();
        // debounce: synthetic key events can report the same press twice
        if (((f8 && !prevF8) || (n0 && !prevN0) || cF8) && tick - tF8 > 250) {
            tF8 = tick;
            int on = !g_on;
            InterlockedExchange(&g_on, on);
            L("F8 noclip -> %s (calls=%ld)", on ? "ON" : "OFF", g_calls);
            if (!on && InterlockedCompareExchange(&g_nobound, 0, 0)) {
                double ax = 0, ay = 0, az = 0;
                LONG64 bx = InterlockedCompareExchange64(&g_pin_anchor_x, 0, 0);
                LONG64 by = InterlockedCompareExchange64(&g_pin_anchor_y, 0, 0);
                LONG64 bz = InterlockedCompareExchange64(&g_pin_anchor_z, 0, 0);
                memcpy(&ax, &bx, 8); memcpy(&ay, &by, 8); memcpy(&az, &bz, 8);
                double dx = g_real[0] - ax, dy = g_real[1] - ay, dz = g_real[2] - az;
                double d = sqrt(dx * dx + dy * dy + dz * dz);
                if (d > PIN_RADIUS)
                    L("warning: noclip OFF %.0f m away from the pin anchor - fly back and turn F8 off near it, then F7", d);
            }
        }
        if (((f7 && !prevF7) || cF7) && tick - tF7 > 250) {
            tF7 = tick;
            int on = !g_nobound;
            InterlockedExchange(&g_nobound, on);
            InterlockedExchange64(&g_pin_last_away_ms, 0);
            if (on) {
                if (InterlockedCompareExchange(&g_haveReal, 0, 0)) PinAnchorSet(g_real);
                else InterlockedExchange(&g_pin_anchor_ok, 0);
            }
            L("F7 border pin -> %s (anchor %.1f %.1f %.1f)", on ? "ON" : "OFF",
              g_real[0], g_real[1], g_real[2]);
        }
        if (((f6 && !prevF6) || cF6) && tick - tF6 > 250) {
            tF6 = tick;
            int on = !g_nopaimon;
            InterlockedExchange(&g_nopaimon, on);
            L("F6 Paimon return protection -> %s", on ? "ON (no teleport back)" : "OFF");
        }
        prevF8 = f8; prevF7 = f7; prevF6 = f6; prevN0 = n0;

        DWORD now = GetTickCount();
        if (now - lastBeat > 5000) {
            lastBeat = now;
            LONG c = g_calls;
            L("beat: calls=%ld (delta=%ld) noclip=%ld noBoundary=%ld noPaimon=%ld applied=%ld main=%lu fnbyte=%02X hooks=%ld swallow=%ld tether=%ld send=%ld drop=%ld",
              c, lastCalls < 0 ? -1 : c - lastCalls, g_on, g_nobound, g_nopaimon, g_applied, g_main_tid,
              ((unsigned char*)g_fn)[0], g_hooks_ready, g_swallow, g_mw_spoof, g_send_calls, g_send_drop);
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
        InitializeCriticalSection(&g_mw_cs);
        InitializeCriticalSection(&g_send_cs);
        InterlockedExchange(&g_send_cs_ready, 1);
        InterlockedExchange(&g_cs_ready, 1);
        HANDLE h = CreateThread(NULL, 0, Probe, NULL, 0, NULL);
        if (h) CloseHandle(h);
        HANDLE ho = CreateThread(NULL, 0, OvThread, NULL, 0, NULL);
        if (ho) CloseHandle(ho);
    }
    return TRUE;
}


