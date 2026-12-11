// recon_classes.cpp - resolve a fixed list of candidate classes and dump their
// methods (name + param types + fn ptr). Used to locate the outgoing move
// packet builder (SceneEntitiesMovesReq) and the death/hp entry points.
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define LOGPATH "recon_classes.log"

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
typedef int32_t (*fn_field_get_offset)(const void*);

static FILE* g_log;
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
static fn_field_get_offset fof;
static fn_class_from_name cfn;
static void* g_acs;

static const char* kNsp[] = { "MoleMole", "", "MoleMole.Proto", "miHoYo", "System", NULL };

static void DumpClass(void* k, int depth, int maxdepth) {
    if (!k) return;
    L("");
    L("=== CLASS %s.%s ptr=%p depth=%d ===", gns(k), gn(k), k, depth);
    if (iif(k)) { L("  (interface)"); return; }
    if (depth == 0 && gf && fnm && fof) {
        void* it = NULL;
        for (;;) {
            void* f = gf(k, &it);
            if (!f) break;
            L("  F %-40s off=0x%X", fnm(f), (unsigned)fof(f));
        }
    }
    void* it = NULL;
    int n = 0;
    for (;;) {
        void* m = gm(k, &it);
        if (!m) break;
        const char* name = mn(m);
        uint32_t cnt = pc(m);
        char sig[512];
        int off = snprintf(sig, sizeof(sig), "%s(", name ? name : "?");
        for (uint32_t i = 0; i < cnt && off < (int)sizeof(sig) - 80; i++) {
            void* p = pm(m, i);
            const char* pn = p ? tn(p) : "?";
            off += snprintf(sig + off, sizeof(sig) - off, "%s%s", i ? "," : "", pn ? pn : "?");
        }
        snprintf(sig + off, sizeof(sig) - off, ")");
        L("  M %-70s fn=%p", sig, *(void**)m);
        if (++n > 2500) break;
    }
    L("  -- %d methods --", n);
    if (depth + 1 < maxdepth) DumpClass(gpar(k), depth + 1, maxdepth);
}

static void Try(const char* name) {
    for (int i = 0; kNsp[i]; i++) {
        void* k = cfn(g_acs, kNsp[i], name);
        if (k) { L(">>> resolved %s.%s", kNsp[i], name); DumpClass(k, 0, 2); return; }
    }
    L("--- not found: %s", name);
}

static DWORD WINAPI Run(LPVOID) {
    g_log = fopen(LOGPATH, "w");
    if (!g_log) return 0;
    L("=== recon_classes pid=%lu ===", GetCurrentProcessId());
    HMODULE mod = GetModuleHandleA("UserAssembly.dll");
    if (!mod) return 0;
    fn_domain_get dg = (fn_domain_get)GetProcAddress(mod, "il2cpp_domain_get");
    fn_domain_get_assemblies dga = (fn_domain_get_assemblies)GetProcAddress(mod, "il2cpp_domain_get_assemblies");
    fn_assembly_get_image agi = (fn_assembly_get_image)GetProcAddress(mod, "il2cpp_assembly_get_image");
    cfn = (fn_class_from_name)GetProcAddress(mod, "il2cpp_class_from_name");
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
    fof = (fn_field_get_offset)GetProcAddress(mod, "il2cpp_field_get_offset");

    void* dom = NULL;
    for (int i = 0; i < 900 && !dom; i++) { dom = dg(); if (!dom) Sleep(200); }
    if (!dom) { L("no domain"); return 0; }
    ta(dom);
    size_t n = 0;
    const void** asms = dga(dom, &n);
    for (size_t a = 0; a < n && !g_acs; a++) {
        void* img = asms[a] ? agi(asms[a]) : NULL;
        if (!img) continue;
        if (cfn(img, "MoleMole", "GlobalActor")) g_acs = img;
    }
    if (!g_acs) { L("no Assembly-CSharp image"); return 0; }
    L("image=%p", g_acs);

    const char* names[] = {
        "SceneEntitiesMovesReq", "SceneEntitiesMovesRsp", "EntityMoveInfo", "MotionInfo",
        "PlayerModule", "NetworkManager", "NetManager", "PacketManager", "ProtoPacket",
        "PlayerSceneComp", "PlayerAvatarComp", "Avatar", "BaseEntity", "Entity", "BaseActor",
        "Scene", "SceneManager", "BaseComponent", "Component", "PlayerModuleBase",
        "SceneEntitiesMovesReq_MoveInfo", "AvatarDieNotify", "LifeStateChangeNotify",
        "AvatarLifeStateChangeNotify", "PlayerEnterSceneNotify", "EntityForceSyncReq",
        "MotionData", "EntityMotionInfo", "SceneEntityMoveInfo", NULL
    };
    for (int i = 0; names[i]; i++) Try(names[i]);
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
