// crawl3.cpp - resolve every class name we can from the wordlist, then crawl the
// whole type graph from all of them and log readable methods of Assembly-CSharp
// classes. This maximises coverage of MoleMole types without the image API.
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>

#define LOGPATH   "crawl3.log"
#define CLASSLIST "crawl3_classes.txt"
#define WORDLIST  "metatok.txt"

typedef void* (*fn_domain_get)();
typedef const void** (*fn_domain_get_assemblies)(const void*, size_t*);
typedef void* (*fn_assembly_get_image)(const void*);
typedef void* (*fn_class_from_name)(void*, const char*, const char*);
typedef void* (*fn_thread_attach)(void*);
typedef void* (*fn_class_get_parent)(void*);
typedef void* (*fn_class_get_methods)(void*, void**);
typedef const char* (*fn_method_get_name)(void*);
typedef uint32_t (*fn_method_get_param_count)(void*);
typedef void* (*fn_method_get_param)(void*, uint32_t);
typedef const char* (*fn_type_get_name)(void*);
typedef const char* (*fn_class_get_name)(void*);
typedef const char* (*fn_class_get_namespace)(void*);
typedef void* (*fn_class_get_fields)(void*, void**);
typedef const char* (*fn_field_get_name)(const void*);
typedef void* (*fn_field_get_type)(const void*);
typedef void* (*fn_type_get_class_or_element_class)(const void*);
typedef void* (*fn_method_get_return_type)(const void*);
typedef void* (*fn_class_get_nested_types)(void*, void**);
typedef void* (*fn_class_get_image)(const void*);

static FILE* g_log;
static FILE* g_classes;
static void L(const char* fmt, ...) {
    if (!g_log) return;
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
}

static fn_class_get_methods gm;
static fn_method_get_name mn;
static fn_method_get_param_count pc;
static fn_method_get_param pm;
static fn_type_get_name tn;
static fn_class_get_parent gpar;
static fn_class_get_name gn;
static fn_class_get_namespace gns;
static fn_class_get_fields gf;
static fn_field_get_type fty;
static fn_type_get_class_or_element_class tcls;
static fn_method_get_return_type mrt;
static fn_class_get_nested_types gnt;
static fn_class_get_image gimg;
static void* g_img;

#define MAXC 200000
#define TBL  524288
static void* g_cls[MAXC];
static int g_ncls = 0;
static int g_head = 0;
static uintptr_t g_tbl[TBL];

static int push(void* k) {
    if (!k) return 0;
    uintptr_t v = (uintptr_t)k;
    uintptr_t h = (v >> 4) * 0x9E3779B97F4A7C15ULL;
    uintptr_t i = h & (TBL - 1);
    for (int probe = 0; probe < 128; probe++) {
        uintptr_t cur = g_tbl[i];
        if (cur == 0) {
            if (g_ncls >= MAXC) return 0;
            g_tbl[i] = v;
            g_cls[g_ncls++] = k;
            return 1;
        }
        if (cur == v) return 0;
        i = (i + 1) & (TBL - 1);
    }
    return 0;
}

static int hasLower(const char* s) {
    if (!s) return 0;
    for (; *s; s++) if (*s >= 'a' && *s <= 'z') return 1;
    return 0;
}

static void DumpOne(void* k) {
    void* it = NULL;
    for (;;) {
        void* f = gf(k, &it);
        if (!f) break;
        void* ft = fty(f);
        void* fc = ft ? tcls(ft) : NULL;
        if (fc) push(fc);
    }
    void* nit = NULL;
    for (;;) {
        void* nt = gnt(k, &nit);
        if (!nt) break;
        push(nt);
    }

    const char* cn = gn(k);
    const char* ns = gns(k);
    if (!cn || !ns) return;
    int mine = (gimg(k) == g_img);

    it = NULL;
    int count = 0;
    for (;;) {
        if (++count > 5000) break;
        void* m = gm(k, &it);
        if (!m) break;
        const char* name = mn(m);
        uint32_t n = pc(m);
        for (uint32_t i = 0; i < n && i < 24; i++) {
            void* pt = pm(m, i);
            void* c = pt ? tcls(pt) : NULL;
            if (c) push(c);
        }
        void* rt = mrt(m);
        if (rt) { void* c = tcls(rt); if (c) push(c); }
        if (mine && hasLower(name)) {
            char sig[700];
            int off = snprintf(sig, sizeof(sig), "%s(", name);
            for (uint32_t i = 0; i < n && off < (int)sizeof(sig) - 80; i++) {
                void* pt = pm(m, i);
                const char* pn = pt ? tn(pt) : "?";
                off += snprintf(sig + off, sizeof(sig) - off, "%s%s", i ? "," : "", pn ? pn : "?");
            }
            snprintf(sig + off, sizeof(sig) - off, ")");
            L("M %s.%s :: %s fn=%p", ns, cn, sig, *(void**)m);
        }
    }
    if (mine) fprintf(g_classes, "%s.%s\n", ns, cn);
}

