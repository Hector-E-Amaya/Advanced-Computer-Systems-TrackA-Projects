/*
 * grant_lock_pages.c - one-time setup for A1's large-page experiments.
 *
 * Windows only hands out large pages (VirtualAlloc with MEM_LARGE_PAGES)
 * to accounts that hold the "Lock pages in memory" user right
 * (SeLockMemoryPrivilege). Windows 11 Home has no policy editor to grant
 * it, so this tool calls the same LSA API the policy editor uses.
 *
 * Usage (from an elevated "Run as administrator" Git Bash):
 *   grant_lock_pages.exe --check     show whether the current user holds it
 *   grant_lock_pages.exe --grant     grant it to the current user
 *   grant_lock_pages.exe --revoke    remove it again (undo)
 *
 * After --grant or --revoke, sign out of Windows and back in: the right is
 * read into the logon token only at sign-in. (On Hector's laptop the right
 * was then present and could be enabled in a NON-elevated process too; an
 * earlier version of this comment wrongly said benchmarks must run elevated.)
 *
 * The account changed is the one this process runs as, and its name is
 * printed first so it can be checked. Exit status: 0 on success, 1 on
 * any failure, 2 on bad usage.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <ntsecapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#ifndef STATUS_SUCCESS
#define STATUS_SUCCESS ((NTSTATUS)0x00000000L)
#endif
#ifndef STATUS_OBJECT_NAME_NOT_FOUND
#define STATUS_OBJECT_NAME_NOT_FOUND ((NTSTATUS)0xC0000034L)
#endif

static const wchar_t RIGHT[] = L"SeLockMemoryPrivilege";

static void lsa_error(const char *what, NTSTATUS st)
{
    ULONG err = LsaNtStatusToWinError(st);
    fprintf(stderr, "FAIL: %s (NTSTATUS 0x%08lx, Win32 error %lu)%s\n", what,
            (unsigned long)st, (unsigned long)err,
            err == ERROR_ACCESS_DENIED
                ? " - run Git Bash with \"Run as administrator\"" : "");
}

/* Returns a malloc'd TOKEN_USER for this process, or NULL. */
static TOKEN_USER *current_user(void)
{
    HANDLE tok;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) {
        fprintf(stderr, "FAIL: OpenProcessToken (error %lu)\n", GetLastError());
        return NULL;
    }
    DWORD len = 0;
    GetTokenInformation(tok, TokenUser, NULL, 0, &len);
    TOKEN_USER *tu = malloc(len);
    if (!tu || !GetTokenInformation(tok, TokenUser, tu, len, &len)) {
        fprintf(stderr, "FAIL: GetTokenInformation(TokenUser) (error %lu)\n",
                GetLastError());
        free(tu);
        tu = NULL;
    }
    CloseHandle(tok);
    return tu;
}

static int is_elevated(void)
{
    HANDLE tok;
    TOKEN_ELEVATION el = {0};
    DWORD len = 0;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) {
        GetTokenInformation(tok, TokenElevation, &el, sizeof(el), &len);
        CloseHandle(tok);
    }
    return el.TokenIsElevated != 0;
}

/* 1 = holds the right, 0 = does not, -1 = could not tell. */
static int holds_right(LSA_HANDLE pol, PSID sid)
{
    PLSA_UNICODE_STRING rights = NULL;
    ULONG count = 0;
    NTSTATUS st = LsaEnumerateAccountRights(pol, sid, &rights, &count);
    if (st == STATUS_OBJECT_NAME_NOT_FOUND)
        return 0; /* the account holds no rights at all */
    if (st != STATUS_SUCCESS) {
        lsa_error("LsaEnumerateAccountRights", st);
        return -1;
    }
    int found = 0;
    size_t want = wcslen(RIGHT);
    for (ULONG i = 0; i < count; i++) {
        if (rights[i].Length / sizeof(WCHAR) == want &&
            wcsncmp(rights[i].Buffer, RIGHT, want) == 0)
            found = 1;
    }
    LsaFreeMemory(rights);
    return found;
}

int main(int argc, char **argv)
{
    enum { CHECK, GRANT, REVOKE } mode;
    if (argc != 2) goto usage;
    if (strcmp(argv[1], "--check") == 0) mode = CHECK;
    else if (strcmp(argv[1], "--grant") == 0) mode = GRANT;
    else if (strcmp(argv[1], "--revoke") == 0) mode = REVOKE;
    else goto usage;

    TOKEN_USER *tu = current_user();
    if (!tu) return 1;
    PSID sid = tu->User.Sid;

    char name[256], domain[256];
    DWORD nlen = sizeof(name), dlen = sizeof(domain);
    SID_NAME_USE use;
    if (LookupAccountSidA(NULL, sid, name, &nlen, domain, &dlen, &use))
        printf("account: %s\\%s\n", domain, name);
    else
        printf("account: (name lookup failed, error %lu)\n", GetLastError());
    printf("process_elevated: %d\n", is_elevated());

    LSA_OBJECT_ATTRIBUTES attrs;
    memset(&attrs, 0, sizeof(attrs));
    ACCESS_MASK access = POLICY_LOOKUP_NAMES;
    if (mode != CHECK) access |= POLICY_CREATE_ACCOUNT;
    LSA_HANDLE pol;
    NTSTATUS st = LsaOpenPolicy(NULL, &attrs, access, &pol);
    if (st != STATUS_SUCCESS) {
        lsa_error("LsaOpenPolicy", st);
        free(tu);
        return 1;
    }

    int rc = 0;
    int before = holds_right(pol, sid);
    printf("holds_lock_pages_right: %s\n",
           before < 0 ? "unknown" : before ? "yes" : "no");

    if (mode != CHECK && before >= 0) {
        LSA_UNICODE_STRING r;
        r.Buffer = (PWSTR)RIGHT;
        r.Length = (USHORT)(wcslen(RIGHT) * sizeof(WCHAR));
        r.MaximumLength = r.Length + sizeof(WCHAR);
        if (mode == GRANT && !before)
            st = LsaAddAccountRights(pol, sid, &r, 1);
        else if (mode == REVOKE && before)
            st = LsaRemoveAccountRights(pol, sid, FALSE, &r, 1);
        else
            st = STATUS_SUCCESS; /* already in the wanted state */
        if (st != STATUS_SUCCESS) {
            lsa_error(mode == GRANT ? "LsaAddAccountRights"
                                    : "LsaRemoveAccountRights", st);
            rc = 1;
        } else {
            int after = holds_right(pol, sid);
            int want = (mode == GRANT);
            if (after != want) {
                fprintf(stderr, "FAIL: right is %s after the change\n",
                        after < 0 ? "unknown" : after ? "held" : "not held");
                rc = 1;
            } else {
                printf("PASS: right %s. Sign out of Windows and back in "
                       "for it to take effect.\n",
                       want ? (before ? "was already held" : "granted")
                            : (before ? "revoked" : "was not held"));
            }
        }
    } else if (before < 0) {
        rc = 1;
    }

    LsaClose(pol);
    free(tu);
    return rc;

usage:
    fprintf(stderr, "usage: %s --check | --grant | --revoke\n", argv[0]);
    return 2;
}
