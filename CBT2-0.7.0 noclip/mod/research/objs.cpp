// objs.cpp - scan the process heap for live IL2CPP objects of two classes
// (EntityCommonMoveData and EGBPMHGECCB) and dump their interesting fields.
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
static int Readable(const void* p, size_t n) {
    if (!p || (uintptr_t)p < 0x10000) return 0;
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery(p, &mbi, sizeof(mbi))) return 0;
    if (mbi.State != MEM_COMMIT) return 0;
    if (mbi.Protect & PAGE_NOACCESS || mbi.Protect & PAGE_GUARD) return 0;
    return (uintptr_t)p + n <= (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
}
static void ScanClass(const char* tag, void* klass,
                      void (*dump)(const char*, void*, int), int maxHits) {
    if (!klass) { L("== %s: null class", tag); return; }
    L("== %s class=%p", tag, klass);
    SYSTEM_INFO si; GetSystemInfo(&si);
    uintptr_t addr = (uintptr_t)si.lpMinimumApplicationAddress;
    uintptr_t maxAddr = (uintptr_t)si.lpMaximumApplicationAddress;
    int hits = 0;
    while (addr < maxAddr && hits < maxHits) {
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery((LPCVOID)addr, &mbi, sizeof(mbi))) break;
        uintptr_t rstart = (uintptr_t)mbi.BaseAddress;
        uintptr_t rend = rstart + mbi.RegionSize;
        if (mbi.State == MEM_COMMIT && mbi.Type != MEM_IMAGE &&
            !(mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD | PAGE_EXECUTE_READ | PAGE_EXECUTE))) {
            uintptr_t p = (rstart + 7) & ~(uintptr_t)7;
            __try {
                for (; p + 8 <= rend && hits < maxHits; p += 8) {
                    if (*(void**)p == klass) {
                        dump(tag, (void*)p, ++hits);
                    }
                }
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                L("  (scan fault at %p)", (void*)p);
            }
        }
        addr = rend;
        if (rend <= rstart) break;
    }
    L("== %s hits=%d", tag, hits);
}
static void DumpMoveData(const char* tag, void* obj, int n) {
    const unsigned char* b = (const unsigned char*)obj;
    L("  [%d] %p id=%u pos %.2f %.2f %.2f last %.2f %.2f %.2f frame %.2f %.2f %.2f canSync=%u type=%d uid=%d",
      n, obj, *(unsigned*)(b + 0x40),
      *(float*)(b + 0x154), *(float*)(b + 0x158), *(float*)(b + 0x15c),
      *(float*)(b + 0x130), *(float*)(b + 0x134), *(float*)(b + 0x138),
      *(float*)(b + 0x13c), *(float*)(b + 0x140), *(float*)(b + 0x144),
      (unsigned)b[0x10d], *(int*)(b + 0x4c), *(int*)(b + 0x14));
}
static void DumpNetMgr(const char* tag, void* obj, int n) {
    const unsigned char* b = (const unsigned char*)obj;
    void* host = *(void**)(b + 0x30);
    void* peer = *(void**)(b + 0x38);
    void* ms = *(void**)(b + 0x70);
    void* pool = *(void**)(b + 0x58);
    L("  [%d] %p host=%p peer=%p pool=%p stream=%p", n, obj, host, peer, pool, ms);
    if (!ms || !Readable(ms, 0x40)) return;
    int length = *(int*)((unsigned char*)ms + 0x18);
    int pos = *(int*)((unsigned char*)ms + 0x30);
    void* buf = *(void**)((unsigned char*)ms + 0x20);
    L("      stream len=%d pos=%d buf=%p", length, pos, buf);
    if (!buf || !Readable(buf, 0x20)) return;
    int alen = *(int*)((unsigned char*)buf + 24);
    unsigned char* d = (unsigned char*)buf + 32;
    if (alen <= 0 || alen > 100000 || !Readable(d, alen)) return;
    L("      array len=%d", alen);
    int lim = alen < 320 ? alen : 320;
    char hex[1400]; int o = 0; hex[0] = 0;
    for (int i = 0; i < lim; i++) {
        o += snprintf(hex + o, sizeof(hex) - o, "%02X ", d[i]);
        if ((i % 32) == 31) { L("        %s", hex); o = 0; hex[0] = 0; }
    }
    if (o) L("        %s", hex);
    for (int off = 0; off + 12 <= alen; off += 4) {
        float x = *(float*)(d + off), y = *(float*)(d + off + 4), z = *(float*)(d + off + 8);
        if (x > -20000 && x < 20000 && y > -20000 && y < 20000 && z > -20000 && z < 20000 &&
            !(x == 0 && y == 0 && z == 0))
            L("        f +0x%03x: %.3f %.3f %.3f", off, x, y, z);
    }
}

static DWORD WINAPI Run(LPVOID) {
    InitializeCriticalSection(&g_cs);
    char path[MAX_PATH];
    if (!GetEnvironmentVariableA("TEMP", path, MAX_PATH)) GetTempPathA(MAX_PATH, path);
    strncat(path, "\\opencode\\objs.log", MAX_PATH - strlen(path) - 1);
    g_log = fopen(path, "w");
    if (!g_log) return 0;
    L("=== objs pid=%lu ===", GetCurrentProcessId());
    HMODULE mod = GetModuleHandleA("UserAssembly.dll");
    if (!mod) return 0;
    typedef void* (*fn_dg)();
    typedef const void** (*fn_dga)(const void*, size_t*);
    typedef void* (*fn_agi)(const void*);
    typedef void* (*fn_cfn)(void*, const char*, const char*);
    typedef void* (*fn_ta)(void*);
    fn_dg dg = (fn_dg)GetProcAddress(mod, "il2cpp_domain_get");
    fn_dga dga = (fn_dga)GetProcAddress(mod, "il2cpp_domain_get_assemblies");
    fn_agi agi = (fn_agi)GetProcAddress(mod, "il2cpp_assembly_get_image");
    fn_cfn cfn = (fn_cfn)GetProcAddress(mod, "il2cpp_class_from_name");
    fn_ta ta = (fn_ta)GetProcAddress(mod, "il2cpp_thread_attach");
    void* dom = NULL;
    for (int i = 0; i < 900 && !dom; i++) { dom = dg(); if (!dom) Sleep(200); }
    if (!dom) return 0;
    ta(dom);
    size_t na = 0; const void** asms = dga(dom, &na);
    void* img = NULL;
    for (size_t a = 0; a < na && !img; a++) {
        void* im = asms[a] ? agi(asms[a]) : NULL;
        if (im && cfn(im, "MoleMole", "VCHumanoidMove")) img = im;
    }
    if (!img) { L("no image"); return 0; }
    void* md = cfn(img, "MoleMole.ThreadTask", "EntityCommonMoveData");
    void* nm = cfn(img, "", "EGBPMHGECCB");
    ScanClass("EntityCommonMoveData", md, DumpMoveData, 40);
    ScanClass("EGBPMHGECCB", nm, DumpNetMgr, 8);
    L("=== done ===");
    return 0;
}
BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) { DisableThreadLibraryCalls(inst);
        HANDLE h = CreateThread(NULL, 0, Run, NULL, 0, NULL); if (h) CloseHandle(h); }
    return TRUE;
}
