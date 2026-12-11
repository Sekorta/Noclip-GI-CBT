// recon_player.cpp - walk Rewired objects and dump controller-map API + action names
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define LOGPATH "recon_player.log"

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
typedef void* (*fn_type_get_class_or_element_class)(const void*);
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
    *P_type_get_class_or_element_class, *P_class_get_fields, *P_field_get_name, *P_field_get_type,
    *P_field_get_offset, *P_thread_attach, *P_runtime_class_init, *P_class_get_method_from_name,
    *P_runtime_invoke, *P_string_length, *P_string_chars;
#define RESOLVE(v, n) do { v = (void*)GetProcAddress(g_mod, n); if (!v) L("  !! missing %s", n); } while (0)

static void DumpMethods(void* k, const char* tag) {
    if (!k) return;
    L("--- methods %s: %s ---", tag, ((fn_class_get_name)P_class_get_name)(k));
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
        L("  M %s(%s) : %s", mn ? mn : "?", params, rn ? rn : "?");
    }
}
static void DumpFields(void* k, const char* tag) {
    if (!k) return;
    L("=== FIELDS %s: %s ===", tag, ((fn_class_get_name)P_class_get_name)(k));
    void* it = NULL; void* f;
    while ((f = ((fn_class_get_fields)P_class_get_fields)(k, &it))) {
        const char* fn = ((fn_field_get_name)P_field_get_name)(f);
        void* ft = ((fn_field_get_type)P_field_get_type)(f);
        const char* tn = ft ? ((fn_type_get_name)P_type_get_name)(ft) : "?";
        int off = ((fn_field_get_offset)P_field_get_offset)(f);
        L("  F %-34s : %-44s off=%d", fn ? fn : "?", tn ? tn : "?", off);
    }
}
static void* FieldClass(void* k, const char* name, int* offOut) {
    void* it = NULL; void* f;
    while ((f = ((fn_class_get_fields)P_class_get_fields)(k, &it))) {
        const char* fn = ((fn_field_get_name)P_field_get_name)(f);
        if (fn && !strcmp(fn, name)) {
            if (offOut) *offOut = ((fn_field_get_offset)P_field_get_offset)(f);
            void* ft = ((fn_field_get_type)P_field_get_type)(f);
            return ft ? ((fn_type_get_class_or_element_class)P_type_get_class_or_element_class)(ft) : NULL;
        }
    }
    return NULL;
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
    L("=== recon_player pid=%lu ===", GetCurrentProcessId());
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
    RESOLVE(P_type_get_class_or_element_class, "il2cpp_type_get_class_or_element_class");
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

    void* reinput = ((fn_class_from_name)P_class_from_name)(rew, "Rewired", "ReInput");
    void* playercls = ((fn_class_from_name)P_class_from_name)(rew, "Rewired", "Player");
    if (!reinput || !playercls) { L("no ReInput/Player"); return 0; }
    if (P_runtime_class_init) { ((fn_runtime_class_init)P_runtime_class_init)(reinput); ((fn_runtime_class_init)P_runtime_class_init)(playercls); }

    void* exc = NULL;
    void* m_players = ((fn_class_get_method_from_name)P_class_get_method_from_name)(reinput, "get_players", 0);
    void* m_mapping = ((fn_class_get_method_from_name)P_class_get_method_from_name)(reinput, "get_mapping", 0);
    L("get_players=%p get_mapping=%p", m_players, m_mapping);

    // ---- action name table ----
    if (m_mapping) {
        void* mapping = ((fn_runtime_invoke)P_runtime_invoke)(m_mapping, NULL, NULL, &exc);
        void* rt = ((fn_method_get_return_type)P_method_get_return_type)(m_mapping);
        void* mapcls = rt ? ((fn_type_get_class_or_element_class)P_type_get_class_or_element_class)(rt) : NULL;
        L("mapping=%p cls=%p (%s)", mapping, mapcls, mapcls ? ((fn_class_get_name)P_class_get_name)(mapcls) : "?");
        if (mapcls) {
            DumpMethods(mapcls, "MappingHelper");
            void* m_act = ((fn_class_get_method_from_name)P_class_get_method_from_name)(mapcls, "GetAction", 1);
            void* iact = ((fn_class_from_name)P_class_from_name)(rew, "Rewired", "InputAction");
            void* m_name = iact ? ((fn_class_get_method_from_name)P_class_get_method_from_name)(iact, "get_name", 0) : NULL;
            L("GetAction(int)=%p get_name=%p", m_act, m_name);
            if (m_act && m_name) {
                for (int i = 0; i < 220; i++) {
                    void* args[1]; int32_t id = i; args[0] = &id; exc = NULL;
                    void* act = ((fn_runtime_invoke)P_runtime_invoke)(m_act, mapping, args, &exc);
                    if (!act) continue;
                    exc = NULL;
                    void* nm = ((fn_runtime_invoke)P_runtime_invoke)(m_name, act, NULL, &exc);
                    L("action[%d] = %s", i, StrOf(nm));
                }
            }
        }
    }

    // ---- player -> controllers -> maps ----
    if (m_players) {
        void* ph = ((fn_runtime_invoke)P_runtime_invoke)(m_players, NULL, NULL, &exc);
        void* rt = ((fn_method_get_return_type)P_method_get_return_type)(m_players);
        void* phc = rt ? ((fn_type_get_class_or_element_class)P_type_get_class_or_element_class)(rt) : NULL;
        L("players helper=%p cls=%p (%s)", ph, phc, phc ? ((fn_class_get_name)P_class_get_name)(phc) : "?");
        if (phc) DumpMethods(phc, "PlayerHelper");
        void* player = NULL;
        if (phc) {
            const char* tries[] = { "GetPlayer", "get_Item", "GetSystemPlayer", NULL };
            for (int i = 0; tries[i] && !player; i++) {
                void* mm = ((fn_class_get_method_from_name)P_class_get_method_from_name)(phc, tries[i], 1);
                if (!mm) mm = ((fn_class_get_method_from_name)P_class_get_method_from_name)(phc, tries[i], 0);
                if (!mm) continue;
                int pc = ((fn_method_get_param_count)P_method_get_param_count)(mm);
                void* args[1]; int32_t z = 0; args[0] = &z; exc = NULL;
                void* r = ((fn_runtime_invoke)P_runtime_invoke)(mm, ph, pc ? args : NULL, &exc);
                L("player via %s: %p exc=%p", tries[i], r, exc);
                if (r) player = r;
            }
        }
        if (player) {
            void* m_name = ((fn_class_get_method_from_name)P_class_get_method_from_name)(playercls, "get_name", 0);
            if (m_name) { exc = NULL; void* s = ((fn_runtime_invoke)P_runtime_invoke)(m_name, player, NULL, &exc); L("local player name=%s", StrOf(s)); }
            int off = -1;
            void* chcls = FieldClass(playercls, "controllers", &off);
            L("controllers field off=%d cls=%p (%s)", off, chcls, chcls ? ((fn_class_get_name)P_class_get_name)(chcls) : "?");
            if (chcls) {
                DumpFields(chcls, "ControllerHelper");
                DumpMethods(chcls, "ControllerHelper");
                void* ch = (off >= 0) ? *(void**)((char*)player + off) : NULL;
                L("ControllerHelper obj=%p", ch);
                int moff = -1;
                void* mcls = FieldClass(chcls, "maps", &moff);
                L("maps field off=%d cls=%p (%s)", moff, mcls, mcls ? ((fn_class_get_name)P_class_get_name)(mcls) : "?");
                if (mcls) {
                    DumpFields(mcls, "MapHelper");
                    DumpMethods(mcls, "MapHelper");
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
