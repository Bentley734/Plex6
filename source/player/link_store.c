// Current-user DPAPI account-link storage for Plex6. GPL-3.0-or-later.
#include "link_store.h"
#include <windows.h>
#include <wincrypt.h>
#include <string.h>
#include <wchar.h>

enum { MAX_BLOB = 16384 };
struct link_record {
    char format[8];
    char token[2048];
    char server[128];
    unsigned char profile[16];
};

static int link_path(wchar_t path[MAX_PATH], const wchar_t *dir) {
    static const wchar_t leaf[] = L"link.v1";
    if (!dir || !*dir) return 0;
    size_t n = 0;
    while (n < MAX_PATH && dir[n]) ++n;
    if (n + 1 + ARRAYSIZE(leaf) > MAX_PATH) return 0;
    memcpy(path, dir, n * sizeof *dir);
    if (path[n-1] != L'\\' && path[n-1] != L'/') path[n++] = L'\\';
    memcpy(path + n, leaf, sizeof leaf);
    return 1;
}

static int missing(DWORD err) {
    return err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND;
}

static void discard(DATA_BLOB *blob) {
    if (!blob->pbData) return;
    SecureZeroMemory(blob->pbData, blob->cbData);
    LocalFree(blob->pbData);
}

// Copy a bounded, nonempty HTTP token or a possibly empty Plex machine ID.
static int field(char *dst, const char *src, size_t cap, int server) {
    if (!src) return 0;
    for (size_t i = 0; i < cap; ++i) {
        unsigned char c = (unsigned char)src[i];
        if (!c) return i > 0 || server;
        if (c < 33 || c > 126) return 0;
        if (server && !(c >= '0' && c <= '9') && !(c >= 'A' && c <= 'Z') &&
            !(c >= 'a' && c <= 'z') && c != '-' && c != '_' && c != '.') return 0;
        dst[i] = (char)c;
    }
    return 0;
}

// Only encrypted bytes reach the temporary file. CREATE_NEW prevents reuse of
// stale files and the same-directory rename leaves the last good link intact.
static int replace_blob(const wchar_t *path, const DATA_BLOB *blob) {
    static volatile LONG serial;
    wchar_t tmp[MAX_PATH];
    HANDLE f = INVALID_HANDLE_VALUE;
    for (int i = 0; i < 8; ++i) {
        int n = swprintf(tmp, ARRAYSIZE(tmp), L"%ls.%08lx-%08lx.tmp", path,
                         GetCurrentProcessId(), (DWORD)InterlockedIncrement(&serial));
        if (n < 0 || (size_t)n >= ARRAYSIZE(tmp)) return 0;
        f = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f != INVALID_HANDLE_VALUE) break;
        if (GetLastError() != ERROR_FILE_EXISTS) return 0;
    }
    if (f == INVALID_HANDLE_VALUE) return 0;
    DWORD n;
    int ok = WriteFile(f, &blob->cbData, sizeof(DWORD), &n, NULL) && n == sizeof(DWORD) &&
             WriteFile(f, blob->pbData, blob->cbData, &n, NULL) && n == blob->cbData &&
             FlushFileBuffers(f);
    if (!CloseHandle(f)) ok = 0;
    if (ok && MoveFileExW(tmp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return 1;
    DeleteFileW(tmp);
    return 0;
}

int link_store_save(const wchar_t *dir, const char *token, const char *server_id, const unsigned char profile[16]) {
    wchar_t path[MAX_PATH];
    if (!profile || !link_path(path, dir)) return 0;
    struct link_record rec = { .format = "NETSLK1" };
    memcpy(rec.profile, profile, sizeof rec.profile);
    DATA_BLOB raw = {sizeof rec, (BYTE *)&rec}, sealed = {0};
    int ok = field(rec.token, token, sizeof rec.token, 0) &&
             field(rec.server, server_id, sizeof rec.server, 1) &&
             CryptProtectData(&raw, NULL, NULL, NULL, NULL, CRYPTPROTECT_UI_FORBIDDEN, &sealed);
    SecureZeroMemory(&rec, sizeof rec);
    ok = ok && sealed.cbData > 0 && sealed.cbData <= MAX_BLOB && replace_blob(path, &sealed);
    discard(&sealed);
    return ok;
}

int link_store_load(const wchar_t *dir, char token[2048], char server_id[128], unsigned char profile[16]) {
    wchar_t path[MAX_PATH];
    if (token) SecureZeroMemory(token, 2048);
    if (server_id) SecureZeroMemory(server_id, 128);
    if (profile) SecureZeroMemory(profile, 16);
    if (!profile || !token || !server_id || !link_path(path, dir)) return -1;
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (f == INVALID_HANDLE_VALUE) return missing(GetLastError()) ? 0 : -1;
    BY_HANDLE_FILE_INFORMATION info;
    BYTE bytes[MAX_BLOB];
    DATA_BLOB sealed = {0, bytes}, raw = {0};
    DWORD n;
    int ok = GetFileInformationByHandle(f, &info) &&
             !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) &&
             !info.nFileSizeHigh && info.nFileSizeLow > sizeof(DWORD) &&
             ReadFile(f, &sealed.cbData, sizeof(DWORD), &n, NULL) && n == sizeof(DWORD) &&
             sealed.cbData == info.nFileSizeLow - sizeof(DWORD) && sealed.cbData <= MAX_BLOB &&
             ReadFile(f, bytes, sealed.cbData, &n, NULL) && n == sealed.cbData;
    CloseHandle(f);
    ok = ok && CryptUnprotectData(&sealed, NULL, NULL, NULL, NULL,
                                   CRYPTPROTECT_UI_FORBIDDEN, &raw) && raw.cbData == sizeof(struct link_record);
    SecureZeroMemory(bytes, sizeof bytes);
    if (ok) {
        const struct link_record *rec = (const struct link_record *)raw.pbData;
        ok = !memcmp(rec->format, "NETSLK1", sizeof rec->format) &&
             field(token, rec->token, 2048, 0) && field(server_id, rec->server, 128, 1) &&
             !memcmp(token, rec->token, 2048) && !memcmp(server_id, rec->server, 128);
        if (ok) memcpy(profile, rec->profile, sizeof rec->profile);
    }
    discard(&raw);
    if (ok) return 1;
    SecureZeroMemory(token, 2048);
    SecureZeroMemory(server_id, 128);
    return -1;
}

int link_store_clear(const wchar_t *dir) {
    wchar_t path[MAX_PATH];
    return link_path(path, dir) && (DeleteFileW(path) || missing(GetLastError()));
}
