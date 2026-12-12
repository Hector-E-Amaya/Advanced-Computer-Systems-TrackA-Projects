/*
 * env_probe.c - report the hardware and OS facts that the Track A
 * experiments depend on, read straight from CPUID and the Win32 API.
 *
 * Built and run by scripts/capture_env.sh. Output is "key: value" lines
 * grouped under "[section]" headers, plain ASCII.
 *
 * Exit status: 0 if every probe succeeded, 1 if any probe failed.
 * A failed probe prints "ERROR: ..." and the run continues, so one bad
 * probe never hides the others.
 *
 * The large-page smoke test allocates one large page (normally 2 MB),
 * checks that Windows really backed it with a large page, and frees it.
 */
#define WIN32_LEAN_AND_MEAN
#define PSAPI_VERSION 2
#include <windows.h>
#include <psapi.h>
#include <cpuid.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failures = 0;

static void fail(const char *what, DWORD err)
{
    printf("ERROR: %s failed (GetLastError=%lu)\n", what, (unsigned long)err);
    g_failures++;
}

/* ------------------------------------------------------------------ */
/* CPUID                                                               */
/* ------------------------------------------------------------------ */

static void cpuid(unsigned leaf, unsigned sub, unsigned r[4])
{
    __cpuid_count(leaf, sub, r[0], r[1], r[2], r[3]);
}

static const char *tlb_type_name(unsigned t)
{
    switch (t) {
    case 1: return "data";
    case 2: return "instruction";
    case 3: return "unified";
    case 4: return "load-only";
    case 5: return "store-only";
    default: return "unknown";
    }
}

/* Intel leaf 0x18: deterministic address translation parameters. */
static void probe_tlb_intel(unsigned max_leaf)
{
    unsigned r[4];
    if (max_leaf < 0x18) {
        printf("tlb_leaf_0x18: not supported (max basic leaf 0x%x)\n", max_leaf);
        return;
    }
    cpuid(0x18, 0, r);
    unsigned max_sub = r[0];
    printf("tlb_leaf_0x18_max_subleaf: %u\n", max_sub);
    unsigned valid = 0;
    for (unsigned s = 0; s <= max_sub; s++) {
        cpuid(0x18, s, r);
        unsigned type = r[3] & 0x1f;
        if (type == 0) {
            /* Invalid subleaf per the SDM. Print it raw anyway, so an
             * all-zero answer (e.g. filtered by a hypervisor) is visible. */
            printf("tlb_subleaf %u: invalid (type 0) raw=%08x,%08x,%08x,%08x\n",
                   s, r[0], r[1], r[2], r[3]);
            continue;
        }
        valid++;
        unsigned level = (r[3] >> 5) & 0x7;
        unsigned fully = (r[3] >> 8) & 0x1;
        unsigned sharing = ((r[3] >> 14) & 0xfff) + 1;
        unsigned ways = (r[1] >> 16) & 0xffff;
        unsigned sets = r[2];
        unsigned part = (r[1] >> 8) & 0x7;
        printf("tlb: level=%u type=%s pages=%s%s%s%s ways=%u sets=%u entries=%u "
               "fully_assoc=%u partitioning=%u max_sharing_ids=%u "
               "raw=%08x,%08x,%08x,%08x\n",
               level, tlb_type_name(type),
               (r[1] & 1) ? "4K," : "", (r[1] & 2) ? "2M," : "",
               (r[1] & 4) ? "4M," : "", (r[1] & 8) ? "1G," : "",
               ways, sets, ways * sets, fully, part, sharing,
               r[0], r[1], r[2], r[3]);
    }
    printf("tlb_valid_subleaves: %u\n", valid);
    if (valid == 0)
        printf("tlb_warning: CPUID leaf 0x18 reported no TLBs; TLB sizes must "
               "come from another source (leaf 2 below, or Intel's documentation)\n");
    /* Leaf 2 descriptor bytes, raw. A descriptor of 0xff means "see leaf 0x18". */
    cpuid(2, 0, r);
    printf("cpuid_leaf2_raw: %08x,%08x,%08x,%08x\n", r[0], r[1], r[2], r[3]);
}

