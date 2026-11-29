// symscan.cpp - build a full address -> "Namespace.Class::Method" map for the
// il2cpp image by scanning the process for MethodInfo structs.
//
// MethodInfo (il2cpp, x64):
//   0x00 methodPointer
//   0x08 invoker_method
//   0x10 name
//   0x18 klass
//   0x20 return_type
//   0x28 parameters
// Il2CppClass:
//   0x00 image
//   0x10 name
//   0x18 namespaze
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define LOGPATH "sym.txt"

static FILE* g_out;
static unsigned char* g_lo;
static unsigned char* g_hi;

static int StrOk(const char* s) {
    if (!s) return 0;
    uintptr_t p = (uintptr_t)s;
    if (p < 0x10000) return 0;
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery(s, &mbi, sizeof(mbi))) return 0;
    if (mbi.State != MEM_COMMIT) return 0;
    if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return 0;
    if (mbi.Protect & PAGE_READONLY) { /* ok */ }
    int n = 0;
    for (; n < 220; n++) {
        unsigned char c = (unsigned char)s[n];
        if (!c) return n > 0;
        if (c < 0x20 || c > 0x7E) return 0;
    }
    return 0;
}

static int InMod(const void* p) { return (const unsigned char*)p >= g_lo && (const unsigned char*)p < g_hi; }

static int Readable(const void* p) {
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery(p, &mbi, sizeof(mbi))) return 0;
    if (mbi.State != MEM_COMMIT) return 0;
    if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return 0;
    return 1;
}

static void ProbeKnown(uintptr_t addr, const char* tag) {
    if (!Readable((const void*)addr)) { fprintf(g_out, "# probe %s %llX unreadable\n", tag, (unsigned long long)addr); return; }
    uintptr_t* q = (uintptr_t*)addr;
    fprintf(g_out, "# probe %s %llX: ", tag, (unsigned long long)addr);
    for (int i = 0; i < 8; i++) fprintf(g_out, "%llX ", (unsigned long long)q[i]);
    fprintf(g_out, "\n");
    const char* nm = (const char*)q[2];
    if (Readable(nm) && StrOk(nm)) fprintf(g_out, "# probe name=%s\n", nm);
    void* kl = (void*)q[3];
    if (Readable(kl)) {
        const char* cn = *(const char**)((unsigned char*)kl + 0x10);
        const char* ns = *(const char**)((unsigned char*)kl + 0x18);
        if (Readable(cn) && StrOk(cn)) fprintf(g_out, "# probe class=%s %s\n",
            (Readable(ns) && StrOk(ns)) ? ns : "?", cn);
    }
    fflush(g_out);
}

static DWORD WINAPI Run(LPVOID) {
    HMODULE ua = GetModuleHandleA("UserAssembly.dll");
    if (!ua) return 0;
    // image size: walk the region chain that belongs to the module allocation
    g_lo = (unsigned char*)ua;
    uintptr_t endp = (uintptr_t)ua;
    for (int i = 0; i < 4096; i++) {
        MEMORY_BASIC_INFORMATION q;
        if (!VirtualQuery((LPCVOID)(endp + 1), &q, sizeof(q))) break;
        if ((uintptr_t)q.AllocationBase != (uintptr_t)ua) break;
        uintptr_t nxt = (uintptr_t)q.BaseAddress + q.RegionSize;
        if (nxt <= endp) break;
        endp = nxt;
    }
    if (endp <= (uintptr_t)ua + 0x1000) return 0;
    g_hi = (unsigned char*)endp;

    g_out = fopen(LOGPATH, "w");
    if (!g_out) return 0;
    fprintf(g_out, "# base=%llX size=0x%llX\n", (unsigned long long)(uintptr_t)g_lo,
            (unsigned long long)((uintptr_t)g_hi - (uintptr_t)g_lo));
    fflush(g_out);

    ProbeKnown(0x9DF8150, "dieTips");
    uintptr_t a = 0x10000;
    uintptr_t end = 0x7FFFFFFEFFFFULL;
    unsigned long long scanned = 0, hits = 0;

    while (a < end) {
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery((LPCVOID)a, &mbi, sizeof(mbi))) break;
        uintptr_t rbase = (uintptr_t)mbi.BaseAddress;
        uintptr_t rsize = mbi.RegionSize;
        if (rbase + rsize <= a) { a += 0x1000; continue; }
        int readable = (mbi.State == MEM_COMMIT) &&
                       !(mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) &&
                       (mbi.Protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
                                       PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY));
        if (readable) {
            uintptr_t s = a > rbase ? a : rbase;
            uintptr_t e = rbase + rsize;
            if (e > end) e = end;
            s = (s + 7) & ~(uintptr_t)7;
            for (uintptr_t q = s; q + 0x20 < e; q += 8) {
                uintptr_t fn = *(uintptr_t*)q;
                scanned++;
                if (fn < (uintptr_t)g_lo || fn >= (uintptr_t)g_hi) continue;
                const char* name = *(const char**)(q + 0x10);
                if (!Readable(name) || !StrOk(name)) continue;
                void* klass = *(void**)(q + 0x18);
                if (!Readable(klass)) continue;
                const char* cname = *(const char**)((unsigned char*)klass + 0x10);
                if (!Readable(cname) || !StrOk(cname)) continue;
                const char* ns = *(const char**)((unsigned char*)klass + 0x18);
                if (ns && (!Readable(ns) || !StrOk(ns))) ns = "";
                fprintf(g_out, "%llX\t%s%s%s::%s\n", (unsigned long long)fn,
                        (ns && ns[0]) ? ns : "", (ns && ns[0]) ? "." : "", cname, name);
                hits++;
            }
            a = e;
        } else {
            a = rbase + rsize;
        }
        if (hits > 400000) break;
    }
    fprintf(g_out, "# scanned=%llu hits=%llu\n", scanned, hits);
    fclose(g_out);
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

