// recon_revive.cpp - dump MonoReviveDialog + invoke restart button onClick
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define LOGPATH "recon_revive.log"

typedef void* (*fn_domain_get)();
typedef const void** (*fn_domain_get_assemblies)(const void*, size_t*);
typedef void* (*fn_assembly_get_image)(const void*);
typedef const char* (*fn_image_get_name)(void*);
typedef void* (*fn_class_from_name)(void*, const char*, const char*);
typedef const char* (*fn_class_get_name)(void*);
typedef void* (*fn_class_get_parent)(void*);
typedef void* (*fn_class_get_methods)(void*, void**);
typedef const char* (*fn_method_get_name)(const void*);
typedef int32_t (*fn_method_get_param_count)(const void*);
typedef void* (*fn_method_get_param)(const void*, uint32_t);
typedef void* (*fn_method_get_return_type)(const void*);
typedef const char* (*fn_type_get_name)(const void*);
typedef void* (*fn_class_get_fields)(void*, void**);
typedef const char* (*fn_field_get_name)(const void*);
typedef void* (*fn_field_get_type)(const void*);
typedef int32_t (*fn_field_get_offset)(const void*);
typedef void* (*fn_type_get_class_or_element_class)(const void*);
typedef void* (*fn_thread_attach)(void*);
typedef void (*fn_runtime_class_init)(void*);
typedef void* (*fn_class_get_method_from_name)(void*, const char*, int);
typedef void* (*fn_runtime_invoke)(const void*, void*, void**, void**);

static FILE* g_log;
static void L(const char* fmt, ...) {
    if (!g_log) return;
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
}
static HMODULE g_mod;
static void *P_domain_get, *P_domain_get_assemblies, *P_assembly_get_image, *P_image_get_name,
    *P_class_from_name, *P_class_get_name, *P_class_get_parent, *P_class_get_methods,
    *P_method_get_name, *P_method_get_param_count, *P_method_get_param, *P_method_get_return_type,
    *P_type_get_name, *P_class_get_fields, *P_field_get_name, *P_field_get_type,
    *P_field_get_offset, *P_type_get_class_or_element_class, *P_thread_attach,
    *P_runtime_class_init, *P_class_get_method_from_name, *P_runtime_invoke;
#define RESOLVE(v, n) do { v = (void*)GetProcAddress(g_mod, n); if (!v) L("  !! missing %s", n); } while (0)

static void DumpMethods(void* k) {
    void* it = NULL; void* m;
    while ((m = ((fn_class_get_methods)P_class_get_methods)(k, &it))) {
        const char* mn = ((fn_method_get_name)P_method_get_name)(m);
        int pc = ((fn_method_get_param_count)P_method_get_param_count)(m);
        void* rt = ((fn_method_get_return_type)P_method_get_return_type)(m);
        const char* rn = rt ? ((fn_type_get_name)P_type_get_name)(rt) : "?";
        char params[400] = "";
        for (int i = 0; i < pc && i < 8; i++) {
            void* pt = ((fn_method_get_param)P_method_get_param)(m, (uint32_t)i);
            const char* pn = pt ? ((fn_type_get_name)P_type_get_name)(pt) : "?";
            int used = (int)strlen(params);
            _snprintf_s(params + used, sizeof(params) - used, _TRUNCATE, "%s%s", i ? ", " : "", pn ? pn : "?");
        }
        L("  M %s(%s) : %s  [ptr=%p]", mn ? mn : "?", params, rn ? rn : "?", m ? *(void**)m : NULL);
    }
}
static void DumpFields(void* k) {
    void* it = NULL; void* f;
    while ((f = ((fn_class_get_fields)P_class_get_fields)(k, &it))) {
        const char* fn = ((fn_field_get_name)P_field_get_name)(f);
        void* ft = ((fn_field_get_type)P_field_get_type)(f);
        const char* tn = ft ? ((fn_type_get_name)P_type_get_name)(ft) : "?";
        int off = ((fn_field_get_offset)P_field_get_offset)(f);
        L("  F %-34s : %-44s off=%d", fn ? fn : "?", tn ? tn : "?", off);
    }
}

