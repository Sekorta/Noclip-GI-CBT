// probe2.cpp - read-only IL2CPP recon for Genshin CBT 1.3.
// Stage 1: list the IL2CPP images, resolve UnityEngine types, read the main
// camera position.  No writes, no hooks.
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>

#define LOGPATH "probe2.log"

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
typedef int (*fn_class_get_method_count)(void*);

static FILE* g_log;
static void L(const char* fmt, ...) {
    if (!g_log) return;
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
}

static HMODULE g_mod;
static fn_domain_get P_domain_get;
static fn_domain_get_assemblies P_domain_get_assemblies;
static fn_assembly_get_image P_assembly_get_image;
static fn_image_get_name P_image_get_name;
static fn_class_from_name P_class_from_name;
static fn_class_get_method_from_name P_class_get_method_from_name;
static fn_runtime_invoke P_runtime_invoke;
static fn_object_unbox P_object_unbox;
static fn_object_get_class P_object_get_class;
static fn_class_get_name P_class_get_name;
static fn_class_get_namespace P_class_get_namespace;
static fn_class_get_type P_class_get_type;
static fn_type_get_object P_type_get_object;
static fn_array_length P_array_length;
static fn_thread_attach P_thread_attach;
static fn_class_get_parent P_class_get_parent;

static void* Resolve(const char* name) {
    void* p = (void*)GetProcAddress(g_mod, name);
    if (!p) L("  !! export missing: %s", name);
    return p;
}

// walk the class hierarchy: IL2CPP's get_method_from_name only looks at the
// class itself on some versions
static const void* FindMethod(void* klass, const char* name, int argc) {
    void* k = klass;
    for (int depth = 0; k && depth < 12; depth++) {
        const void* m = P_class_get_method_from_name(k, name, argc);
        if (m) return m;
        k = P_class_get_parent(k);
    }
    return NULL;
}

static const char* TypeName(void* klass) {
    if (!klass) return "?";
    const char* ns = P_class_get_namespace(klass);
    const char* n = P_class_get_name(klass);
    static char buf[256];
    if (ns && *ns) _snprintf_s(buf, sizeof(buf), _TRUNCATE, "%s.%s", ns, n);
    else _snprintf_s(buf, sizeof(buf), _TRUNCATE, "%s", n);
    return buf;
}

static void LogVec3(const char* label, void* obj) {
    if (!obj) { L("%s: null", label); return; }
    float* raw = (float*)obj;
    void* un = P_object_unbox ? P_object_unbox(obj) : NULL;
    float* val = (float*)un;
    L("%s raw   = %.2f %.2f %.2f", label, raw[0], raw[1], raw[2]);
    if (val) L("%s unbox = %.2f %.2f %.2f", label, val[0], val[1], val[2]);
}

