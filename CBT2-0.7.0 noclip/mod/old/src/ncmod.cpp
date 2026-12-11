// ncmod.cpp - Genshin CBT 1.3 noclip mod, stage 3.
// Main-thread hook (Time.get_deltaTime) + read-only scene probing to locate the
// local player object.
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <math.h>

#define LOGPATH "ncmod.log"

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
static void L(const char* fmt, ...) {
    if (!g_log) return;
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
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

static const void* FindMethod(void* klass, const char* name, int argc) {
    void* k = klass;
    for (int d = 0; k && d < 12; d++) {
        const void* m = ((fn_class_get_method_from_name)P_class_get_method_from_name)(k, name, argc);
        if (m) return m;
        k = ((fn_class_get_parent)P_class_get_parent)(k);
    }
    return NULL;
}

static const char* TypeName(void* klass) {
    static char buf[256];
    if (!klass) return "?";
    const char* ns = ((fn_class_get_namespace)P_class_get_namespace)(klass);
    const char* n = ((fn_class_get_name)P_class_get_name)(klass);
    if (ns && *ns) _snprintf_s(buf, sizeof(buf), _TRUNCATE, "%s.%s", ns, n);
    else _snprintf_s(buf, sizeof(buf), _TRUNCATE, "%s", n);
    return buf;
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

static void* Call0(void* obj, const void* m) {
    if (!m) return NULL;
    void* exc = NULL;
    return ((fn_runtime_invoke)P_runtime_invoke)(m, obj, NULL, &exc);
}

static void* Call1(void* obj, const void* m, void* a0) {
    if (!m) return NULL;
    void* args[1] = { a0 };
    void* exc = NULL;
    return ((fn_runtime_invoke)P_runtime_invoke)(m, obj, args, &exc);
}

static int Vec3(void* obj, const char* getter, double out[3]) {
    if (!obj) return 0;
    void* cls = ((fn_object_get_class)P_object_get_class)(obj);
    const void* m = FindMethod(cls, getter, 0);
    void* r = Call0(obj, m);
    if (!r) return 0;
    float* v = (float*)((fn_object_unbox)P_object_unbox)(r);
    if (!v) return 0;
    out[0] = v[0]; out[1] = v[1]; out[2] = v[2];
    return 1;
}

static void* GetComponent(void* obj, const char* getter) {
    if (!obj) return NULL;
    void* cls = ((fn_object_get_class)P_object_get_class)(obj);
    return Call0(obj, FindMethod(cls, getter, 0));
}

static void* FindObjectsOfType(void* compcls, uint32_t* count) {
    *count = 0;
    if (!compcls || !g_objcls) return NULL;
    void* type = ((fn_type_get_object)P_type_get_object)(((fn_class_get_type)P_class_get_type)(compcls));
    const void* find = FindMethod(g_objcls, "FindObjectsOfType", 1);
    void* arr = Call1(NULL, find, type);
    if (!arr) return NULL;
    *count = ((fn_array_length)P_array_length)(arr);
    return arr;
}

static void DumpNear(const char* label, void* compcls, double cam[3],
                     double radius, int maxout) {
    uint32_t cnt = 0;
    void* arr = FindObjectsOfType(compcls, &cnt);
    L("%s: total=%u", label, cnt);
    if (!arr) return;
    char** elems = (char**)((char*)arr + 32);
    int shown = 0;
    for (uint32_t i = 0; i < cnt; i++) {
        char* c = elems[i];
        if (!c) continue;
        double p[3];
        if (!Vec3(c, "get_position", p)) continue;
        double dx = p[0] - cam[0], dy = p[1] - cam[1], dz = p[2] - cam[2];
        double d = sqrt(dx * dx + dy * dy + dz * dz);
        if (d > radius) continue;
        char name[160] = "?";
        void* nm = GetComponent(c, "get_name");
        StrOf(nm, name, sizeof(name));
        L("   %-30s pos %.1f %.1f %.1f  d=%.1f", name, p[0], p[1], p[2], d);
        if (++shown >= maxout) break;
    }
}

static void DumpByTypeName(void* cls, const char* label) {
    uint32_t cnt = 0;
    void* arr = FindObjectsOfType(cls, &cnt);
    L("%s: total=%u", label, cnt);
    if (!arr) return;
    char** elems = (char**)((char*)arr + 32);
    for (uint32_t i = 0; i < cnt && i < 40; i++) {
        char* c = elems[i];
        if (!c) continue;
        char name[160] = "?";
        StrOf(GetComponent(c, "get_name"), name, sizeof(name));
        L("   %-30s %s", name, TypeName(((fn_object_get_class)P_object_get_class)(c)));
    }
}

static void DoSetup() {
    L("-- setup on main thread %lu --", GetCurrentThreadId());
    double cam[3] = { 0, 0, 0 };
    void* cam_cls = ((fn_class_from_name)P_class_from_name)(g_unity, "UnityEngine", "Camera");
    void* camobj = Call0(NULL, FindMethod(cam_cls, "get_main", 0));
    if (camobj) Vec3(GetComponent(camobj, "get_transform"), "get_position", cam);
    L("Camera.main=%p pos %.2f %.2f %.2f", camobj, cam[0], cam[1], cam[2]);

    void* tr_cls = ((fn_class_from_name)P_class_from_name)(g_unity, "UnityEngine", "Transform");
    DumpNear("Transform", tr_cls, cam, 30.0, 120);

    struct { const char* n; } extra[] = { {"Rigidbody"}, {"Collider"}, {"CapsuleCollider"},
                                          {"Animator"}, {"SkinnedMeshRenderer"} };
    for (int i = 0; i < 5; i++) {
        void* c = ((fn_class_from_name)P_class_from_name)(g_unity, "UnityEngine", extra[i].n);
        if (c) DumpNear(extra[i].n, c, cam, 25.0, 30);
    }
    L("-- setup done --");
}

extern "C" float __cdecl Hook_deltaTime() {
    LONG in = InterlockedIncrement(&g_in_hook);
    if (in == 1) {
        DWORD tid = GetCurrentThreadId();
        if (tid != g_worker_tid && g_main_tid == 0) g_main_tid = tid;
        InterlockedIncrement(&g_calls);
        if (tid == g_main_tid && InterlockedCompareExchange(&g_setup_done, 0, 0) == 0) {
            InterlockedExchange(&g_setup_done, 1);
            DoSetup();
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

static unsigned char* FindCave(size_t need, size_t* out_len) {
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
    L("cave scan: cc/90=%zu any=%zu", best_len, best_any_len);
    if (best_len >= need) { *out_len = best_len; return best; }
    if (best_any_len >= need) { *out_len = best_any_len; return best_any; }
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
        size_t got = 0;
        unsigned char* c = FindCave(16, &got);
        if (c) {
            DWORD old2 = 0;
            if (VirtualProtect(c, 16, PAGE_EXECUTE_READWRITE, &old2)) cave = c;
        }
    }
    if (!cave) { L("no code cave"); return FALSE; }
    L("cave=%p", cave);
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
    L("hook installed at %p", fn);
    return TRUE;
}

static DWORD WINAPI Probe(LPVOID) {
    g_log = fopen(LOGPATH, "a");
    if (!g_log) return 0;
    g_worker_tid = GetCurrentThreadId();
    L("=== ncmod pid=%lu worker=%lu ===", GetCurrentProcessId(), g_worker_tid);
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

    void* time_cls = ((fn_class_from_name)P_class_from_name)(g_unity, "UnityEngine", "Time");
    const void* m = FindMethod(time_cls, "get_deltaTime", 0);
    if (!m) { L("no deltaTime"); return 0; }
    InstallHook(*(void**)m);
    Sleep(10000);
    L("calls=%ld main=%lu", g_calls, g_main_tid);
    L("=== ncmod done ===");
    fclose(g_log); g_log = NULL;
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        HANDLE h = CreateThread(NULL, 0, Probe, NULL, 0, NULL);
        if (h) CloseHandle(h);
    }
    return TRUE;
}