/* AMD leaves 0x80000005/6: L1 and L2 TLB descriptors, printed raw and
 * decoded for the entry counts. */
static void probe_tlb_amd(unsigned max_ext)
{
    unsigned r[4];
    if (max_ext >= 0x80000005) {
        cpuid(0x80000005, 0, r);
        printf("tlb_amd_l1: dtlb_2m4m_entries=%u itlb_2m4m_entries=%u "
               "dtlb_4k_entries=%u itlb_4k_entries=%u raw=%08x,%08x\n",
               (r[0] >> 16) & 0xff, r[0] & 0xff,
               (r[1] >> 16) & 0xff, r[1] & 0xff, r[0], r[1]);
    }
    if (max_ext >= 0x80000006) {
        cpuid(0x80000006, 0, r);
        printf("tlb_amd_l2: dtlb_2m4m_entries=%u itlb_2m4m_entries=%u "
               "dtlb_4k_entries=%u itlb_4k_entries=%u raw=%08x,%08x\n",
               (r[0] >> 16) & 0xfff, r[0] & 0xfff,
               (r[1] >> 16) & 0xfff, r[1] & 0xfff, r[0], r[1]);
    }
}

static void probe_cpuid(void)
{
    unsigned r[4];
    char vendor[13];
    char brand[49];

    printf("[cpuid]\n");
    cpuid(0, 0, r);
    unsigned max_leaf = r[0];
    memcpy(vendor + 0, &r[1], 4);
    memcpy(vendor + 4, &r[3], 4);
    memcpy(vendor + 8, &r[2], 4);
    vendor[12] = '\0';
    printf("vendor: %s\n", vendor);
    printf("max_basic_leaf: 0x%x\n", max_leaf);

    cpuid(0x80000000, 0, r);
    unsigned max_ext = r[0];
    if (max_ext >= 0x80000004) {
        for (unsigned i = 0; i < 3; i++) {
            cpuid(0x80000002 + i, 0, r);
            memcpy(brand + 16 * i, r, 16);
        }
        brand[48] = '\0';
        char *b = brand;
        while (*b == ' ')
            b++;
        printf("brand: %s\n", b);
    } else {
        printf("brand: not available\n");
    }

    cpuid(1, 0, r);
    unsigned stepping = r[0] & 0xf;
    unsigned model = (r[0] >> 4) & 0xf;
    unsigned family = (r[0] >> 8) & 0xf;
    unsigned ext_model = (r[0] >> 16) & 0xf;
    unsigned ext_family = (r[0] >> 20) & 0xff;
    unsigned disp_family = family == 0xf ? family + ext_family : family;
    unsigned disp_model = (family == 0x6 || family == 0xf)
                              ? (ext_model << 4) + model : model;
    printf("family: 0x%x\nmodel: 0x%x\nstepping: %u\n",
           disp_family, disp_model, stepping);
    printf("hypervisor_bit: %u\n", (r[2] >> 31) & 1);
    printf("fma: %u\n", (r[2] >> 12) & 1);
    printf("avx: %u\n", (r[2] >> 28) & 1);
    printf("htt_flag: %u\n", (r[3] >> 28) & 1);

    if (max_leaf >= 7) {
        cpuid(7, 0, r);
        printf("avx2: %u\n", (r[1] >> 5) & 1);
        printf("avx512f: %u\n", (r[1] >> 16) & 1);
        printf("hybrid: %u\n", (r[3] >> 15) & 1);
    }

    if (strcmp(vendor, "GenuineIntel") == 0)
        probe_tlb_intel(max_leaf);
    else if (strcmp(vendor, "AuthenticAMD") == 0)
        probe_tlb_amd(max_ext);
    else
        printf("tlb: vendor not decoded\n");
}

/* ------------------------------------------------------------------ */
/* Topology: cores, SMT siblings, efficiency class, caches             */
/* ------------------------------------------------------------------ */

static void print_mask(WORD group, KAFFINITY mask)
{
    int first = 1;
    for (unsigned bit = 0; bit < sizeof(KAFFINITY) * 8; bit++) {
        if (mask & ((KAFFINITY)1 << bit)) {
            printf("%s%u:%u", first ? "" : ",", (unsigned)group, bit);
            first = 0;
        }
    }
}

