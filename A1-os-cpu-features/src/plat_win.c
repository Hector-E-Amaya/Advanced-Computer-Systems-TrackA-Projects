/* plat_win.c - Windows implementation of plat.h. Link: -lpsapi -ladvapi32.
 * Mutants (MUTANT_*) are compile-time faults used only by tests/run_tests.sh
 * to prove the tests catch them. */
#define WIN32_LEAN_AND_MEAN
#define PSAPI_VERSION 2
#include "plat.h"

#include <windows.h>
#include <psapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LARGE_PAGE ((size_t)2 * 1024 * 1024)
#define SMALL_PAGE ((size_t)4096)

static char g_err[256];

static int fail(const char *what, DWORD err)
{
    snprintf(g_err, sizeof g_err, "%s (GetLastError=%lu)", what, (unsigned long)err);
    return 1;
}

const char *plat_last_error(void) { return g_err; }

uint64_t plat_ticks(void)
{
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (uint64_t)c.QuadPart;
}

uint64_t plat_tick_hz(void)
{
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    return (uint64_t)f.QuadPart;
}

/* ---------------- topology ---------------- */

int plat_topology_read(plat_topology *t)
{
    memset(t, 0, sizeof *t);
    for (int i = 0; i < PLAT_MAX_CPUS; i++) {
        t->core_of[i] = -1;
        t->sibling_of[i] = -1;
    }
    DWORD len = 0;
    GetLogicalProcessorInformationEx(RelationProcessorCore, NULL, &len);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER)
        return fail("GetLogicalProcessorInformationEx(size)", GetLastError());
    char *buf = malloc(len);
    if (!buf)
        return fail("malloc", 0);
    if (!GetLogicalProcessorInformationEx(
            RelationProcessorCore, (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)buf, &len)) {
        free(buf);
        return fail("GetLogicalProcessorInformationEx", GetLastError());
    }
    int core = 0;
    for (DWORD off = 0; off < len;) {
        PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX p =
            (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)(buf + off);
        PROCESSOR_RELATIONSHIP *c = &p->Processor;
        int cpus[PLAT_MAX_CPUS], k = 0;
        for (WORD g = 0; g < c->GroupCount; g++) {
            if (c->GroupMask[g].Group != 0) {
                unsigned grp = (unsigned)c->GroupMask[g].Group;
                free(buf);
                snprintf(g_err, sizeof g_err, "processor group %u not supported", grp);
                return 1;
            }
            for (int bit = 0; bit < PLAT_MAX_CPUS; bit++)
                if (c->GroupMask[g].Mask & ((KAFFINITY)1 << bit))
                    cpus[k++] = bit;
        }
        if (k > 2) {
            free(buf);
            snprintf(g_err, sizeof g_err, "core %d has %d logical CPUs; expected 1 or 2", core, k);
            return 1;
        }
        for (int i = 0; i < k; i++) {
            t->core_of[cpus[i]] = core;
            if (cpus[i] + 1 > t->n_cpus)
                t->n_cpus = cpus[i] + 1;
        }
        if (k == 2) {
            t->sibling_of[cpus[0]] = cpus[1];
            t->sibling_of[cpus[1]] = cpus[0];
        }
        core++;
        off += p->Size;
    }
    t->n_cores = core;
    free(buf);
#ifdef MUTANT_WRONG_SIBLING
    /* assume CPU c and c+2 are siblings (they are on different cores) */
    for (int c = 0; c < t->n_cpus; c++)
        t->sibling_of[c] = (c + 2) % t->n_cpus;
#endif
    return 0;
}

int plat_other_core_cpu(const plat_topology *t, int cpu)
{
    /* "core 0" is the core that holds logical CPU 0 (rule 4), whatever
     * index the OS gave it. */
    int vcore = t->core_of[cpu], os_core = t->core_of[0];
    for (int c = 0; c < t->n_cpus; c++)
        if (t->core_of[c] >= 0 && t->core_of[c] != os_core && t->core_of[c] != vcore)
            return c;
    return -1;
}

/* ---------------- pinning ---------------- */

