/*
 * lp_holder.c - reserve 2 MiB pages at boot and hold them for a1bench.
 *
 * Windows can only build a 2 MiB page from 2 MiB of free, contiguous
 * physical memory. On the 8 GB test laptop that is gone within minutes of
 * boot (error 1450 even for one page, 9 minutes after a restart), which is
 * why Microsoft's large-page documentation advises allocating large pages
 * at startup. This tool does that: started at boot by Task Scheduler
 * (scripts/install_lp_holder.ps1), it creates one named, committed,
 * large-page section and keeps it until it is stopped. a1bench (through
 * plat_alloc) maps that section and hands out slices of it; every page is
 * still checked with QueryWorkingSetEx before use (rule 5).
 *
 *   lp_holder --mib M [--name NAME] [--status FILE]
 *
 * NAME defaults to Global\A1LargePagePool (visible from every session; a
 * Global name needs SeCreateGlobalPrivilege, which SYSTEM has). The section
 * is readable and writable by authenticated users so the non-elevated
 * benchmark can map it. FILE gets one line: "OK ..." or "FAIL ...", with the
 * time since boot. Exit: never returns on success; 1 on failure; 2 on bad
 * arguments.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <sddl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DEFAULT_NAME "Global\\A1LargePagePool"

static char line[512];

static void status(const char *file)
{
    fprintf(stderr, "lp_holder: %s\n", line);
    if (!file)
        return;
    FILE *f = fopen(file, "wb");
    if (f) {
        fprintf(f, "%s uptime_s=%llu\n", line, (unsigned long long)(GetTickCount64() / 1000));
        fclose(f);
    }
}

static int enable_lock_memory(void)
{
    HANDLE tok;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &tok))
        return 1;
    TOKEN_PRIVILEGES tp;
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    if (!LookupPrivilegeValueA(NULL, "SeLockMemoryPrivilege", &tp.Privileges[0].Luid)) {
        CloseHandle(tok);
        return 1;
    }
    BOOL ok = AdjustTokenPrivileges(tok, FALSE, &tp, 0, NULL, NULL);
    DWORD err = GetLastError();
    CloseHandle(tok);
    return !ok || err != ERROR_SUCCESS;
}

int main(int argc, char **argv)
{
    unsigned long long mib = 0;
    const char *name = DEFAULT_NAME, *file = NULL;
    for (int i = 1; i < argc; i += 2) {
        if (i + 1 >= argc) {
            fprintf(stderr, "usage: lp_holder --mib M [--name NAME] [--status FILE]\n");
            return 2;
        }
        if (!strcmp(argv[i], "--mib")) {
            char *end;
            mib = strtoull(argv[i + 1], &end, 10);
            if (*end || mib < 2 || mib > 65536 || mib % 2) {
                fprintf(stderr, "lp_holder: --mib must be an even number from 2 to 65536\n");
                return 2;
            }
        } else if (!strcmp(argv[i], "--name")) {
            name = argv[i + 1];
        } else if (!strcmp(argv[i], "--status")) {
            file = argv[i + 1];
        } else {
            fprintf(stderr, "lp_holder: unknown option %s\n", argv[i]);
            return 2;
        }
    }
    if (!mib) {
        fprintf(stderr, "usage: lp_holder --mib M [--name NAME] [--status FILE]\n");
        return 2;
    }
    if (GetLargePageMinimum() != ((SIZE_T)2 << 20)) {
        snprintf(line, sizeof line, "FAIL %s large page size is %llu, expected 2 MiB", name,
               (unsigned long long)GetLargePageMinimum());
        status(file);
        return 1;
    }
    if (enable_lock_memory()) {
        snprintf(line, sizeof line, "FAIL %s cannot enable SeLockMemoryPrivilege (%lu)", name,
               (unsigned long)GetLastError());
        status(file);
        return 1;
    }
    /* SYSTEM and administrators: full access; authenticated users: map
     * for read and write. */
    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, FALSE};
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorA(
            "D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GRGW;;;AU)", SDDL_REVISION_1,
            &sa.lpSecurityDescriptor, NULL)) {
        snprintf(line, sizeof line, "FAIL %s security descriptor (%lu)", name, (unsigned long)GetLastError());
        status(file);
        return 1;
    }
    unsigned long long bytes = mib << 20;
    HANDLE h = CreateFileMappingA(INVALID_HANDLE_VALUE, &sa,
                                  PAGE_READWRITE | SEC_COMMIT | SEC_LARGE_PAGES,
                                  (DWORD)(bytes >> 32), (DWORD)bytes, name);
    DWORD err = GetLastError();
    LocalFree(sa.lpSecurityDescriptor);
    if (!h) {
        snprintf(line, sizeof line, "FAIL %s CreateFileMapping %llu MiB, GetLastError=%lu", name, mib,
               (unsigned long)err);
        status(file);
        return 1;
    }
    if (err == ERROR_ALREADY_EXISTS) {
        CloseHandle(h);
        snprintf(line, sizeof line, "FAIL %s already exists (another holder runs)", name);
        status(file);
        return 1;
    }
    snprintf(line, sizeof line, "OK %s holding %llu MiB of 2 MiB pages", name, mib);
        status(file);
    for (;;)
        Sleep(INFINITE);
}
