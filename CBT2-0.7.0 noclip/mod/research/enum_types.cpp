// enum_types.cpp - enumerate loaded assemblies and their types through the
// managed reflection API, and log the ones related to movement / networking.
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

static FILE* g_log;
static CRITICAL_SECTION g_cs;
static void L(const char* fmt, ...) {
    EnterCriticalSection(&g_cs);
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
    LeaveCriticalSection(&g_cs);
}
typedef void* (*fn_domain_get)();
typedef const void** (*fn_domain_get_assemblies)(const void*, size_t*);
typedef void* (*fn_assembly_get_image)(const void*);
typedef void* (*fn_class_from_name)(void*, const char*, const char*);
typedef void* (*fn_thread_attach)(void*);
typedef void* (*fn_class_get_method_from_name)(void*, const char*, int);
typedef void* (*fn_runtime_invoke)(void*, void*, void**, void**);
typedef void* (*fn_string_new)(const char*);
typedef int (*fn_array_length)(void*);
typedef const char* (*fn_class_get_name)(void*);
typedef const char* (*fn_class_get_namespace)(void*);
typedef void* (*fn_class_from_system_type)(void*);

static fn_class_from_name g_cfn;
static fn_class_get_method_from_name g_mfn;
static fn_runtime_invoke g_inv;
static fn_string_new g_str;
static fn_array_length g_alen;
static fn_class_get_name g_cname;
static fn_class_get_namespace g_cns;

static void* Cls(void* img, const char* ns, const char* name) {
    void* k = g_cfn(img, ns, name);
    if (!k && ns && ns[0]) k = g_cfn(img, "", name);
    return k;
}

static void DumpStr(const char* tag, void* s) {
    if (!s) { L("%s (null)", tag); return; }
    // il2cpp string: [klass][monitor][length:int32][chars...]
    int len = *(int*)((unsigned char*)s + 16);
    const uint16_t* ch = (const uint16_t*)((unsigned char*)s + 20);
    char buf[512]; int o = 0;
    for (int i = 0; i < len && o < (int)sizeof(buf) - 4; i++) buf[o++] = (ch[i] < 128) ? (char)ch[i] : '?';
    buf[o] = 0;
    L("%s '%s'", tag, buf);
}