static void probe_topology(void)
{
    printf("[topology]\n");
    printf("active_processor_groups: %u\n",
           (unsigned)GetActiveProcessorGroupCount());
    printf("active_logical_processors: %lu\n",
           (unsigned long)GetActiveProcessorCount(ALL_PROCESSOR_GROUPS));

    DWORD len = 0;
    GetLogicalProcessorInformationEx(RelationAll, NULL, &len);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER) {
        fail("GetLogicalProcessorInformationEx(size)", GetLastError());
        return;
    }
    char *buf = malloc(len);
    if (!buf) {
        fail("malloc", 0);
        return;
    }
    if (!GetLogicalProcessorInformationEx(
            RelationAll, (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)buf, &len)) {
        fail("GetLogicalProcessorInformationEx", GetLastError());
        free(buf);
        return;
    }

    unsigned cores = 0, smt_cores = 0, packages = 0;
    for (DWORD off = 0; off < len;) {
        PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX p =
            (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)(buf + off);
        if (p->Relationship == RelationProcessorCore) {
            PROCESSOR_RELATIONSHIP *c = &p->Processor;
            unsigned smt = (c->Flags & LTP_PC_SMT) ? 1 : 0;
            /* EfficiencyClass is the byte after Flags. Older MinGW headers
             * call it Reserved[0], so read it by offset to build on both. */
            unsigned eff = ((const BYTE *)c)[offsetof(PROCESSOR_RELATIONSHIP, Flags) + 1];
            printf("core %u: smt=%u efficiency_class=%u logical=", cores, smt,
                   eff);
            for (WORD g = 0; g < c->GroupCount; g++)
                print_mask(c->GroupMask[g].Group, c->GroupMask[g].Mask);
            printf("\n");
            cores++;
            smt_cores += smt;
        } else if (p->Relationship == RelationProcessorPackage) {
            packages++;
        } else if (p->Relationship == RelationCache) {
            CACHE_RELATIONSHIP *k = &p->Cache;
            const char *t = k->Type == CacheUnified ? "unified"
                          : k->Type == CacheInstruction ? "instruction"
                          : k->Type == CacheData ? "data" : "trace";
            printf("cache: level=L%u type=%s size_bytes=%lu line_bytes=%u "
                   "assoc=%u shared_by=",
                   (unsigned)k->Level, t, (unsigned long)k->CacheSize,
                   (unsigned)k->LineSize, (unsigned)k->Associativity);
            print_mask(k->GroupMask.Group, k->GroupMask.Mask);
            printf("\n");
        } else if (p->Relationship == RelationNumaNode) {
            printf("numa_node: %lu\n", (unsigned long)p->NumaNode.NodeNumber);
        }
        off += p->Size;
    }
    printf("packages: %u\n", packages);
    printf("physical_cores: %u\n", cores);
    printf("cores_with_smt: %u\n", smt_cores);
    free(buf);
}

/* ------------------------------------------------------------------ */
/* Memory, pages, timer                                                */
/* ------------------------------------------------------------------ */

static void probe_memory(void)
{
    printf("[memory]\n");
    MEMORYSTATUSEX ms;
    ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms)) {
        printf("total_phys_bytes: %llu\n", (unsigned long long)ms.ullTotalPhys);
        printf("avail_phys_bytes_at_capture: %llu\n",
               (unsigned long long)ms.ullAvailPhys);
    } else {
        fail("GlobalMemoryStatusEx", GetLastError());
    }
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    printf("page_size_bytes: %lu\n", (unsigned long)si.dwPageSize);
    printf("allocation_granularity_bytes: %lu\n",
           (unsigned long)si.dwAllocationGranularity);
    printf("large_page_minimum_bytes: %llu\n",
           (unsigned long long)GetLargePageMinimum());

    LARGE_INTEGER f;
    if (QueryPerformanceFrequency(&f))
        printf("qpc_frequency_hz: %lld\n", (long long)f.QuadPart);
    else
        fail("QueryPerformanceFrequency", GetLastError());
}

/* ------------------------------------------------------------------ */
/* Privileges and the large-page smoke test                           */
/* ------------------------------------------------------------------ */