int plat_pin_current_thread(int cpu)
{
    if (cpu < 0 || cpu >= PLAT_MAX_CPUS) {
        snprintf(g_err, sizeof g_err, "cpu %d out of range", cpu);
        return 1;
    }
    DWORD_PTR want = (DWORD_PTR)1 << cpu;
#ifndef MUTANT_NO_AFFINITY
    if (!SetThreadAffinityMask(GetCurrentThread(), want))
        return fail("SetThreadAffinityMask", GetLastError());
#endif
    /* Read the mask back: SetThreadAffinityMask returns the previous mask,
     * so setting the same mask again returns the mask now in force. */
    DWORD_PTR now = SetThreadAffinityMask(GetCurrentThread(), want);
#ifdef MUTANT_NO_AFFINITY
    /* the mutant must not pin; undo what the read-back just did */
    SetThreadAffinityMask(GetCurrentThread(), now);
#endif
    if (now != want) {
        snprintf(g_err, sizeof g_err, "affinity read back 0x%llx, wanted 0x%llx",
                 (unsigned long long)now, (unsigned long long)want);
        return 1;
    }
    Sleep(0); /* let the scheduler move us onto the CPU */
    return 0;
}

int plat_current_cpu(void)
{
    PROCESSOR_NUMBER pn;
    GetCurrentProcessorNumberEx(&pn);
    return pn.Group == 0 ? (int)pn.Number : -1;
}

/* ---------------- memory ---------------- */

static int enable_lock_memory(void)
{
    HANDLE tok;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &tok))
        return fail("OpenProcessToken", GetLastError());
    TOKEN_PRIVILEGES tp;
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    if (!LookupPrivilegeValueA(NULL, "SeLockMemoryPrivilege", &tp.Privileges[0].Luid)) {
        CloseHandle(tok);
        return fail("LookupPrivilegeValue", GetLastError());
    }
    BOOL ok = AdjustTokenPrivileges(tok, FALSE, &tp, 0, NULL, NULL);
    DWORD err = GetLastError();
    CloseHandle(tok);
    if (!ok || err != ERROR_SUCCESS)
        return fail("enable SeLockMemoryPrivilege (is 'Lock pages in memory' granted?)",
                    ok ? err : GetLastError());
    return 0;
}

int plat_verify_pages(void *p, size_t size, int expect_large)
{
    size_t step = expect_large ? LARGE_PAGE : SMALL_PAGE;
    size_t n = (size + step - 1) / step;
    PSAPI_WORKING_SET_EX_INFORMATION *w = calloc(n, sizeof *w);
    if (!w)
        return fail("calloc", 0);
    for (size_t i = 0; i < n; i++)
        w[i].VirtualAddress = (char *)p + i * step;
    if (!QueryWorkingSetEx(GetCurrentProcess(), w, (DWORD)(n * sizeof *w))) {
        free(w);
        return fail("QueryWorkingSetEx", GetLastError());
    }
    for (size_t i = 0; i < n; i++) {
        unsigned valid = (unsigned)w[i].VirtualAttributes.Valid;
        unsigned large = (unsigned)w[i].VirtualAttributes.LargePage;
        if (!valid || large != (unsigned)(expect_large != 0)) {
            snprintf(g_err, sizeof g_err,
                     "page %zu of %zu: valid=%u large=%u, expected large=%d",
                     i, n, valid, large, expect_large != 0);
            free(w);
            return 1;
        }
    }
    free(w);
    return 0;
}

/* ---------------- shared large-page pool (lp_holder) ----------------
 * If lp_holder holds a large-page section (name from A1_POOL_NAME, default
 * Global\A1LargePagePool; "none" disables), 2 MiB-page requests are carved
 * from it instead of VirtualAlloc. Slices are handed out in order and the
 * pool is reset when every slice has been freed. If the section exists but
 * cannot be mapped with large pages, allocation fails: no silent switch. */

#ifndef FILE_MAP_LARGE_PAGES
#define FILE_MAP_LARGE_PAGES 0x20000000
#endif