static DWORD WINAPI Run(LPVOID) {
    InitializeCriticalSection(&g_cs);
    char path[MAX_PATH];
    DWORD n = GetEnvironmentVariableA("TEMP", path, MAX_PATH);
    if (!n) n = GetTempPathA(MAX_PATH, path);
    strncat(path, "\\opencode\\enum_types.log", MAX_PATH - strlen(path) - 1);
    g_log = fopen(path, "w");
    if (!g_log) return 0;
    L("=== enum_types pid=%lu ===", GetCurrentProcessId());
    HMODULE mod = GetModuleHandleA("UserAssembly.dll");
    if (!mod) return 0;
    fn_domain_get dg = (fn_domain_get)GetProcAddress(mod, "il2cpp_domain_get");
    fn_domain_get_assemblies dga = (fn_domain_get_assemblies)GetProcAddress(mod, "il2cpp_domain_get_assemblies");
    fn_assembly_get_image agi = (fn_assembly_get_image)GetProcAddress(mod, "il2cpp_assembly_get_image");
    g_cfn = (fn_class_from_name)GetProcAddress(mod, "il2cpp_class_from_name");
    fn_thread_attach ta = (fn_thread_attach)GetProcAddress(mod, "il2cpp_thread_attach");
    g_mfn = (fn_class_get_method_from_name)GetProcAddress(mod, "il2cpp_class_get_method_from_name");
    g_inv = (fn_runtime_invoke)GetProcAddress(mod, "il2cpp_runtime_invoke");
    g_str = (fn_string_new)GetProcAddress(mod, "il2cpp_string_new");
    g_alen = (fn_array_length)GetProcAddress(mod, "il2cpp_array_length");
    g_cname = (fn_class_get_name)GetProcAddress(mod, "il2cpp_class_get_name");
    g_cns = (fn_class_get_namespace)GetProcAddress(mod, "il2cpp_class_get_namespace");
    void* dom = NULL;
    for (int i = 0; i < 900 && !dom; i++) { dom = dg(); if (!dom) Sleep(200); }
    if (!dom) return 0;
    ta(dom);
    size_t na = 0; const void** asms = dga(dom, &na);
    void* mscor = NULL;
    for (size_t a = 0; a < na && !mscor; a++) {
        void* im = asms[a] ? agi(asms[a]) : NULL;
        if (im && Cls(im, "System", "String")) mscor = im;
    }
    if (!mscor) { L("no mscorlib image"); return 0; }

    void* appdomain = Cls(mscor, "System", "AppDomain");
    void* assembly = Cls(mscor, "System.Reflection", "Assembly");
    void* typecls = Cls(mscor, "System", "Type");
    L("AppDomain=%p Assembly=%p Type=%p", appdomain, assembly, typecls);
    void* m_current = g_mfn(appdomain, "get_CurrentDomain", 0);
    void* m_getasms = g_mfn(appdomain, "GetAssemblies", 0);
    void* m_gettypes = g_mfn(assembly, "GetTypes", 0);
    void* m_getfull = g_mfn(assembly, "get_FullName", 0);
    void* m_typename = g_mfn(typecls, "get_FullName", 0);
    L("m_current=%p m_getasms=%p m_gettypes=%p m_getfull=%p m_typename=%p",
      m_current, m_getasms, m_gettypes, m_getfull, m_typename);
    if (!m_current || !m_getasms || !m_gettypes || !m_typename) { L("missing reflection methods"); return 0; }

    void* exc = NULL;
    void* domobj = g_inv(m_current, NULL, NULL, &exc);
    L("CurrentDomain=%p exc=%p", domobj, exc);
    exc = NULL;
    void* arr = domobj ? g_inv(m_getasms, domobj, NULL, &exc) : NULL;
    L("assemblies array=%p exc=%p", arr, exc);
    if (!arr) return 0;
    int an = g_alen(arr);
    L("assembly count=%d", an);
    void** vec = (void**)((unsigned char*)arr + 0x20);
    int totalTypes = 0, shown = 0;
    for (int i = 0; i < an; i++) {
        void* asmobj = vec[i];
        exc = NULL;
        void* nm = m_getfull ? g_inv(m_getfull, asmobj, NULL, &exc) : NULL;
        char asn[256] = "?";
        if (nm) {
            int len = *(int*)((unsigned char*)nm + 16);
            const uint16_t* ch = (const uint16_t*)((unsigned char*)nm + 20);
            int o = 0; for (int j = 0; j < len && o < 255; j++) asn[o++] = ch[j] < 128 ? (char)ch[j] : '?';
            asn[o] = 0;
        }
        exc = NULL;
        void* types = g_inv(m_gettypes, asmobj, NULL, &exc);
        if (!types) { L("assembly '%s' GetTypes failed exc=%p", asn, exc); continue; }
        int tn = g_alen(types);
        totalTypes += tn;
        L("assembly '%s' types=%d", asn, tn);
        void** tv = (void**)((unsigned char*)types + 0x20);
        int nullNames = 0, shownThis = 0;
        fn_class_from_system_type cfst = (fn_class_from_system_type)GetProcAddress(mod, "il2cpp_class_from_system_type");
        for (int j = 0; j < tn; j++) {
            void* tobj = tv[j];
            if (!tobj) continue;
            void* k = cfst ? cfst(tobj) : NULL;
            if (!k) { nullNames++; continue; }
            const char* ns = g_cns ? g_cns(k) : "";
            const char* nm = g_cname ? g_cname(k) : "";
            char buf[512];
            snprintf(buf, sizeof(buf), "%s%s%s", ns && ns[0] ? ns : "", (ns && ns[0]) ? "." : "", nm ? nm : "");
            if (strstr(buf, "Move") || strstr(buf, "Sync") || strstr(buf, "Proto") ||
                strstr(buf, "SceneEntities") || strstr(buf, "Network") || strstr(buf, "Socket") ||
                strstr(buf, "Motion")) {
                L("  T %s", buf);
                shown++;
            }
        }
        L("  names ok=%d null=%d", tn - nullNames, nullNames);
    }
    L("=== total types=%d shown=%d ===", totalTypes, shown);
    return 0;
}
BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) { DisableThreadLibraryCalls(inst);
        HANDLE h = CreateThread(NULL, 0, Run, NULL, 0, NULL); if (h) CloseHandle(h); }
    return TRUE;
}