static void probe_privileges(void)
{
    printf("[privileges]\n");
    HANDLE tok;
    if (!OpenProcessToken(GetCurrentProcess(),
                          TOKEN_QUERY | TOKEN_ADJUST_PRIVILEGES, &tok)) {
        fail("OpenProcessToken", GetLastError());
        return;
    }

    TOKEN_ELEVATION el;
    DWORD got = 0;
    if (GetTokenInformation(tok, TokenElevation, &el, sizeof(el), &got))
        printf("process_elevated: %lu\n", (unsigned long)el.TokenIsElevated);
    else
        fail("GetTokenInformation(TokenElevation)", GetLastError());

    LUID lock_luid;
    if (!LookupPrivilegeValueA(NULL, "SeLockMemoryPrivilege", &lock_luid)) {
        fail("LookupPrivilegeValue(SeLockMemoryPrivilege)", GetLastError());
        CloseHandle(tok);
        return;
    }

    got = 0;
    GetTokenInformation(tok, TokenPrivileges, NULL, 0, &got);
    TOKEN_PRIVILEGES *tp = malloc(got);
    int held = 0;
    if (tp && GetTokenInformation(tok, TokenPrivileges, tp, got, &got)) {
        for (DWORD i = 0; i < tp->PrivilegeCount; i++) {
            if (tp->Privileges[i].Luid.LowPart == lock_luid.LowPart &&
                tp->Privileges[i].Luid.HighPart == lock_luid.HighPart)
                held = 1;
        }
    } else {
        fail("GetTokenInformation(TokenPrivileges)", GetLastError());
    }
    free(tp);
    printf("lock_memory_privilege_in_token: %d\n", held);

    /* Try to enable it. AdjustTokenPrivileges "succeeds" with
     * ERROR_NOT_ALL_ASSIGNED when the privilege is absent, so check both. */
    TOKEN_PRIVILEGES want;
    want.PrivilegeCount = 1;
    want.Privileges[0].Luid = lock_luid;
    want.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    BOOL ok = AdjustTokenPrivileges(tok, FALSE, &want, 0, NULL, NULL);
    DWORD err = GetLastError();
    int enabled = ok && err == ERROR_SUCCESS;
    printf("lock_memory_privilege_enabled: %d\n", enabled);
    CloseHandle(tok);

    /* Large-page smoke test: one page, verified, then freed. */
    SIZE_T lp = GetLargePageMinimum();
    if (lp == 0) {
        printf("large_page_test: SKIPPED (no large-page support reported)\n");
        return;
    }
    if (!enabled) {
        printf("large_page_test: SKIPPED (privilege not enabled; grant "
               "'Lock pages in memory' and run elevated)\n");
        return;
    }
    void *p = VirtualAlloc(NULL, lp, MEM_RESERVE | MEM_COMMIT | MEM_LARGE_PAGES,
                           PAGE_READWRITE);
    if (!p) {
        printf("large_page_test: ALLOC_FAILED (GetLastError=%lu)\n",
               (unsigned long)GetLastError());
        return;
    }
    memset(p, 1, lp);
    PSAPI_WORKING_SET_EX_INFORMATION wsi;
    memset(&wsi, 0, sizeof(wsi));
    wsi.VirtualAddress = p;
    if (QueryWorkingSetEx(GetCurrentProcess(), &wsi, sizeof(wsi))) {
        printf("large_page_test: %s (valid=%u large_page=%u)\n",
               (wsi.VirtualAttributes.Valid && wsi.VirtualAttributes.LargePage)
                   ? "PASS" : "NOT_LARGE",
               (unsigned)wsi.VirtualAttributes.Valid,
               (unsigned)wsi.VirtualAttributes.LargePage);
    } else {
        fail("QueryWorkingSetEx", GetLastError());
    }
    VirtualFree(p, 0, MEM_RELEASE);
}

int main(void)
{
    setvbuf(stdout, NULL, _IOFBF, 1 << 16);
    probe_cpuid();
    probe_topology();
    probe_memory();
    probe_privileges();
    printf("[probe]\nprobe_failures: %d\n", g_failures);
    fflush(stdout);
    return g_failures ? 1 : 0;
}
