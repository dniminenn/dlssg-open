// dlssg-open native: libnvidia-ml.so.1 shim.
// NVIDIA's NGX core (libnvidia-ngx.so) and the DLSS runtimes dlopen("libnvidia-ml.so.1") and ask it for the GPU
// architecture. With this file's folder first in LD_LIBRARY_PATH they get this shim. It depends on the real library by
// absolute path, so every other NVML symbol resolves there unchanged. Only nvmlDeviceGetArchitecture is answered here.
//
// DLSSG_OPEN_GPU_ARCH=AD100 (or GB200, or an NVML architecture number) is the architecture reported for a GPU older
// than it. Unset: the real answer.
// DLSSG_OPEN_GPU_ARCH_CALLERS restricts the override to callers whose file name starts with one of these; every
// other caller sees the real architecture. Default "libnvidia-ngx.so,libnvidia-ngx-dlssg.so": NGX's core and the
// frame generation runtime. DLSS Super Resolution's runtime then keeps the kernels built for the real GPU.
// "all" applies it to every caller.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef REAL_NVML
#define REAL_NVML "/usr/lib/libnvidia-ml.so.1"
#endif

typedef struct nvmlDevice_st* nvmlDevice_t;
typedef int nvmlReturn_t;
typedef unsigned int nvmlDeviceArchitecture_t;
#define NVML_ERROR_FUNCTION_NOT_FOUND 13
#define NVML_ARCH_ADA 8
#define NVML_ARCH_BLACKWELL 10

static void logf_(const char* fmt, ...) {
    static FILE* f;
    static int tried;
    if (!tried) {
        tried = 1;
        const char* p = getenv("DLSSG_OPEN_LOG_PATH");
        if (p && *p) f = fopen(p, "a");
        else if (getenv("DLSSG_OPEN_LOG")) f = stderr;
    }
    if (!f) return;
    va_list ap;
    va_start(ap, fmt);
    fputs("dlssg-open nvml: ", f), vfprintf(f, fmt, ap), fputc('\n', f), fflush(f);
    va_end(ap);
}

static unsigned arch_override(void) {
    static int parsed;
    static unsigned arch;
    if (!parsed) {
        parsed = 1;
        const char* v = getenv("DLSSG_OPEN_GPU_ARCH");
        if (v && *v) {
            if (!strcasecmp(v, "AD100") || !strcasecmp(v, "ADA")) arch = NVML_ARCH_ADA;
            else if (!strcasecmp(v, "GB200") || !strcasecmp(v, "BLACKWELL")) arch = NVML_ARCH_BLACKWELL;
            else arch = (unsigned)atoi(v);
        }
    }
    return arch;
}

// file name (no folder) of the mapped object that holds addr, from /proc/self/maps: NGX loads its runtimes through
// /proc/self/fd paths, so dladdr's name is not the file's
static void caller_name(void* addr, char* out, size_t n) {
    out[0] = 0;
    FILE* f = fopen("/proc/self/maps", "r");
    if (!f) return;
    char line[4352];
    while (fgets(line, sizeof line, f)) {
        unsigned long lo, hi;
        int off = 0;
        if (sscanf(line, "%lx-%lx %*s %*s %*s %*s %n", &lo, &hi, &off) < 2 || !off) continue;
        if ((unsigned long)addr < lo || (unsigned long)addr >= hi) continue;
        char* path = line + off;
        path[strcspn(path, "\n")] = 0;
        const char* base = strrchr(path, '/');
        snprintf(out, n, "%s", base ? base + 1 : path);
        break;
    }
    fclose(f);
}

static int applies_to(void* ret) {
    const char* callers = getenv("DLSSG_OPEN_GPU_ARCH_CALLERS");
    char name[256];
    caller_name(ret, name, sizeof name);
    if (!callers || !*callers) callers = "libnvidia-ngx.so,libnvidia-ngx-dlssg.so";
    if (!strcmp(callers, "all")) {
        logf_("nvmlDeviceGetArchitecture caller: %s (override applies to all callers)", name[0] ? name : "(unknown)");
        return 1;
    }
    int match = 0;
    char list[1024];
    snprintf(list, sizeof list, "%s", callers);
    for (char* save = NULL, *t = strtok_r(list, ",", &save); t && !match; t = strtok_r(NULL, ",", &save))
        match = name[0] && !strncmp(name, t, strlen(t));
    logf_("nvmlDeviceGetArchitecture caller: %s%s", name[0] ? name : "(unknown)", match ? " -> spoofed" : " -> real architecture");
    return match;
}

__attribute__((visibility("default"))) nvmlReturn_t nvmlDeviceGetArchitecture(nvmlDevice_t device, nvmlDeviceArchitecture_t* arch) {
    static nvmlReturn_t (*real)(nvmlDevice_t, nvmlDeviceArchitecture_t*);
    if (!real) {
        void* h = dlopen(REAL_NVML, RTLD_LAZY | RTLD_LOCAL);
        if (h) *(void**)&real = dlsym(h, "nvmlDeviceGetArchitecture");   /* (POSIX's own form for a function from dlsym) */
        if (!real) return logf_("no nvmlDeviceGetArchitecture in %s", REAL_NVML), NVML_ERROR_FUNCTION_NOT_FOUND;
    }
    nvmlReturn_t r = real(device, arch);
    unsigned want = arch_override();
    if (r == 0 && arch && want && *arch < want && applies_to(__builtin_return_address(0))) {
        logf_("architecture %u reported as %u", *arch, want);
        *arch = want;
    }
    return r;
}