static DWORD WINAPI Run(LPVOID) {
    g_log = fopen(LOGPATH, "w");
    g_classes = fopen(CLASSLIST, "w");
    if (!g_log || !g_classes) return 0;
    L("=== crawl3 pid=%lu ===", GetCurrentProcessId());
    HMODULE mod = GetModuleHandleA("UserAssembly.dll");
    if (!mod) return 0;
    fn_domain_get dg = (fn_domain_get)GetProcAddress(mod, "il2cpp_domain_get");
    fn_domain_get_assemblies dga = (fn_domain_get_assemblies)GetProcAddress(mod, "il2cpp_domain_get_assemblies");
    fn_assembly_get_image agi = (fn_assembly_get_image)GetProcAddress(mod, "il2cpp_assembly_get_image");
    fn_class_from_name cfn = (fn_class_from_name)GetProcAddress(mod, "il2cpp_class_from_name");
    fn_thread_attach ta = (fn_thread_attach)GetProcAddress(mod, "il2cpp_thread_attach");
    gm = (fn_class_get_methods)GetProcAddress(mod, "il2cpp_class_get_methods");
    mn = (fn_method_get_name)GetProcAddress(mod, "il2cpp_method_get_name");
    pc = (fn_method_get_param_count)GetProcAddress(mod, "il2cpp_method_get_param_count");
    pm = (fn_method_get_param)GetProcAddress(mod, "il2cpp_method_get_param");
    tn = (fn_type_get_name)GetProcAddress(mod, "il2cpp_type_get_name");
    gpar = (fn_class_get_parent)GetProcAddress(mod, "il2cpp_class_get_parent");
    gn = (fn_class_get_name)GetProcAddress(mod, "il2cpp_class_get_name");
    gns = (fn_class_get_namespace)GetProcAddress(mod, "il2cpp_class_get_namespace");
    gf = (fn_class_get_fields)GetProcAddress(mod, "il2cpp_class_get_fields");
    fty = (fn_field_get_type)GetProcAddress(mod, "il2cpp_field_get_type");
    tcls = (fn_type_get_class_or_element_class)GetProcAddress(mod, "il2cpp_type_get_class_or_element_class");
    mrt = (fn_method_get_return_type)GetProcAddress(mod, "il2cpp_method_get_return_type");
    gnt = (fn_class_get_nested_types)GetProcAddress(mod, "il2cpp_class_get_nested_types");
    gimg = (fn_class_get_image)GetProcAddress(mod, "il2cpp_class_get_image");
    if (!gm || !gf || !tcls || !mrt || !gimg) { L("missing api"); return 0; }

    void* dom = NULL;
    for (int i = 0; i < 900 && !dom; i++) { dom = dg(); if (!dom) Sleep(200); }
    if (!dom) { L("no domain"); return 0; }
    ta(dom);
    size_t n = 0;
    const void** asms = dga(dom, &n);
    for (size_t a = 0; a < n && !g_img; a++) {
        void* im = asms[a] ? agi(asms[a]) : NULL;
        if (!im) continue;
        if (cfn(im, "MoleMole", "GlobalActor")) g_img = im;
    }
    if (!g_img) { L("no image"); return 0; }

    const char* nsps[] = { "MoleMole", "", "UnityEngine", "MoleMole.Config", "miHoYo", NULL };
    const char* roots[] = { "GlobalActor", "BaseActor", "BaseComponent", "MonoReviveDialog",
                            "MonoInLevelLimitRegion", "MonoCollisionHelper", "LuaLimitRegionTask", NULL };
    for (int i = 0; roots[i]; i++) {
        for (int j = 0; nsps[j]; j++) {
            void* k = cfn(g_img, nsps[j], roots[i]);
            if (k) { L("root %s.%s = %p", nsps[j], roots[i], k); push(k); push(gpar(k)); break; }
        }
    }

    FILE* wf = fopen(WORDLIST, "rb");
    char line[512];
    int tried = 0, found = 0;
    if (wf) {
        while (fgets(line, sizeof(line), wf)) {
            size_t len = strlen(line);
            while (len && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = 0;
            if (len < 3 || len > 120) continue;
            for (int j = 0; nsps[j]; j++) {
                tried++;
                void* k = cfn(g_img, nsps[j], line);
                if (k) { push(k); push(gpar(k)); found++; break; }
            }
        }
        fclose(wf);
    }
    L("wordlist tried=%d found=%d queued=%d", tried, found, g_ncls);

    int processed = 0;
    while (g_head < g_ncls) {
        void* k = g_cls[g_head++];
        __try { DumpOne(k); }
        __except (EXCEPTION_EXECUTE_HANDLER) { L("!! exception at %p", k); }
        processed++;
        if ((processed & 1023) == 0) L("progress processed=%d queued=%d", processed, g_ncls);
        if (g_ncls > MAXC - 16) break;
    }
    L("=== done: processed=%d total=%d ===", processed, g_ncls);
    fclose(g_classes);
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
