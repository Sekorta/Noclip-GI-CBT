// probe.cpp - benign IL2CPP probe for Genshin CBT 1.3.
//
// Injected with LoadLibrary.  It only READS IL2CPP metadata: no managed calls,
// no memory writes, nothing that can alter game state.  Result goes to
// probe.log next to the injector.
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>

typedef void* (*fn_domain_get)();
typedef const void** (*fn_domain_get_assemblies)(const void*, size_t*);
typedef void* (*fn_assembly_get_image)(const void*);
typedef const char* (*fn_image_get_name)(void*);
typedef size_t (*fn_image_get_class_count)(void*);
typedef void* (*fn_thread_attach)(void*);

static FILE* g_log = NULL;

static void L(const char* fmt, ...) {
    if (!g_log) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
}

static DWORD WINAPI Probe(LPVOID param) {
    g_log = fopen("probe.log", "a");
    if (!g_log) return 0;
    L("=== probe start, pid=%lu ===", GetCurrentProcessId());

    HMODULE mod = GetModuleHandleA("UserAssembly.dll");
    L("UserAssembly.dll base = %p", (void*)mod);
    if (!mod) { L("module not found"); fclose(g_log); return 0; }

    fn_domain_get domain_get = (fn_domain_get)GetProcAddress(mod, "il2cpp_domain_get");
    fn_domain_get_assemblies domain_get_assemblies =
        (fn_domain_get_assemblies)GetProcAddress(mod, "il2cpp_domain_get_assemblies");
    fn_assembly_get_image assembly_get_image =
        (fn_assembly_get_image)GetProcAddress(mod, "il2cpp_assembly_get_image");
    fn_image_get_name image_get_name =
        (fn_image_get_name)GetProcAddress(mod, "il2cpp_image_get_name");
    fn_image_get_class_count image_get_class_count =
        (fn_image_get_class_count)GetProcAddress(mod, "il2cpp_image_get_class_count");
    fn_thread_attach thread_attach =
        (fn_thread_attach)GetProcAddress(mod, "il2cpp_thread_attach");

    L("domain_get=%p domain_get_assemblies=%p image_name=%p class_count=%p attach=%p",
      (void*)domain_get, (void*)domain_get_assemblies, (void*)image_get_name,
      (void*)image_get_class_count, (void*)thread_attach);
    if (!domain_get || !domain_get_assemblies || !image_get_name || !image_get_class_count) {
        L("missing exports"); fclose(g_log); return 0;
    }

    void* dom = NULL;
    for (int i = 0; i < 600; i++) {          // up to 60 s
        dom = domain_get();
        if (dom) break;
        Sleep(100);
    }
    L("domain = %p", dom);
    if (!dom) { L("domain is null - IL2CPP not initialised"); fclose(g_log); return 0; }

    if (thread_attach) {
        void* t = thread_attach(dom);
        L("thread_attach -> %p", t);
    }

    size_t n = 0;
    const void** asms = domain_get_assemblies(dom, &n);
    L("assemblies = %zu (ptr %p)", n, (void*)asms);
    if (!asms) { fclose(g_log); return 0; }

    size_t total_classes = 0;
    for (size_t i = 0; i < n; i++) {
        if (!asms[i]) continue;
        void* img = assembly_get_image(asms[i]);
        if (!img) continue;
        const char* name = image_get_name(img);
        size_t cc = image_get_class_count(img);
        total_classes += cc;
        if (i < 400) L("  image[%zu] %-42s classes=%zu", i, name ? name : "?", cc);
    }
    L("total images=%zu total classes=%zu", n, total_classes);
    L("=== probe done ===");
    fclose(g_log);
    g_log = NULL;
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        HANDLE h = CreateThread(NULL, 0, Probe, NULL, 0, NULL);
        if (h) CloseHandle(h);
    }
    return TRUE;
}
