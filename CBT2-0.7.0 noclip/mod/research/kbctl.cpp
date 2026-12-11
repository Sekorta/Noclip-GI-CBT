// kbctl.cpp - enable/disable Rewired keyboard for Player0. Reads want from kb_want.txt ("0"/"1").
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define LOGPATH "kbctl.log"
#define WANTPATH "kb_want.txt"

typedef void* (*fn_domain_get)();
typedef const void** (*fn_domain_get_assemblies)(const void*, size_t*);
typedef void* (*fn_assembly_get_image)(const void*);
typedef const char* (*fn_image_get_name)(void*);
typedef void* (*fn_class_from_name)(void*, const char*, const char*);
typedef void* (*fn_class_get_fields)(void*, void**);
typedef const char* (*fn_field_get_name)(const void*);
typedef void* (*fn_field_get_type)(const void*);
typedef int32_t (*fn_field_get_offset)(const void*);
typedef void* (*fn_type_get_class_or_element_class)(const void*);
typedef void* (*fn_thread_attach)(void*);
typedef void* (*fn_class_get_method_from_name)(void*, const char*, int);
typedef void* (*fn_runtime_invoke)(const void*, void*, void**, void**);
typedef void* (*fn_method_get_return_type)(const void*);
typedef const char* (*fn_class_get_name)(void*);

static FILE* g_log;
static void L(const char* fmt, ...) {
    if (!g_log) return;
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
}
static HMODULE g_mod;
static void *P_domain_get, *P_domain_get_assemblies, *P_assembly_get_image, *P_image_get_name,
    *P_class_from_name, *P_class_get_fields, *P_field_get_name, *P_field_get_type,
    *P_field_get_offset, *P_type_get_class_or_element_class, *P_thread_attach,
    *P_class_get_method_from_name, *P_runtime_invoke, *P_method_get_return_type, *P_class_get_name;
#define RESOLVE(v, n) do { v = (void*)GetProcAddress(g_mod, n); if (!v) L("  !! missing %s", n); } while (0)

static DWORD WINAPI Run(LPVOID) {
    g_log = fopen(LOGPATH, "w");
    if (!g_log) return 0;
    int want = 1;
    FILE* wf = fopen(WANTPATH, "r");
    if (wf) { int c = fgetc(wf); want = (c == '0') ? 0 : 1; fclose(wf); }
    L("=== kbctl pid=%lu want=%d ===", GetCurrentProcessId(), want);

    g_mod = GetModuleHandleA("UserAssembly.dll");
    if (!g_mod) { L("no UserAssembly"); return 0; }
    RESOLVE(P_domain_get, "il2cpp_domain_get");
    RESOLVE(P_domain_get_assemblies, "il2cpp_domain_get_assemblies");
    RESOLVE(P_assembly_get_image, "il2cpp_assembly_get_image");
    RESOLVE(P_image_get_name, "il2cpp_image_get_name");
    RESOLVE(P_class_from_name, "il2cpp_class_from_name");
    RESOLVE(P_class_get_fields, "il2cpp_class_get_fields");
    RESOLVE(P_field_get_name, "il2cpp_field_get_name");
    RESOLVE(P_field_get_type, "il2cpp_field_get_type");
    RESOLVE(P_field_get_offset, "il2cpp_field_get_offset");
    RESOLVE(P_type_get_class_or_element_class, "il2cpp_type_get_class_or_element_class");
    RESOLVE(P_thread_attach, "il2cpp_thread_attach");
    RESOLVE(P_class_get_method_from_name, "il2cpp_class_get_method_from_name");
    RESOLVE(P_runtime_invoke, "il2cpp_runtime_invoke");
    RESOLVE(P_method_get_return_type, "il2cpp_method_get_return_type");
    RESOLVE(P_class_get_name, "il2cpp_class_get_name");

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

    void* exc = NULL;
    void* m_players = ((fn_class_get_method_from_name)P_class_get_method_from_name)(reinput, "get_players", 0);
    void* ph = m_players ? ((fn_runtime_invoke)P_runtime_invoke)(m_players, NULL, NULL, &exc) : NULL;
    void* rt = m_players ? ((fn_method_get_return_type)P_method_get_return_type)(m_players) : NULL;
    void* phc = rt ? ((fn_type_get_class_or_element_class)P_type_get_class_or_element_class)(rt) : NULL;
    L("players=%p phc=%p", ph, phc);
    if (!ph || !phc) return 0;
    void* m_getplayer = ((fn_class_get_method_from_name)P_class_get_method_from_name)(phc, "GetPlayer", 1);
    void* args[1]; int32_t z = 0; args[0] = &z; exc = NULL;
    void* player = m_getplayer ? ((fn_runtime_invoke)P_runtime_invoke)(m_getplayer, ph, args, &exc) : NULL;
    L("player=%p exc=%p", player, exc);
    if (!player) return 0;

    // controllers field offset on Player
    int coff = -1; void* chcls = NULL;
    void* it = NULL; void* f;
    while ((f = ((fn_class_get_fields)P_class_get_fields)(playercls, &it))) {
        const char* fn = ((fn_field_get_name)P_field_get_name)(f);
        if (fn && !strcmp(fn, "controllers")) {
            coff = ((fn_field_get_offset)P_field_get_offset)(f);
            void* ft = ((fn_field_get_type)P_field_get_type)(f);
            chcls = ft ? ((fn_type_get_class_or_element_class)P_type_get_class_or_element_class)(ft) : NULL;
            break;
        }
    }
    L("controllers off=%d cls=%p (%s)", coff, chcls, chcls ? ((fn_class_get_name)P_class_get_name)(chcls) : "?");
    if (coff < 0 || !chcls) return 0;
    void* ch = *(void**)((char*)player + coff);
    L("controllerhelper=%p", ch);

    void* m_set = ((fn_class_get_method_from_name)P_class_get_method_from_name)(chcls, "set_hasKeyboard", 1);
    void* m_get = ((fn_class_get_method_from_name)P_class_get_method_from_name)(chcls, "get_hasKeyboard", 0);
    L("set_hasKeyboard=%p get_hasKeyboard=%p", m_set, m_get);
    if (m_set && ch) {
        void* a[1]; int32_t b = want; a[0] = &b; exc = NULL;
        ((fn_runtime_invoke)P_runtime_invoke)(m_set, ch, a, &exc);
        L("called set_hasKeyboard(%d) exc=%p", want, exc);
    }
    if (m_get && ch) {
        exc = NULL;
        void* r = ((fn_runtime_invoke)P_runtime_invoke)(m_get, ch, NULL, &exc);
        L("hasKeyboard now = %d (exc=%p)", r ? *(int32_t*)r : -1, exc);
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
