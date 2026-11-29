// recon_revive3.cpp - find MonoReviveDialog instances and invoke restart button
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define LOGPATH "recon_revive3.log"

typedef void* (*fn_domain_get)();
typedef const void** (*fn_domain_get_assemblies)(const void*, size_t*);
typedef void* (*fn_assembly_get_image)(const void*);
typedef void* (*fn_class_from_name)(void*, const char*, const char*);
typedef const char* (*fn_class_get_name)(void*);
typedef void* (*fn_class_get_methods)(void*, void**);
typedef const char* (*fn_method_get_name)(const void*);
typedef int32_t (*fn_method_get_param_count)(const void*);
typedef void* (*fn_method_get_return_type)(const void*);
typedef const char* (*fn_type_get_name)(const void*);
typedef void* (*fn_class_get_fields)(void*, void**);
typedef const char* (*fn_field_get_name)(const void*);
typedef void* (*fn_field_get_type)(const void*);
typedef void* (*fn_type_get_class_or_element_class)(const void*);
typedef void* (*fn_thread_attach)(void*);
typedef void (*fn_runtime_class_init)(void*);
typedef void* (*fn_class_get_method_from_name)(void*, const char*, int);
typedef void* (*fn_runtime_invoke)(const void*, void*, void**, void**);
typedef void* (*fn_class_get_type)(void*);
typedef void* (*fn_type_get_object)(const void*);
typedef void* (*fn_object_get_class)(void*);
typedef void* (*fn_array_length)(void*);
typedef void* (*fn_array_addr)(void*, uint32_t);
typedef uint32_t (*fn_array_length_u)(void*);

static FILE* g_log;
static void L(const char* fmt, ...) {
    if (!g_log) return;
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
}
static HMODULE g_mod;
static void *P_domain_get, *P_domain_get_assemblies, *P_assembly_get_image, *P_class_from_name,
    *P_class_get_name, *P_class_get_methods, *P_method_get_name, *P_method_get_param_count,
    *P_method_get_return_type, *P_type_get_name, *P_class_get_fields, *P_field_get_name,
    *P_field_get_type, *P_type_get_class_or_element_class, *P_thread_attach,
    *P_runtime_class_init, *P_class_get_method_from_name, *P_runtime_invoke, *P_class_get_type,
    *P_type_get_object, *P_object_get_class, *P_array_length;
#define RESOLVE(v, n) do { v = (void*)GetProcAddress(g_mod, n); if (!v) L("  !! missing %s", n); } while (0)

static void DumpFields(void* k) {
    void* it = NULL; void* f;
    while ((f = ((fn_class_get_fields)P_class_get_fields)(k, &it))) {
        const char* fn = ((fn_field_get_name)P_field_get_name)(f);
        void* ft = ((fn_field_get_type)P_field_get_type)(f);
        const char* tn = ft ? ((fn_type_get_name)P_type_get_name)(ft) : "?";
        L("  F %-34s : %s", fn ? fn : "?", tn ? tn : "?");
    }
}
static void DumpMethods(void* k) {
    void* it = NULL; void* m;
    while ((m = ((fn_class_get_methods)P_class_get_methods)(k, &it))) {
        const char* mn = ((fn_method_get_name)P_method_get_name)(m);
        int pc = ((fn_method_get_param_count)P_method_get_param_count)(m);
        void* rt = ((fn_method_get_return_type)P_method_get_return_type)(m);
        const char* rn = rt ? ((fn_type_get_name)P_type_get_name)(rt) : "?";
        L("  M %s/%d : %s", mn ? mn : "?", pc, rn ? rn : "?");
    }
}
static void CallRestart(void* inst, void* k, const char* label) {
    void* m_getBtn = ((fn_class_get_method_from_name)P_class_get_method_from_name)(k, "get_restartButton", 0);
    if (!m_getBtn) { L("%s: no get_restartButton", label); return; }
    void* exc = NULL;
    void* btn = ((fn_runtime_invoke)P_runtime_invoke)(m_getBtn, inst, NULL, &exc);
    L("%s restartButton=%p exc=%p", label, btn, exc);
    if (!btn) return;
    void* bcls = ((fn_object_get_class)P_object_get_class)(btn);
    L("%s button class=%s", label, bcls ? ((fn_class_get_name)P_class_get_name)(bcls) : "?");
    // invoke onClick directly as a UnityEvent: get_onClick -> Invoke
    void* m_onClick = ((fn_class_get_method_from_name)P_class_get_method_from_name)(bcls, "get_onClick", 0);
    L("%s get_onClick=%p", label, m_onClick);
    if (!m_onClick) return;
    exc = NULL;
    void* ev = ((fn_runtime_invoke)P_runtime_invoke)(m_onClick, btn, NULL, &exc);
    L("%s event=%p exc=%p", label, ev, exc);
    if (!ev) return;
    void* ecls = ((fn_object_get_class)P_object_get_class)(ev);
    L("%s event class=%s", label, ecls ? ((fn_class_get_name)P_class_get_name)(ecls) : "?");
    if (!ecls) return;
    void* m_inv = ((fn_class_get_method_from_name)P_class_get_method_from_name)(ecls, "Invoke", 0);
    L("%s Invoke=%p", label, m_inv);
    if (m_inv) { exc = NULL; ((fn_runtime_invoke)P_runtime_invoke)(m_inv, ev, NULL, &exc); L("%s invoked exc=%p", label, exc); }
}

