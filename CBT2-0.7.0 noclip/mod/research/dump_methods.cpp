// dump_methods.cpp - write every method of every loaded type as
// "0xADDR|Namespace.Class::Method|argc" so stack traces can be resolved offline.
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

typedef void* (*fn_domain_get)();
typedef const void** (*fn_domain_get_assemblies)(const void*, size_t*);
typedef void* (*fn_assembly_get_image)(const void*);
typedef void* (*fn_class_from_name)(void*, const char*, const char*);
typedef void* (*fn_thread_attach)(void*);
typedef void* (*fn_class_get_method_from_name)(void*, const char*, int);
typedef void* (*fn_runtime_invoke)(void*, void*, void**, void**);
typedef int (*fn_array_length)(void*);
typedef void* (*fn_class_from_system_type)(void*);
typedef const char* (*fn_class_get_name)(void*);
typedef const char* (*fn_class_get_namespace)(void*);
typedef void* (*fn_class_get_methods)(void*, void**);
typedef const char* (*fn_method_get_name)(void*);
typedef uint32_t (*fn_method_get_param_count)(void*);

static fn_class_from_name cfn;
static fn_class_get_method_from_name mfn;
static fn_runtime_invoke inv;
static fn_array_length alen;
static fn_class_from_system_type cfst;
static fn_class_get_name cname;
static fn_class_get_namespace cns;
static fn_class_get_methods gm;
static fn_method_get_name mnamef;
static fn_method_get_param_count mpc;

static DWORD WINAPI Run(LPVOID) {
    char path[MAX_PATH];
    if (!GetEnvironmentVariableA("TEMP", path, MAX_PATH)) GetTempPathA(MAX_PATH, path);
    strncat(path, "\\opencode\\all_methods.txt", MAX_PATH - strlen(path) - 1);
    FILE* out = fopen(path, "w");
    if (!out) return 0;
    HMODULE mod = GetModuleHandleA("UserAssembly.dll");
    if (!mod) return 0;
    fn_domain_get dg = (fn_domain_get)GetProcAddress(mod, "il2cpp_domain_get");
    fn_domain_get_assemblies dga = (fn_domain_get_assemblies)GetProcAddress(mod, "il2cpp_domain_get_assemblies");
    fn_assembly_get_image agi = (fn_assembly_get_image)GetProcAddress(mod, "il2cpp_assembly_get_image");
    cfn = (fn_class_from_name)GetProcAddress(mod, "il2cpp_class_from_name");
    fn_thread_attach ta = (fn_thread_attach)GetProcAddress(mod, "il2cpp_thread_attach");
    mfn = (fn_class_get_method_from_name)GetProcAddress(mod, "il2cpp_class_get_method_from_name");
    inv = (fn_runtime_invoke)GetProcAddress(mod, "il2cpp_runtime_invoke");
    alen = (fn_array_length)GetProcAddress(mod, "il2cpp_array_length");
    cfst = (fn_class_from_system_type)GetProcAddress(mod, "il2cpp_class_from_system_type");
    cname = (fn_class_get_name)GetProcAddress(mod, "il2cpp_class_get_name");
    cns = (fn_class_get_namespace)GetProcAddress(mod, "il2cpp_class_get_namespace");
    gm = (fn_class_get_methods)GetProcAddress(mod, "il2cpp_class_get_methods");
    mnamef = (fn_method_get_name)GetProcAddress(mod, "il2cpp_method_get_name");
    mpc = (fn_method_get_param_count)GetProcAddress(mod, "il2cpp_method_get_param_count");
    if (!dg || !dga || !agi || !cfst || !gm) return 0;
    void* dom = NULL;
    for (int i = 0; i < 900 && !dom; i++) { dom = dg(); if (!dom) Sleep(200); }
    if (!dom) return 0;
    ta(dom);
    size_t na = 0; const void** asms = dga(dom, &na);
    void* mscor = NULL;
    for (size_t a = 0; a < na && !mscor; a++) {
        void* im = asms[a] ? agi(asms[a]) : NULL;
        if (im && cfn(im, "System", "String")) mscor = im;
    }
    if (!mscor) return 0;
    void* appdomain = cfn(mscor, "System", "AppDomain");
    void* assembly = cfn(mscor, "System.Reflection", "Assembly");
    void* m_current = mfn(appdomain, "get_CurrentDomain", 0);
    void* m_getasms = mfn(appdomain, "GetAssemblies", 0);
    void* m_gettypes = mfn(assembly, "GetTypes", 0);
    if (!m_current || !m_getasms || !m_gettypes) return 0;
    void* exc = NULL;
    void* domobj = inv(m_current, NULL, NULL, &exc);
    void* arr = domobj ? inv(m_getasms, domobj, NULL, &exc) : NULL;
    if (!arr) return 0;
    int an = alen(arr);
    void** vec = (void**)((unsigned char*)arr + 0x20);
    for (int i = 0; i < an; i++) {
        exc = NULL;
        void* types = inv(m_gettypes, vec[i], NULL, &exc);
        if (!types) continue;
        int tn = alen(types);
        void** tv = (void**)((unsigned char*)types + 0x20);
        for (int j = 0; j < tn; j++) {
            if (!tv[j]) continue;
            void* k = cfst(tv[j]);
            if (!k) continue;
            const char* ns = cns(k);
            const char* cn = cname(k);
            void* it = NULL;
            for (;;) {
                void* m = gm(k, &it);
                if (!m) break;
                void* fn = *(void**)m;
                if (!fn) continue;
                const char* mn = mnamef(m);
                fprintf(out, "0x%p|%s%s%s::%s|%u\n", fn,
                        ns && ns[0] ? ns : "", (ns && ns[0]) ? "." : "", cn ? cn : "?",
                        mn ? mn : "?", mpc ? mpc(m) : 0);
            }
        }
        fflush(out);
    }
    fclose(out);
    return 0;
}
BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) { DisableThreadLibraryCalls(inst);
        HANDLE h = CreateThread(NULL, 0, Run, NULL, 0, NULL); if (h) CloseHandle(h); }
    return TRUE;
}
