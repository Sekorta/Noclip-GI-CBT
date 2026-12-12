// probe3.cpp - read-only recon, stage 2.
// Correct image names for this old Unity build (UnityEngine.dll), read the main
// camera, and enumerate every Camera / CharacterController with its position,
// so we can spot the player object.  Still no writes.
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <math.h>

#define LOGPATH "probe3.log"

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

// invoke a 0-arg Vector3-returning getter, return pointer to the value (boxed)
static float* Vec3Of(void* obj, const char* getter, const char* label) {
    static float out[3];
    if (!obj) return NULL;
    void* cls = ((fn_object_get_class)P_object_get_class)(obj);
    const void* m = FindMethod(cls, getter, 0);
    if (!m) { L("%s: no %s", label, getter); return NULL; }
    void* exc = NULL;
    void* res = ((fn_runtime_invoke)P_runtime_invoke)(m, obj, NULL, &exc);
    if (!res) { L("%s: %s -> null (exc %p)", label, getter, exc); return NULL; }
    float* v = (float*)((fn_object_unbox)P_object_unbox)(res);
    float* raw = (float*)res;
    L("%s: %s raw %.2f %.2f %.2f | unbox %.2f %.2f %.2f", label, getter,
      raw[0], raw[1], raw[2], v ? v[0] : 0, v ? v[1] : 0, v ? v[2] : 0);
    if (v) { out[0] = v[0]; out[1] = v[1]; out[2] = v[2]; return out; }
    out[0] = raw[0]; out[1] = raw[1]; out[2] = raw[2];
    return out;
}

static void* GetComponent(void* comp, const char* getter) {
    void* cls = ((fn_object_get_class)P_object_get_class)(comp);
    const void* m = FindMethod(cls, getter, 0);
    if (!m) return NULL;
    void* exc = NULL;
    return ((fn_runtime_invoke)P_runtime_invoke)(m, comp, NULL, &exc);
}

static void DumpObjects(void* unity_img, void* objcls, const char* cls_name,
                        void* compcls, float cam[3]) {
    void* type = NULL;
    if (P_class_get_type && P_type_get_object)
        type = ((fn_type_get_object)P_type_get_object)(((fn_class_get_type)P_class_get_type)(compcls));
    const void* find = FindMethod(objcls, "FindObjectsOfType", 1);
    L("FindObjectsOfType(%s) method=%p typeobj=%p", cls_name, (void*)find, type);
    if (!find || !type) return;
    void* args[1] = { type };
    void* exc = NULL;
    void* arr = ((fn_runtime_invoke)P_runtime_invoke)(find, NULL, args, &exc);
    L("  -> arr=%p exc=%p", arr, exc);
    if (!arr) return;
    uint32_t len = ((fn_array_length)P_array_length)(arr);
    L("  -> count=%u", len);
    char** data = (char**)arr;
    char** elems = (char**)((char*)arr + 32);   // Il2CppArray header on x64
    for (uint32_t i = 0; i < len && i < 64; i++) {
        void* c = elems[i];
        if (!c) continue;
        char name[128] = "?";
        void* go = GetComponent(c, "get_gameObject");
        if (go) {
            void* nm = GetComponent(go, "get_name");
            StrOf(nm, name, sizeof(name));
        }
        float* p = Vec3Of(c, "get_transform", "?");
        float pos[3] = { 0, 0, 0 };
        if (p) { pos[0] = p[0]; pos[1] = p[1]; pos[2] = p[2]; }
        // transform position
        void* tr = GetComponent(c, "get_transform");
        float* tp = tr ? Vec3Of(tr, "get_position", "  ") : NULL;
        double dist = -1;
        if (tp && cam) {
            double dx = tp[0] - cam[0], dy = tp[1] - cam[1], dz = tp[2] - cam[2];
            dist = sqrt(dx * dx + dy * dy + dz * dz);
        }
        L("  [%u] %-28s %-22s pos=%.1f %.1f %.1f dist_to_cam=%.1f",
          i, name, TypeName(((fn_object_get_class)P_object_get_class)(c)),
          tp ? tp[0] : 0, tp ? tp[1] : 0, tp ? tp[2] : 0, dist);
    }
}

static DWORD WINAPI Probe(LPVOID) {
    g_log = fopen(LOGPATH, "a");
    if (!g_log) return 0;
    L("=== probe3 pid=%lu ===", GetCurrentProcessId());
    g_mod = GetModuleHandleA("UserAssembly.dll");
    if (!g_mod) { L("no module"); return 0; }
    L("base=%p", (void*)g_mod);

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
    if (!dom) { L("no domain"); return 0; }
    ((fn_thread_attach)P_thread_attach)(dom);

    size_t n = 0;
    const void** asms = ((fn_domain_get_assemblies)P_domain_get_assemblies)(dom, &n);
    void* unity = NULL;
    for (size_t i = 0; i < n; i++) {
        void* img = asms[i] ? ((fn_assembly_get_image)P_assembly_get_image)(asms[i]) : NULL;
        if (!img) continue;
        const char* nm = ((fn_image_get_name)P_image_get_name)(img);
        if (nm && !strcmp(nm, "UnityEngine.dll")) unity = img;
    }
    L("UnityEngine.dll image=%p", unity);
    if (!unity) return 0;

    void* cam_cls = ((fn_class_from_name)P_class_from_name)(unity, "UnityEngine", "Camera");
    void* obj_cls = ((fn_class_from_name)P_class_from_name)(unity, "UnityEngine", "Object");
    void* tr_cls = ((fn_class_from_name)P_class_from_name)(unity, "UnityEngine", "Transform");
    void* cc_cls = ((fn_class_from_name)P_class_from_name)(unity, "UnityEngine", "CharacterController");
    void* mf_cls = ((fn_class_from_name)P_class_from_name)(unity, "UnityEngine", "MonoBehaviour");
    L("Camera=%p Object=%p Transform=%p CharacterController=%p", cam_cls, obj_cls, tr_cls, cc_cls);

    float cam[3] = { 0, 0, 0 };
    if (cam_cls) {
        const void* gm = FindMethod(cam_cls, "get_main", 0);
        L("Camera.get_main=%p", (void*)gm);
        if (gm) {
            void* exc = NULL;
            void* o = ((fn_runtime_invoke)P_runtime_invoke)(gm, NULL, NULL, &exc);
            L("Camera.main=%p exc=%p", o, exc);
            if (o) {
                void* tr = GetComponent(o, "get_transform");
                float* p = tr ? Vec3Of(tr, "get_position", "Camera") : NULL;
                if (p) { cam[0] = p[0]; cam[1] = p[1]; cam[2] = p[2]; }
            }
        }
    }

    if (obj_cls && cam_cls) DumpObjects(unity, obj_cls, "Camera", cam_cls, cam);
    if (obj_cls && cc_cls) DumpObjects(unity, obj_cls, "CharacterController", cc_cls, cam);

    L("=== probe3 done ===");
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
