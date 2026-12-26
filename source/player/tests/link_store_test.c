// Synthetic current-user DPAPI tests. Run in a scratch directory.
#include "link_store.h"
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

#define CHECK(cond) do { if (!(cond)) { \
    fprintf(stderr, "link_store_test failed at line %d (Win32 %lu)\n", __LINE__, GetLastError()); \
    return 1; \
} } while (0)

static int contains(const BYTE *bytes, DWORD count, const char *text) {
    size_t n = strlen(text);
    for (size_t i = 0; i + n <= count; ++i)
        if (!memcmp(bytes + i, text, n)) return 1;
    return 0;
}

int main(void) {
    const char *sample = "synthetic-token-abcxyz1234567890";
    const char *machine = "synthetic-machine-id_1234";
    wchar_t dir[80], path[100];
    CHECK(swprintf(dir, ARRAYSIZE(dir), L"link-test-%lu-%lu", GetCurrentProcessId(), GetTickCount()) > 0);
    CHECK(CreateDirectoryW(dir, NULL));
    CHECK(swprintf(path, ARRAYSIZE(path), L"%ls\\link.v1", dir) > 0);
    char token[2048], server[128];
    unsigned char profile[16] = {42}, loaded[16];
    memset(token, 'a', sizeof token);
    memset(server, 'b', sizeof server);
    CHECK(link_store_load(dir, token, server, loaded) == 0 && !token[0] && !server[0]);
    CHECK(link_store_clear(dir));
    CHECK(!link_store_save(NULL, sample, machine, profile));
    CHECK(!link_store_save(L"", sample, machine, profile));
    CHECK(link_store_save(dir, sample, "", profile));
    CHECK(link_store_load(dir, token, server, loaded) == 1 && !strcmp(token, sample) && !server[0]);
    CHECK(link_store_save(dir, sample, machine, profile));
    CHECK(!link_store_save(dir, "", machine, profile));
    CHECK(!link_store_save(dir, NULL, machine, profile));
    CHECK(!link_store_save(dir, sample, NULL, profile));
    CHECK(!link_store_save(dir, "bad\r\nheader", machine, profile));
    CHECK(!link_store_save(dir, "two words", machine, profile));
    CHECK(!link_store_save(dir, sample, "http://server", profile));
    CHECK(!link_store_save(dir, sample, "id\tname", profile));
    memset(token, 'x', sizeof token);
    memset(server, 'y', sizeof server);
    CHECK(!link_store_save(dir, token, machine, profile));
    CHECK(!link_store_save(dir, sample, server, profile));
    CHECK(link_store_load(dir, token, server, loaded) == 1);
    CHECK(!strcmp(token, sample) && !strcmp(server, machine));
    CHECK(!memcmp(profile, loaded, sizeof profile));

    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    CHECK(f != INVALID_HANDLE_VALUE);
    BYTE data[16388];
    DWORD count;
    CHECK(ReadFile(f, data, sizeof data, &count, NULL) && count > 16);
    CHECK(!contains(data, count, sample) && !contains(data, count, machine));
    // Deny replacement. The original link must still work after the failed write.
    CHECK(!link_store_save(dir, "another-synthetic-token", machine, profile));
    CHECK(CloseHandle(f));
    CHECK(link_store_load(dir, token, server, loaded) == 1 && !strcmp(token, sample));

    data[count / 2] ^= 0x80;
    DWORD n;
    f = CreateFileW(path, GENERIC_WRITE, 0, NULL, TRUNCATE_EXISTING, 0, NULL);
    CHECK(f != INVALID_HANDLE_VALUE);
    CHECK(WriteFile(f, data, count, &n, NULL) && n == count && CloseHandle(f));
    CHECK(link_store_load(dir, token, server, loaded) == -1 && !token[0] && !server[0]);
    f = CreateFileW(path, GENERIC_WRITE, 0, NULL, TRUNCATE_EXISTING, 0, NULL);
    CHECK(f != INVALID_HANDLE_VALUE);
    CHECK(WriteFile(f, data, 7, &n, NULL) && n == 7 && CloseHandle(f));
    CHECK(link_store_load(dir, token, server, loaded) == -1 && !token[0] && !server[0]);
    CHECK(link_store_clear(dir));
    memset(token, 'a', sizeof token - 1);
    memset(server, 'b', sizeof server - 1);
    token[2047] = server[127] = 0;
    CHECK(link_store_save(dir, token, server, profile));
    CHECK(link_store_load(dir, token, server, loaded) == 1 && strlen(token) == 2047 && strlen(server) == 127);
    CHECK(link_store_clear(dir) && link_store_clear(dir));
    CHECK(link_store_load(dir, token, server, loaded) == 0 && !token[0] && !server[0]);
    CHECK(RemoveDirectoryW(dir));
    puts("link_store_test passed");
    return 0;
}
