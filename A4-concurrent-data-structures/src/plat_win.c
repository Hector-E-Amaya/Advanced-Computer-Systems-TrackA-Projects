/* plat_win.c - Windows implementation of plat.h (copied from A2). Link: -ladvapi32.
 * Topology, pinning, busy time and free memory are copied from A1's
 * plat_win.c, which A1's tests verified on this laptop; the large-page code
 * is left out. MUTANT_NO_AFFINITY is a compile-time fault for the tests. */
#define WIN32_LEAN_AND_MEAN
#include "plat.h"
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
    return 0;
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

/* ---------------- threads ---------------- */

struct plat_thread {
    HANDLE h;
    void (*fn)(void *);
    void *arg;
};

static DWORD WINAPI thread_main(void *p)
{
    plat_thread *t = p;
    t->fn(t->arg);
    return 0;
}

int plat_thread_start(plat_thread **out, void (*fn)(void *), void *arg)
{
    plat_thread *t = calloc(1, sizeof *t);
    if (!t)
        return fail("calloc", 0);
    t->fn = fn;
    t->arg = arg;
    t->h = CreateThread(NULL, 0, thread_main, t, 0, NULL);
    if (!t->h) {
        free(t);
        return fail("CreateThread", GetLastError());
    }
    *out = t;
    return 0;
}

void plat_thread_join(plat_thread *t)
{
    if (!t)
        return;
    WaitForSingleObject(t->h, INFINITE);
    CloseHandle(t->h);
    free(t);
}

void plat_yield(void) { SwitchToThread(); }