static DWORD WINAPI Run(LPVOID) {
    g_log = fopen(LOGPATH, "w");
    if (!g_log) return 0;
    L("=== recon_revive pid=%lu ===", GetCurrentProcessId());
    g_mod = GetModuleHandleA("UserAssembly.dll");
    if (!g_mod) { L("no UserAssembly"); return 0; }
    RESOLVE(P_domain_get, "il2cpp_domain_get");
    RESOLVE(P_domain_get_assemblies, "il2cpp_domain_get_assemblies");
    RESOLVE(P_assembly_get_image, "il2cpp_assembly_get_image");
    RESOLVE(P_image_get_name, "il2cpp_image_get_name");
    RESOLVE(P_class_from_name, "il2cpp_class_from_name");
    RESOLVE(P_class_get_name, "il2cpp_class_get_name");
    RESOLVE(P_class_get_parent, "il2cpp_class_get_parent");
    RESOLVE(P_class_get_methods, "il2cpp_class_get_methods");
    RESOLVE(P_method_get_name, "il2cpp_method_get_name");
    RESOLVE(P_method_get_param_count, "il2cpp_method_get_param_count");
    RESOLVE(P_method_get_param, "il2cpp_method_get_param");
    RESOLVE(P_method_get_return_type, "il2cpp_method_get_return_type");
    RESOLVE(P_type_get_name, "il2cpp_type_get_name");
    RESOLVE(P_class_get_fields, "il2cpp_class_get_fields");
    RESOLVE(P_field_get_name, "il2cpp_field_get_name");
    RESOLVE(P_field_get_type, "il2cpp_field_get_type");
    RESOLVE(P_field_get_offset, "il2cpp_field_get_offset");
    RESOLVE(P_type_get_class_or_element_class, "il2cpp_type_get_class_or_element_class");
    RESOLVE(P_thread_attach, "il2cpp_thread_attach");
    RESOLVE(P_runtime_class_init, "il2cpp_runtime_class_init");
    RESOLVE(P_class_get_method_from_name, "il2cpp_class_get_method_from_name");
    RESOLVE(P_runtime_invoke, "il2cpp_runtime_invoke");

    void* dom = NULL;
    for (int i = 0; i < 600 && !dom; i++) { dom = ((fn_domain_get)P_domain_get)(); if (!dom) Sleep(100); }
    if (!dom) { L("no domain"); return 0; }
    ((fn_thread_attach)P_thread_attach)(dom);

    size_t n = 0;
    const void** asms = ((fn_domain_get_assemblies)P_domain_get_assemblies)(dom, &n);
    void* k = NULL;
    for (size_t a = 0; a < n && !k; a++) {
        void* img = asms[a] ? ((fn_assembly_get_image)P_assembly_get_image)(asms[a]) : NULL;
        if (!img) continue;
        k = ((fn_class_from_name)P_class_from_name)(img, "MoleMole", "MonoReviveDialog");
    }
    if (!k) { L("no MonoReviveDialog"); return 0; }
    if (P_runtime_class_init) ((fn_runtime_class_init)P_runtime_class_init)(k);
    void* par = ((fn_class_get_parent)P_class_get_parent)(k);
    L(">>> MoleMole.MonoReviveDialog parent=%s", par ? ((fn_class_get_name)P_class_get_name)(par) : "?");
    DumpFields(k);
    DumpMethods(k);

    // Find instance via UnityEngine.Object.FindObjectOfType(Type)
    void* objcls = NULL;
    for (size_t a = 0; a < n && !objcls; a++) {
        void* img = asms[a] ? ((fn_assembly_get_image)P_assembly_get_image)(asms[a]) : NULL;
        if (!img) continue;
        objcls = ((fn_class_from_name)P_class_from_name)(img, "UnityEngine", "Object");
    }
    L("UnityEngine.Object=%p", objcls);
    if (objcls) {
        void* m_find = ((fn_class_get_method_from_name)P_class_get_method_from_name)(objcls, "FindObjectOfType", 1);
        L("FindObjectOfType(Type)=%p", m_find);
        if (m_find) {
            // Build System.Type arg: il2cpp_type_get_object(Type*)
            typedef void* (*fn_type_get_object)(const void*);
            fn_type_get_object type_get_obj = (fn_type_get_object)GetProcAddress(g_mod, "il2cpp_type_get_object");
            L("type_get_object=%p", type_get_obj);
            if (type_get_obj) {
                // need Type* for the class — il2cpp_class_get_type
                typedef void* (*fn_class_get_type)(void*);
                fn_class_get_type class_get_type = (fn_class_get_type)GetProcAddress(g_mod, "il2cpp_class_get_type");
                L("class_get_type=%p", class_get_type);
                void* ty = class_get_type ? ((fn_class_get_type)class_get_type)(k) : NULL;
                void* tyobj = ty ? type_get_obj(ty) : NULL;
                L("MonoReviveDialog Type*=%p TypeObj=%p", ty, tyobj);
                if (tyobj) {
                    void* args[1]; args[0] = tyobj; void* exc = NULL;
                    void* inst = ((fn_runtime_invoke)P_runtime_invoke)(m_find, NULL, args, &exc);
                    L("FindObjectOfType -> %p (exc=%p)", inst, exc);
                    if (inst) {
                        L("dialog instance=%p", inst);
                        // get_restartButton() -> UnityEngine.UI.Button
                        void* m_getBtn = ((fn_class_get_method_from_name)P_class_get_method_from_name)(k, "get_restartButton", 0);
                        L("get_restartButton=%p", m_getBtn);
                        if (m_getBtn) {
                            exc = NULL;
                            void* btn = ((fn_runtime_invoke)P_runtime_invoke)(m_getBtn, inst, NULL, &exc);
                            L("restartButton=%p exc=%p", btn, exc);
                            if (btn) {
                                // btn class
                                void* btncls = ((fn_class_get_method_from_name)P_class_get_method_from_name)(objcls, "GetType", 0);
                                // find Button type across images
                                void* bcls = NULL;
                                for (size_t a2 = 0; a2 < n && !bcls; a2++) {
                                    void* img2 = asms[a2] ? ((fn_assembly_get_image)P_assembly_get_image)(asms[a2]) : NULL;
                                    if (!img2) continue;
                                    bcls = ((fn_class_from_name)P_class_from_name)(img2, "UnityEngine.UI", "Button");
                                }
                                L("UnityEngine.UI.Button=%p", bcls);
                                if (bcls) {
                                    void* m_onClick = ((fn_class_get_method_from_name)P_class_get_method_from_name)(bcls, "get_onClick", 0);
                                    L("get_onClick=%p", m_onClick);
                                    if (m_onClick) {
                                        exc = NULL;
                                        void* ev = ((fn_runtime_invoke)P_runtime_invoke)(m_onClick, btn, NULL, &exc);
                                        L("onClick event=%p exc=%p", ev, exc);
                                        if (ev) {
                                            // find event class: return type of get_onClick
                                            void* rt2 = ((fn_method_get_return_type)P_method_get_return_type)(m_onClick);
                                            void* ecls = rt2 ? ((fn_type_get_class_or_element_class)P_type_get_class_or_element_class)(rt2) : NULL;
                                            L("event class=%p (%s)", ecls, ecls ? ((fn_class_get_name)P_class_get_name)(ecls) : "?");
                                            if (ecls) {
                                                void* m_inv = ((fn_class_get_method_from_name)P_class_get_method_from_name)(ecls, "Invoke", 0);
                                                L("Invoke=%p", m_inv);
                                                if (m_inv) { exc = NULL; ((fn_runtime_invoke)P_runtime_invoke)(m_inv, ev, NULL, &exc); L("invoked onClick.Invoke exc=%p", exc); }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    L("=== done ===");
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
