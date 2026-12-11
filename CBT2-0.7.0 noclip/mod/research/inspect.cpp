// inspect.cpp - read %TEMP%\opencode\classes.txt with lines "Namespace|ClassName"
// and dump every method (with param types) and field (with offsets) of each.
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

static FILE* g_log;
static void L(const char* fmt, ...) {
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
}
typedef void* (*fn_domain_get)();
typedef const void** (*fn_domain_get_assemblies)(const void*, size_t*);
typedef void* (*fn_assembly_get_image)(const void*);
typedef void* (*fn_class_from_name)(void*, const char*, const char*);
typedef void* (*fn_thread_attach)(void*);
typedef void* (*fn_class_get_methods)(void*, void**);
typedef const char* (*fn_method_get_name)(void*);
typedef uint32_t (*fn_method_get_param_count)(void*);
typedef void* (*fn_method_get_param)(void*, uint32_t);
typedef const char* (*fn_type_get_name)(void*);
typedef void* (*fn_class_get_parent)(void*);
typedef const char* (*fn_class_get_name)(void*);
typedef void* (*fn_class_get_fields)(void*, void**);
typedef const char* (*fn_field_get_name)(void*);
typedef void* (*fn_field_get_type)(void*);
typedef int (*fn_field_get_offset)(void*);

static fn_class_get_methods gm; static fn_method_get_name gnm;
static fn_method_get_param_count gpc; static fn_method_get_param gpm;
static fn_type_get_name gtn; static fn_class_get_parent gcp;
static fn_class_get_name gcn; static fn_class_get_fields ggf;
static fn_field_get_name gfn; static fn_field_get_type gft;
static fn_field_get_offset gfo;

static void ListClass(void* k, const char* tag) {
    if (!k) { L("== %s: NULL", tag); return; }
    void* p = gcp(k);
    L("== %s class=%p parent=%s ==", tag, k, p ? gcn(p) : "-");
    int count = 0;
    void* it = NULL;
    for (;;) {
        void* m = gm(k, &it);
        if (!m) break;
        int argc = (int)gpc(m);
        char sig[900]; int o = 0; sig[0] = 0;
        for (int i = 0; i < argc && o < (int)sizeof(sig) - 120; i++) {
            void* t = gpm(m, i);
            const char* tn = t ? gtn(t) : NULL;
            o += snprintf(sig + o, sizeof(sig) - o, "%s%s", i ? "," : "", tn ? tn : "?");
        }
        L("  m %-38s argc=%d (%s) fn=%p", gnm(m) ? gnm(m) : "?", argc, sig, *(void**)m);
        count++;
        if (count > 900) break;
    }
    L("  -- %d methods", count);
    void* fit = NULL;
    int fc = 0;
    for (;;) {
        void* f = ggf ? ggf(k, &fit) : NULL;
        if (!f) break;
        void* t = gft ? gft(f) : NULL;
        L("  f %-38s off=0x%x type=%s", gfn ? gfn(f) : "?", gfo ? gfo(f) : -1, t && gtn ? gtn(t) : "?");
        if (++fc > 400) break;
    }
    L("  -- %d fields", fc);
}

static DWORD WINAPI Run(LPVOID) {
    char path[MAX_PATH];
    if (!GetEnvironmentVariableA("TEMP", path, MAX_PATH)) GetTempPathA(MAX_PATH, path);
    strncat(path, "\\opencode\\inspect.log", MAX_PATH - strlen(path) - 1);
    g_log = fopen(path, "w");
    if (!g_log) return 0;
    char inpath[MAX_PATH];
    if (!GetEnvironmentVariableA("TEMP", inpath, MAX_PATH)) GetTempPathA(MAX_PATH, inpath);
    strncat(inpath, "\\opencode\\classes.txt", MAX_PATH - strlen(inpath) - 1);
    FILE* in = fopen(inpath, "r");
    if (!in) { L("no classes.txt"); return 0; }
    L("=== inspect pid=%lu ===", GetCurrentProcessId());
    HMODULE mod = GetModuleHandleA("UserAssembly.dll");
    if (!mod) return 0;
    fn_domain_get dg = (fn_domain_get)GetProcAddress(mod, "il2cpp_domain_get");
    fn_domain_get_assemblies dga = (fn_domain_get_assemblies)GetProcAddress(mod, "il2cpp_domain_get_assemblies");
    fn_assembly_get_image agi = (fn_assembly_get_image)GetProcAddress(mod, "il2cpp_assembly_get_image");
    fn_class_from_name cfn = (fn_class_from_name)GetProcAddress(mod, "il2cpp_class_from_name");
    fn_thread_attach ta = (fn_thread_attach)GetProcAddress(mod, "il2cpp_thread_attach");
    gm = (fn_class_get_methods)GetProcAddress(mod, "il2cpp_class_get_methods");
    gnm = (fn_method_get_name)GetProcAddress(mod, "il2cpp_method_get_name");
    gpc = (fn_method_get_param_count)GetProcAddress(mod, "il2cpp_method_get_param_count");
    gpm = (fn_method_get_param)GetProcAddress(mod, "il2cpp_method_get_param");
    gtn = (fn_type_get_name)GetProcAddress(mod, "il2cpp_type_get_name");
    gcp = (fn_class_get_parent)GetProcAddress(mod, "il2cpp_class_get_parent");
    gcn = (fn_class_get_name)GetProcAddress(mod, "il2cpp_class_get_name");
    ggf = (fn_class_get_fields)GetProcAddress(mod, "il2cpp_class_get_fields");
    gfn = (fn_field_get_name)GetProcAddress(mod, "il2cpp_field_get_name");
    gft = (fn_field_get_type)GetProcAddress(mod, "il2cpp_field_get_type");
    gfo = (fn_field_get_offset)GetProcAddress(mod, "il2cpp_field_get_offset");
    void* dom = NULL;
    for (int i = 0; i < 900 && !dom; i++) { dom = dg(); if (!dom) Sleep(200); }
    if (!dom) return 0;
    ta(dom);
    size_t na = 0; const void** asms = dga(dom, &na);
    char line[512];
    while (fgets(line, sizeof(line), in)) {
        size_t ln = strlen(line);
        while (ln && (line[ln - 1] == '\n' || line[ln - 1] == '\r')) line[--ln] = 0;
        if (!ln || line[0] == '#') continue;
        char ns[256] = ""; const char* nm = line;
        char* bar = strchr(line, '|');
        if (bar) { *bar = 0; strncpy(ns, line, sizeof(ns) - 1); nm = bar + 1; }
        void* k = NULL;
        for (size_t a = 0; a < na && !k; a++) {
            void* im = asms[a] ? agi(asms[a]) : NULL;
            if (im) k = cfn(im, ns, nm);
        }
        char tag[560];
        snprintf(tag, sizeof(tag), "%s%s%s", ns[0] ? ns : "", ns[0] ? "." : "", nm);
        ListClass(k, tag);
    }
    fclose(in);
    L("=== done ===");
    return 0;
}
BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) { DisableThreadLibraryCalls(inst);
        HANDLE h = CreateThread(NULL, 0, Run, NULL, 0, NULL); if (h) CloseHandle(h); }
    return TRUE;
}