static struct {
    int tried, failed;
    char *base;
    size_t size, used;
    int live;
    char name[128], err[200];
} sp;

typedef struct {
    PVOID BaseAddress;
    ULONG AllocationAttributes;
    LARGE_INTEGER MaximumSize;
} section_basic_info;
typedef LONG(WINAPI *ntqsec_fn)(HANDLE, int, void *, SIZE_T, SIZE_T *);

static void shared_pool_open(void)
{
    sp.tried = 1;
    const char *name = getenv("A1_POOL_NAME");
    if (!name || !*name)
        name = "Global\\A1LargePagePool";
    if (!strcmp(name, "none"))
        return;
    snprintf(sp.name, sizeof sp.name, "%s", name);
    HANDLE h = OpenFileMappingA(SECTION_QUERY | FILE_MAP_READ | FILE_MAP_WRITE, FALSE, name);
    if (!h)
        return; /* no holder running: use VirtualAlloc */
    sp.failed = 1;
    ntqsec_fn q = NULL;
    HMODULE nt = GetModuleHandleA("ntdll.dll");
    if (nt)
        q = (ntqsec_fn)(void (*)(void))GetProcAddress(nt, "NtQuerySection");
    section_basic_info bi;
    memset(&bi, 0, sizeof bi);
    LONG st = q ? q(h, 0, &bi, sizeof bi, NULL) : -1;
    if (st != 0 || bi.MaximumSize.QuadPart <= 0) {
        snprintf(sp.err, sizeof sp.err, "shared pool %s: NtQuerySection status 0x%lx", name,
                 (unsigned long)st);
        CloseHandle(h);
        return;
    }
    size_t size = (size_t)bi.MaximumSize.QuadPart;
    void *p = MapViewOfFile(h, FILE_MAP_READ | FILE_MAP_WRITE | FILE_MAP_LARGE_PAGES, 0, 0, size);
    DWORD err = GetLastError();
    CloseHandle(h); /* the view keeps the section alive */
    if (!p) {
        snprintf(sp.err, sizeof sp.err, "shared pool %s: MapViewOfFile(FILE_MAP_LARGE_PAGES) "
                 "GetLastError=%lu", name, (unsigned long)err);
        return;
    }
    sp.base = p;
    sp.size = size;
    sp.failed = 0;
}

const char *plat_large_source(void)
{
    static char buf[256]; /* > "unusable: " + sp.err (200) */
#ifndef MUTANT_FALLBACK
    if (!sp.tried)
        shared_pool_open();
#else
    (void)shared_pool_open;
#endif
    if (sp.base)
        snprintf(buf, sizeof buf, "shared pool %s (%zu MiB)", sp.name, sp.size >> 20);
    else if (sp.failed)
        snprintf(buf, sizeof buf, "unusable: %s", sp.err);
    else
        snprintf(buf, sizeof buf, "VirtualAlloc(MEM_LARGE_PAGES)");
    return buf;
}