static DWORD WINAPI Run(LPVOID) {
    g_log = fopen(LOGPATH, "w");
    if (!g_log) return 0;
    L("=== recon_revive3 pid=%lu ===", GetCurrentProcessId());
    g_mod = GetModuleHandleA("UserAssembly.dll");
    if (!g_mod) { L("no UserAssembly"); return 0; }
    RESOLVE(P_domain_get, "il2cpp_domain_get");
    RESOLVE(P_domain_get_assemblies, "il2cpp_domain_get_assemblies");
    RESOLVE(P_assembly_get_image, "il2cpp_assembly_get_image");
    RESOLVE(P_class_from_name, "il2cpp_class_from_name");
    RESOLVE(P_class_get_name, "il2cpp_class_get_name");
    RESOLVE(P_class_get_methods, "il2cpp_class_get_methods");
    RESOLVE(P_method_get_name, "il2cpp_method_get_name");
    RESOLVE(P_method_get_param_count, "il2cpp_method_get_param_count");
    RESOLVE(P_method_get_return_type, "il2cpp_method_get_return_type");
    RESOLVE(P_type_get_name, "il2cpp_type_get_name");
    RESOLVE(P_class_get_fields, "il2cpp_class_get_fields");
    RESOLVE(P_field_get_name, "il2cpp_field_get_name");
    RESOLVE(P_field_get_type, "il2cpp_field_get_type");
    RESOLVE(P_type_get_class_or_element_class, "il2cpp_type_get_class_or_element_class");
    RESOLVE(P_thread_attach, "il2cpp_thread_attach");
    RESOLVE(P_runtime_class_init, "il2cpp_runtime_class_init");
    RESOLVE(P_class_get_method_from_name, "il2cpp_class_get_method_from_name");
    RESOLVE(P_runtime_invoke, "il2cpp_runtime_invoke");
    RESOLVE(P_class_get_type, "il2cpp_class_get_type");
    RESOLVE(P_type_get_object, "il2cpp_type_get_object");
    RESOLVE(P_object_get_class, "il2cpp_object_get_class");
    RESOLVE(P_array_length, "il2cpp_array_length");

    void* dom = NULL;
    for (int i = 0; i < 600 && !dom; i++) { dom = ((fn_domain_get)P_domain_get)(); if (!dom) Sleep(100); }
    if (!dom) { L("no domain"); return 0; }
    ((fn_thread_attach)P_thread_attach)(dom);

    size_t n = 0;
    const void** asms = ((fn_domain_get_assemblies)P_domain_get_assemblies)(dom, &n);
    void* k = NULL, *objcls = NULL, *uipcls = NULL;
    for (size_t a = 0; a < n; a++) {
        void* img = asms[a] ? ((fn_assembly_get_image)P_assembly_get_image)(asms[a]) : NULL;
        if (!img) continue;
        if (!k) k = ((fn_class_from_name)P_class_from_name)(img, "MoleMole", "MonoReviveDialog");
        if (!objcls) objcls = ((fn_class_from_name)P_class_from_name)(img, "UnityEngine", "Object");
        if (!uipcls) uipcls = ((fn_class_from_name)P_class_from_name)(img, "MoleMole", "MonoUIProxy");
    }
    if (!k || !objcls) { L("missing classes k=%p obj=%p", k, objcls); return 0; }
    if (P_runtime_class_init) ((fn_runtime_class_init)P_runtime_class_init)(k);
    if (uipcls) { L(">>> MonoUIProxy"); DumpFields(uipcls); DumpMethods(uipcls); }

    void* ty = ((fn_class_get_type)P_class_get_type)(k);
    void* tyobj = ((fn_type_get_object)P_type_get_object)(ty);
    L("Type*=%p TypeObj=%p", ty, tyobj);
    if (!tyobj) { L("no typeobj"); return 0; }

    const char* finders[] = { "FindObjectsOfType", "FindObjectsOfTypeAll", "FindObjectOfType", NULL };
    for (int fi = 0; finders[fi]; fi++) {
        void* m = ((fn_class_get_method_from_name)P_class_get_method_from_name)(objcls, finders[fi], 1);
        if (!m) continue;
        void* args[1]; args[0] = tyobj; void* exc = NULL;
        void* r = ((fn_runtime_invoke)P_runtime_invoke)(m, NULL, args, &exc);
        L("%s -> %p exc=%p", finders[fi], r, exc);
        if (exc) {
            void* ecls = ((fn_object_get_class)P_object_get_class)(exc);
            L("  exc class=%s", ecls ? ((fn_class_get_name)P_class_get_name)(ecls) : "?");
            void* m_msg = ecls ? ((fn_class_get_method_from_name)P_class_get_method_from_name)(ecls, "get_Message", 0) : NULL;
            L("  get_Message=%p", m_msg);
            if (m_msg) {
                void* e2 = NULL;
                void* msg = ((fn_runtime_invoke)P_runtime_invoke)(m_msg, exc, NULL, &e2);
                if (msg) {
                    // string: length at +0x10, chars at +0x14
                    int32_t slen = *(int32_t*)((char*)msg + 0x10);
                    uint16_t* ch = (uint16_t*)((char*)msg + 0x14);
                    char buf[512]; int j;
                    for (j = 0; j < slen && j < 500; j++) buf[j] = (ch[j] >= 32 && ch[j] < 128) ? (char)ch[j] : '?';
                    buf[j] = 0;
                    L("  message: %s", buf);
                }
            }
        }
        if (!r) continue;
        // array: length at +0x18, data at +0x20
        uint32_t len = *(uint32_t*)((char*)r + 0x18);
        L("%s length=%u", finders[fi], len);
        for (uint32_t i = 0; i < len && i < 8; i++) {
            void* inst = *(void**)((char*)r + 0x20 + i * 8);
            L("  inst[%u]=%p", i, inst);
            if (inst) CallRestart(inst, k, finders[fi]);
        }
        break;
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
