// crawl_types.cpp - walk the il2cpp type graph starting from the few classes we
// can resolve by name (GlobalActor / BaseActor / BaseComponent) and reach every
// type that is referenced through fields, method parameters or return types.
// For each discovered class we log its name, and we log any method whose name
// matches a keyword list (ChangeHp, Die, Abyss, SendMove, ...).
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define LOGPATH   "crawl_types.log"
#define CLASSLIST "crawl_classes.txt"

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
typedef unsigned char (*fn_class_is_interface)(void*);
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
static fn_class_is_interface iif;
static fn_class_get_name gn;
static fn_class_get_namespace gns;
static fn_class_get_fields gf;
static fn_field_get_name fnm;
static fn_field_get_type fty;
static fn_type_get_class_or_element_class tcls;
static fn_method_get_return_type mrt;
static fn_class_get_nested_types gnt;
static fn_class_get_image gimg;

#define MAXC 12000
static void* g_cls[MAXC];
static int g_ncls = 0;
static int g_head = 0;

static int push(void* k) {
    if (!k) return 0;
    for (int i = 0; i < g_ncls; i++) if (g_cls[i] == k) return 0;
    if (g_ncls >= MAXC) return 0;
    g_cls[g_ncls++] = k;
    return 1;
}

static const char* kKey[] = {
    "ChangeHp", "ChangeHP", "Die", "Death", "Abyss", "SendMove", "MoveReq",
    "SendScene", "SendPacket", "SendMsg", "SendMsgReq", "Revive", "Reborn",
    "LifeState", "Kill", "Damage", "Fall", "LimitRegion", "CheckPosition",
    "ForceSync", "SyncPosition", "SetPosition", "SendAbility", "InvokeAbility",
    "SendMoveInfo", "MoveInfo", "OnMove", "TickMove", NULL
};

static int isWordChar(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }

// whole-word-ish match
static int nameHit(const char* s) {
    if (!s) return 0;
    for (int i = 0; kKey[i]; i++) {
        const char* p = strstr(s, kKey[i]);
        if (p) {
            char before = (p == s) ? 0 : p[-1];
            char after = p[strlen(kKey[i])];
            if (!isWordChar(before) && !isWordChar(after)) return 1;
        }
    }
    return 0;
}

static void DumpOne(void* k) {
    const char* cn = gn(k);
    const char* ns = gns(k);
    if (!cn || !ns) return;
    // skip foreign assemblies to keep the crawl focused
    if (!strcmp(ns, "System") || !strcmp(ns, "UnityEngine") || !strcmp(ns, "UnityEngine.UI"))
        return;
    if (!strncmp(ns, "System.", 7) || !strncmp(ns, "UnityEngine.", 12)) return;

    fprintf(g_classes, "%s.%s\n", ns, cn);
    int iface = iif ? iif(k) : 0;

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
    if (iface) return;

    it = NULL;
    int count = 0;
    for (;;) {
        if (++count > 3000) break;
        void* m = gm(k, &it);
        if (!m) break;
        const char* name = mn(m);
        uint32_t n = pc(m);
        // push param/return types
        for (uint32_t i = 0; i < n && i < 24; i++) {
            void* pt = pm(m, i);
            void* c = pt ? tcls(pt) : NULL;
            if (c) push(c);
        }
        void* rt = mrt(m);
        if (rt) { void* c = tcls(rt); if (c) push(c); }

        if (nameHit(name)) {
            char sig[600];
            int off = snprintf(sig, sizeof(sig), "%s(", name);
            for (uint32_t i = 0; i < n && off < (int)sizeof(sig) - 80; i++) {
                void* pt = pm(m, i);
                const char* pn = pt ? tn(pt) : "?";
                off += snprintf(sig + off, sizeof(sig) - off, "%s%s", i ? "," : "", pn ? pn : "?");
            }
            snprintf(sig + off, sizeof(sig) - off, ")");
            L("HIT %s.%s :: %s fn=%p", ns, cn, sig, *(void**)m);
        }
    }
}

static DWORD WINAPI Run(LPVOID) {
    g_log = fopen(LOGPATH, "w");
    g_classes = fopen(CLASSLIST, "w");
    if (!g_log || !g_classes) return 0;
    L("=== crawl_types pid=%lu ===", GetCurrentProcessId());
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
    iif = (fn_class_is_interface)GetProcAddress(mod, "il2cpp_class_is_interface");
    gn = (fn_class_get_name)GetProcAddress(mod, "il2cpp_class_get_name");
    gns = (fn_class_get_namespace)GetProcAddress(mod, "il2cpp_class_get_namespace");
    gf = (fn_class_get_fields)GetProcAddress(mod, "il2cpp_class_get_fields");
    fnm = (fn_field_get_name)GetProcAddress(mod, "il2cpp_field_get_name");
    fty = (fn_field_get_type)GetProcAddress(mod, "il2cpp_field_get_type");
    tcls = (fn_type_get_class_or_element_class)GetProcAddress(mod, "il2cpp_type_get_class_or_element_class");
    mrt = (fn_method_get_return_type)GetProcAddress(mod, "il2cpp_method_get_return_type");
    gnt = (fn_class_get_nested_types)GetProcAddress(mod, "il2cpp_class_get_nested_types");
    gimg = (fn_class_get_image)GetProcAddress(mod, "il2cpp_class_get_image");
    if (!gm || !gf || !tcls || !mrt) { L("missing api"); return 0; }

    void* dom = NULL;
    for (int i = 0; i < 900 && !dom; i++) { dom = dg(); if (!dom) Sleep(200); }
    if (!dom) { L("no domain"); return 0; }
    ta(dom);
    size_t n = 0;
    const void** asms = dga(dom, &n);
    void* img = NULL;
    for (size_t a = 0; a < n && !img; a++) {
        void* im = asms[a] ? agi(asms[a]) : NULL;
        if (!im) continue;
        if (cfn(im, "MoleMole", "GlobalActor")) img = im;
    }
    if (!img) { L("no image"); return 0; }

    const char* roots[] = { "GlobalActor", "BaseActor", "BaseComponent", NULL };
    for (int i = 0; roots[i]; i++) {
        void* k = cfn(img, "MoleMole", roots[i]);
        if (k) { L("root %s = %p", roots[i], k); push(k); push(gpar(k)); }
    }

    int processed = 0;
    while (g_head < g_ncls) {
        void* k = g_cls[g_head++];
        __try {
            DumpOne(k);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            L("!! exception while dumping %p", k);
        }
        processed++;
        if ((processed & 255) == 0) {
            L("progress: processed=%d queued=%d", processed, g_ncls);
        }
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