static DWORD WINAPI Probe(LPVOID) {
    g_log = fopen(LOGPATH, "a");
    if (!g_log) return 0;
    L("=== probe2 pid=%lu ===", GetCurrentProcessId());
    g_mod = GetModuleHandleA("UserAssembly.dll");
    L("UserAssembly base=%p", (void*)g_mod);
    if (!g_mod) return 0;

    P_domain_get = (fn_domain_get)Resolve("il2cpp_domain_get");
    P_domain_get_assemblies = (fn_domain_get_assemblies)Resolve("il2cpp_domain_get_assemblies");
    P_assembly_get_image = (fn_assembly_get_image)Resolve("il2cpp_assembly_get_image");
    P_image_get_name = (fn_image_get_name)Resolve("il2cpp_image_get_name");
    P_class_from_name = (fn_class_from_name)Resolve("il2cpp_class_from_name");
    P_class_get_method_from_name = (fn_class_get_method_from_name)Resolve("il2cpp_class_get_method_from_name");
    P_runtime_invoke = (fn_runtime_invoke)Resolve("il2cpp_runtime_invoke");
    P_object_unbox = (fn_object_unbox)Resolve("il2cpp_object_unbox");
    P_object_get_class = (fn_object_get_class)Resolve("il2cpp_object_get_class");
    P_class_get_name = (fn_class_get_name)Resolve("il2cpp_class_get_name");
    P_class_get_namespace = (fn_class_get_namespace)Resolve("il2cpp_class_get_namespace");
    P_class_get_type = (fn_class_get_type)Resolve("il2cpp_class_get_type");
    P_type_get_object = (fn_type_get_object)Resolve("il2cpp_type_get_object");
    P_array_length = (fn_array_length)Resolve("il2cpp_array_length");
    P_thread_attach = (fn_thread_attach)Resolve("il2cpp_thread_attach");
    P_class_get_parent = (fn_class_get_parent)Resolve("il2cpp_class_get_parent");

    if (!P_domain_get || !P_domain_get_assemblies || !P_image_get_name ||
        !P_class_from_name || !P_class_get_method_from_name || !P_runtime_invoke) {
        L("core exports missing"); return 0;
    }

    void* dom = NULL;
    for (int i = 0; i < 600 && !dom; i++) { dom = P_domain_get(); if (!dom) Sleep(100); }
    L("domain=%p", dom);
    if (!dom) return 0;
    if (P_thread_attach) L("attach=%p", P_thread_attach(dom));

    size_t n = 0;
    const void** asms = P_domain_get_assemblies(dom, &n);
    L("assemblies=%zu", n);
    if (!asms) return 0;

    void* unity_img = NULL;
    for (size_t i = 0; i < n; i++) {
        if (!asms[i]) continue;
        void* img = P_assembly_get_image(asms[i]);
        if (!img) continue;
        const char* nm = P_image_get_name(img);
        if (nm) {
            if (i < 200) L("  img[%zu] %s", i, nm);
            if (!unity_img && strstr(nm, "UnityEngine.CoreModule")) unity_img = img;
        }
    }
    L("UnityEngine image = %p", unity_img);

    // ---- Camera ----
    void* cam_cls = unity_img ? P_class_from_name(unity_img, "UnityEngine", "Camera") : NULL;
    L("Camera class = %p", cam_cls);
    if (cam_cls) {
        const void* get_main = FindMethod(cam_cls, "get_main", 0);
        L("Camera.get_main = %p", (void*)get_main);
        if (get_main) {
            void* exc = NULL;
            void* cam = P_runtime_invoke(get_main, NULL, NULL, &exc);
            L("Camera.main = %p exc=%p", cam, exc);
            if (cam) {
                void* camclass = P_object_get_class ? P_object_get_class(cam) : NULL;
                L("camera class = %s", camclass ? TypeName(camclass) : "?");
                const void* get_tr = FindMethod(camclass, "get_transform", 0);
                L("get_transform = %p", (void*)get_tr);
                if (get_tr) {
                    void* tr = P_runtime_invoke(get_tr, cam, NULL, &exc);
                    L("camera.transform = %p exc=%p", tr, exc);
                    if (tr) {
                        void* tcls = P_object_get_class(tr);
                        const void* get_pos = FindMethod(tcls, "get_position", 0);
                        L("get_position = %p", (void*)get_pos);
                        if (get_pos) {
                            void* pos = P_runtime_invoke(get_pos, tr, NULL, &exc);
                            L("position obj=%p exc=%p class=%s", pos, exc,
                              pos && P_object_get_class ? TypeName(P_object_get_class(pos)) : "?");
                            LogVec3("cam.pos", pos);
                        }
                    }
                }
            }
        }
    }

    // ---- which image holds CharacterController? ----
    for (size_t i = 0; i < n; i++) {
        if (!asms[i]) continue;
        void* img = P_assembly_get_image(asms[i]);
        if (!img) continue;
        const char* nm = P_image_get_name(img);
        if (!nm || !strstr(nm, "UnityEngine") || strstr(nm, "UI")) continue;
        void* cc = P_class_from_name(img, "UnityEngine", "CharacterController");
        if (cc) L("CharacterController in %s -> %p", nm, cc);
    }

    L("=== probe2 done ===");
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
