// recon_rmap.cpp - dump Rewired mapping helper and enumerate action id -> name
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define LOGPATH "recon_rmap.log"

typedef void* (*fn_domain_get)();
typedef const void** (*fn_domain_get_assemblies)(const void*, size_t*);
typedef void* (*fn_assembly_get_image)(const void*);
typedef const char* (*fn_image_get_name)(void*);
typedef void* (*fn_class_from_name)(void*, const char*, const char*);
typedef const char* (*fn_class_get_name)(void*);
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
typedef void* (*fn_thread_attach)(void*);
typedef void (*fn_runtime_class_init)(void*);
typedef void* (*fn_class_get_method_from_name)(void*, const char*, int);
typedef void* (*fn_runtime_invoke)(const void*, void*, void**, void**);
typedef int32_t (*fn_string_length)(void*);
typedef uint16_t* (*fn_string_chars)(void*);

static FILE* g_log;
static void L(const char* fmt, ...) {
    if (!g_log) return;
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
}
static HMODULE g_mod;
static void *P_domain_get, *P_domain_get_assemblies, *P_assembly_get_image, *P_image_get_name,
    *P_class_from_name, *P_class_get_name, *P_class_get_methods, *P_method_get_name,
    *P_method_get_param_count, *P_method_get_param, *P_method_get_return_type, *P_type_get_name,
    *P_class_get_fields, *P_field_get_name, *P_field_get_type, *P_field_get_offset,
    *P_thread_attach, *P_runtime_class_init, *P_class_get_method_from_name, *P_runtime_invoke,
    *P_string_length, *P_string_chars;
#define RESOLVE(v, n) do { v = (void*)GetProcAddress(g_mod, n); if (!v) L("  !! missing %s", n); } while (0)

static void DumpMethods(void* k, const char* tag) {
    if (!k) return;
    L("--- methods %s ---", tag);
    void* it = NULL; void* m;
    while ((m = ((fn_class_get_methods)P_class_get_methods)(k, &it))) {
        const char* mn = ((fn_method_get_name)P_method_get_name)(m);
        int pc = ((fn_method_get_param_count)P_method_get_param_count)(m);
        void* rt = ((fn_method_get_return_type)P_method_get_return_type)(m);
        const char* rn = rt ? ((fn_type_get_name)P_type_get_name)(rt) : "?";
        char params[500] = "";
        for (int i = 0; i < pc && i < 8; i++) {
            void* pt = ((fn_method_get_param)P_method_get_param)(m, (uint32_t)i);
            const char* pn = pt ? ((fn_type_get_name)P_type_get_name)(pt) : "?";
            int used = (int)strlen(params);
            _snprintf_s(params + used, sizeof(params) - used, _TRUNCATE, "%s%s", i ? ", " : "", pn ? pn : "?");
        }
        L("  M %s(%s) : %s", mn ? mn : "?", params, rn ? rn : "?");
    }
}

static char* StrOf(void* s) {
    static char buf[8][256]; static int slot = 0;
    char* out = buf[slot = (slot + 1) & 7];
    out[0] = 0;
    if (!s) return out;
    int len = P_string_length ? ((fn_string_length)P_string_length)(s) : *(int32_t*)((char*)s + 16);
    uint16_t* ch = P_string_chars ? ((fn_string_chars)P_string_chars)(s) : (uint16_t*)((char*)s + 20);
    if (len < 0) len = 0; if (len > 200) len = 200;
    for (int i = 0; i < len; i++) out[i] = (ch[i] < 128 && ch[i] >= 32) ? (char)ch[i] : '?';
    out[len] = 0;
    return out;
}