int plat_alloc(size_t size, page_kind kind, void **out, size_t *out_size)
{
    *out = NULL;
    *out_size = 0;
    if (size == 0) {
        snprintf(g_err, sizeof g_err, "size 0");
        return 1;
    }
    void *p = NULL;
    size_t sz = size;
    if (kind == PAGE_2M) {
        if (GetLargePageMinimum() != LARGE_PAGE) {
            snprintf(g_err, sizeof g_err, "large page size is %llu, expected 2 MiB",
                     (unsigned long long)GetLargePageMinimum());
            return 1;
        }
        sz = (size + LARGE_PAGE - 1) / LARGE_PAGE * LARGE_PAGE;
#ifndef MUTANT_FALLBACK
        if (!sp.tried)
            shared_pool_open();
        if (sp.failed) {
            snprintf(g_err, sizeof g_err, "ALLOC_FAILED %s", sp.err);
            return 1;
        }
        if (sp.base) {
            if (sz > sp.size - sp.used) {
                snprintf(g_err, sizeof g_err,
                         "ALLOC_FAILED shared pool %s: %zu MiB asked, %zu MiB of %zu MiB left",
                         sp.name, sz >> 20, (sp.size - sp.used) >> 20, sp.size >> 20);
                return 1;
            }
            p = sp.base + sp.used;
            memset(p, 0, sz);
            if (plat_verify_pages(p, sz, 1))
                return 1;
            sp.used += sz;
            sp.live++;
            *out = p;
            *out_size = sz;
            return 0;
        }
#endif
#ifdef MUTANT_FALLBACK
        /* the classic silent fallback: ask for large pages, get 4 KiB ones */
        (void)enable_lock_memory;
        p = VirtualAlloc(NULL, sz, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
        if (enable_lock_memory())
            return 1;
        p = VirtualAlloc(NULL, sz, MEM_RESERVE | MEM_COMMIT | MEM_LARGE_PAGES, PAGE_READWRITE);
        if (!p)
            return fail("ALLOC_FAILED VirtualAlloc(MEM_LARGE_PAGES)", GetLastError());
#endif
    } else {
        p = VirtualAlloc(NULL, sz, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        if (!p)
            return fail("ALLOC_FAILED VirtualAlloc", GetLastError());
    }
    if (!p)
        return fail("ALLOC_FAILED", GetLastError());
    memset(p, 0, sz); /* touch every page so it is resident before timing */
    int large = kind == PAGE_2M;
#ifdef MUTANT_FALLBACK
    large = 0; /* the mutant "verifies" what it actually got */
#endif
    if (plat_verify_pages(p, sz, large)) {
        VirtualFree(p, 0, MEM_RELEASE);
        return 1;
    }
    *out = p;
    *out_size = sz;
    return 0;
}

void plat_free(void *p)
{
    if (!p)
        return;
    if (sp.base && (char *)p >= sp.base && (char *)p < sp.base + sp.size) {
        if (--sp.live == 0)
            sp.used = 0; /* every slice returned: reuse from the start */
        return;
    }
    VirtualFree(p, 0, MEM_RELEASE);
}

uint64_t plat_avail_phys(void)
{
    MEMORYSTATUSEX ms;
    ms.dwLength = sizeof ms;
    return GlobalMemoryStatusEx(&ms) ? (uint64_t)ms.ullAvailPhys : 0;
}

/* ---------------- per-CPU busy time ---------------- */

/* SYSTEM_PROCESSOR_PERFORMANCE_INFORMATION, class 8. KernelTime includes
 * IdleTime. Documented in winternl.h (ntdll export). */
typedef struct {
    LARGE_INTEGER IdleTime, KernelTime, UserTime, Reserved1[2];
    ULONG Reserved2;
} sppi_t;
typedef LONG(WINAPI *ntqsi_fn)(int, void *, ULONG, ULONG *);

int plat_cpu_times(int n, uint64_t *idle, uint64_t *total)
{
    static ntqsi_fn q;
    if (!q) {
        HMODULE nt = GetModuleHandleA("ntdll.dll");
        if (nt)
            q = (ntqsi_fn)(void (*)(void))GetProcAddress(nt, "NtQuerySystemInformation");
        if (!q)
            return fail("NtQuerySystemInformation not found", GetLastError());
    }
    if (n <= 0 || n > PLAT_MAX_CPUS) {
        snprintf(g_err, sizeof g_err, "plat_cpu_times: n=%d out of range", n);
        return 1;
    }
    sppi_t s[PLAT_MAX_CPUS];
    ULONG got = 0;
    LONG st = q(8, s, (ULONG)sizeof s, &got);
    if (st != 0 || got < (ULONG)n * sizeof s[0]) {
        snprintf(g_err, sizeof g_err, "NtQuerySystemInformation status 0x%lx, %lu bytes",
                 (unsigned long)st, (unsigned long)got);
        return 1;
    }
    for (int i = 0; i < n; i++) {
        idle[i] = (uint64_t)s[i].IdleTime.QuadPart;
        total[i] = (uint64_t)s[i].KernelTime.QuadPart + (uint64_t)s[i].UserTime.QuadPart;
    }
    return 0;
}