static DWORD WINAPI Run(LPVOID) {
    g_log = fopen(LOGPATH, "w");
    if (!g_log) return 0;
    L("=== recon_rmap pid=%lu ===", GetCurrentProcessId());
    g_mod = GetModuleHandleA("UserAssembly.dll");
    if (!g_mod) return 0;
    RESOLVE(P_domain_get, "il2cpp_domain_get");
    RESOLVE(P_domain_get_assemblies, "il2cpp_domain_get_assemblies");
    RESOLVE(P_assembly_get_image, "il2cpp_assembly_get_image");
    RESOLVE(P_image_get_name, "il2cpp_image_get_name");
    RESOLVE(P_class_from_name, "il2cpp_class_from_name");
    RESOLVE(P_class_get_name, "il2cpp_class_get_name");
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
    RESOLVE(P_thread_attach, "il2cpp_thread_attach");
    RESOLVE(P_runtime_class_init, "il2cpp_runtime_class_init");
    RESOLVE(P_class_get_method_from_name, "il2cpp_class_get_method_from_name");
    RESOLVE(P_runtime_invoke, "il2cpp_runtime_invoke");
    RESOLVE(P_string_length, "il2cpp_string_length");
    RESOLVE(P_string_chars, "il2cpp_string_chars");

    void* dom = NULL;
    for (int i = 0; i < 600 && !dom; i++) { dom = ((fn_domain_get)P_domain_get)(); if (!dom) Sleep(100); }
    if (!dom) { L("no domain"); return 0; }
    ((fn_thread_attach)P_thread_attach)(dom);

    size_t n = 0;
    const void** asms = ((fn_domain_get_assemblies)P_domain_get_assemblies)(dom, &n);
    void* rew = NULL;
    for (size_t a = 0; a < n; a++) {
        void* img = asms[a] ? ((fn_assembly_get_image)P_assembly_get_image)(asms[a]) : NULL;
        if (!img) continue;
        const char* inm = ((fn_image_get_name)P_image_get_name)(img);
        if (inm && !strcmp(inm, "Rewired_Core.dll")) rew = img;
    }
    if (!rew) { L("no Rewired_Core"); return 0; }

    const char* names[] = { "ReInput.MappingHelper", "ReInput.PlayerHelper", "InputAction",
                            "InputActionCategory", "ActionElementMap", "InputMapCategory",
                            "InputBehavior", "ControllerMap", NULL };
    for (int i = 0; names[i]; i++) {
        void* k = ((fn_class_from_name)P_class_from_name)(rew, "Rewired", names[i]);
        if (k) {
            L(">>> %s : %s", names[i], ((fn_class_get_name)P_class_get_name)(k));
            if (P_runtime_class_init) ((fn_runtime_class_init)P_runtime_class_init)(k);
            DumpMethods(k, names[i]);
        } else L("--- (not found) Rewired.%s", names[i]);
    }

    // build action table
    void* reinput = ((fn_class_from_name)P_class_from_name)(rew, "Rewired", "ReInput");
    void* iact = ((fn_class_from_name)P_class_from_name)(rew, "Rewired", "InputAction");
    if (reinput && iact) {
        if (P_runtime_class_init) ((fn_runtime_class_init)P_runtime_class_init)(iact);
        void* m_map = ((fn_class_get_method_from_name)P_class_get_method_from_name)(reinput, "get_mapping", 0);
        void* m_getact = ((fn_class_get_method_from_name)P_class_get_method_from_name)(
            ((fn_class_from_name)P_class_from_name)(rew, "Rewired", "ReInput.MappingHelper"), "GetAction", 1);
        void* m_name = ((fn_class_get_method_from_name)P_class_get_method_from_name)(iact, "get_name", 0);
        void* m_id = ((fn_class_get_method_from_name)P_class_get_method_from_name)(iact, "get_id", 0);
        L("methods: get_mapping=%p GetAction(int)=%p get_name=%p get_id=%p", m_map, m_getact, m_name, m_id);
        if (m_map && m_getact && m_name) {
            void* exc = NULL;
            void* mapping = ((fn_runtime_invoke)P_runtime_invoke)(m_map, NULL, NULL, &exc);
            L("mapping=%p exc=%p", mapping, exc);
            for (int i = 0; i < 260; i++) {
                void* args[1]; int32_t id = i; args[0] = &id;
                exc = NULL;
                void* act = ((fn_runtime_invoke)P_runtime_invoke)(m_getact, mapping, args, &exc);
                if (!act) { if (i < 5) L("action[%d] = <null> exc=%p", i, exc); continue; }
                void* rn = ((fn_runtime_invoke)P_runtime_invoke)(m_name, act, NULL, &exc);
                L("action[%d] = %s", i, StrOf(rn));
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
