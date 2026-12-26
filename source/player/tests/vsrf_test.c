/* Run in a writable scratch folder. Exercises the public API against a second
 * Windows mapping that follows VIper's VSRF v1 read contract. No game needed. */
#include "../vsrf.h"
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

enum { FRAME = 960 * 540 * 4, SLOT = (FRAME + 4095) & ~4095, TOTAL = 4096 + 3 * SLOT };
static uint8_t pixels[FRAME];
static uint8_t *map;
static unsigned published;
static int check(int pass, int line) {
    if (!pass) fwprintf(stderr, L"Failure at line %d, Windows status %lu, TV error %ls\n",
                       line, GetLastError(), tv_error());
    return !pass;
}
#define REQUIRE(c) do { if (check(!!(c), __LINE__)) return 1; } while (0)

static LONG word(size_t at) {
    return InterlockedCompareExchange((volatile LONG *)(map + at), 0, 0);
}
static void field(size_t at, LONG x) { InterlockedExchange((volatile LONG *)(map + at), x); }
static LONG64 wide_word(size_t at) {
    return InterlockedCompareExchange64((volatile LONG64 *)(map + at), 0, 0);
}
static void heartbeat(LONG64 x) { InterlockedExchange64((volatile LONG64 *)(map + 160), x); }

/* One consumer swap. Use the same wire offsets as the Rust reader. */
static uint8_t *read_new(void) {
    if (!(word(128) & 4)) return NULL;
    LONG index = InterlockedExchange((volatile LONG *)(map + 128), word(136)) & 3;
    if (index == 3) return NULL;
    field(136, index);
    const int meta = 32 + index * 32;
    if (word(meta) != 960 || word(meta + 4) != 540 ||
        wide_word(meta + 24) != published || wide_word(184) != published) return NULL;
    return map + 4096 + index * SLOT;
}
static int write_pattern(void) {
    ++published;
    for (size_t i = 0; i < FRAME; i += 4) {
        pixels[i] = (uint8_t)published;
        pixels[i+1] = (uint8_t)(i / 3840);
        pixels[i+2] = (uint8_t)(i / 4);
        pixels[i+3] = 255;
    }
    return tv_publish(pixels);
}

int main(void) {
    wchar_t cwd[2048], folder[2304], path[2400];
    DWORD length = GetCurrentDirectoryW(_countof(cwd), cwd);
    REQUIRE(length && length < _countof(cwd));
    REQUIRE(swprintf(folder, _countof(folder), L"%ls\\vsrf-\u6d4b\u8bd5-%lu-%llu",
                     cwd, GetCurrentProcessId(), GetTickCount64()) > 0);
    REQUIRE(swprintf(path, _countof(path), L"%ls\\tv_surface.shm", folder) > 0);
    REQUIRE(CreateDirectoryW(folder, NULL));
    REQUIRE(!tv_connected() && !tv_focused() && !tv_set_option(0,2) && !tv_publish(pixels));
    REQUIRE(!tv_open(NULL) && !tv_open(L"") && !tv_open(L"relative"));
    REQUIRE(tv_open(folder));
    REQUIRE(!tv_open(folder) && !tv_publish(NULL));
    REQUIRE(!tv_connected() && !tv_focused());

    WIN32_FILE_ATTRIBUTE_DATA attrs;
    REQUIRE(GetFileAttributesExW(path, GetFileExInfoStandard, &attrs));
    REQUIRE(attrs.nFileSizeLow == TOTAL && !attrs.nFileSizeHigh);
    /* VIper's file_stamp uses FindFirstFileW before opening the mapping. */
    WIN32_FIND_DATAW find_data;
    HANDLE search = FindFirstFileW(path, &find_data);
    REQUIRE(search != INVALID_HANDLE_VALUE && FindClose(search));
    REQUIRE(find_data.nFileSizeLow == TOTAL && !find_data.nFileSizeHigh);
    HANDLE f = CreateFileW(path, GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    REQUIRE(f != INVALID_HANDLE_VALUE);
    HANDLE mapping = CreateFileMappingW(f, NULL, PAGE_READWRITE, 0, 0, NULL);
    REQUIRE(mapping);
    map = MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, 0);
    REQUIRE(map);
    REQUIRE(!memcmp(map, "VSRF", 4) && word(4) == 1 && wide_word(8) == TOTAL);
    REQUIRE(word(16) == 960 && word(20) == 540 && wide_word(24) == 4096);
    REQUIRE(word(140) == 1 && (DWORD)word(144) == GetCurrentProcessId());
    REQUIRE(word(192) == 0x36584c50 && !memcmp(map + 192, "PLX6", 4));
    REQUIRE(!tv_set_option(0,2) && !word(300));
    REQUIRE(!tv_reader_seen());
    REQUIRE(!read_new());
    REQUIRE(write_pattern());
    uint8_t *front = read_new();
    REQUIRE(front && !memcmp(front, pixels, FRAME));
    REQUIRE(!read_new());

    /* Skipped consumer polls must discard old frames without recycling the front. */
    for (unsigned n = 0; n < 32; ++n) {
        const uint8_t saved = front[0];
        for (unsigned k = 0; k < 1 + n % 4; ++k) {
            REQUIRE(write_pattern());
            REQUIRE(front[0] == saved && front[FRAME - 4] == saved);
        }
        front = read_new();
        REQUIRE(front && !memcmp(front, pixels, FRAME));
    }
    REQUIRE(!tv_reader_seen() && word(192) == 0x36584c50);
    heartbeat(17);
    REQUIRE(tv_reader_seen() && !tv_connected() && !tv_focused());
    heartbeat(0);
    REQUIRE(!tv_connected() && tv_reader_seen());
    field(176, 1);
    heartbeat(42);
    REQUIRE(tv_connected() && !tv_focused());
    REQUIRE(!tv_set_option(0,2) && !word(300));
    field(180, 1);
    REQUIRE(tv_focused());
    uint32_t game=0;
    REQUIRE(!tv_panel_bounds(&game));
    field(196,9876);
    InterlockedExchange64((volatile LONG64 *)(map+200),0xa666410020002000ULL);
    REQUIRE(tv_panel_bounds(&game)==0xa666410020002000ULL && game==9876);
    tv_count_video(1,1,1);
    tv_count_video(1,1,0);
    tv_count_video(1,0,1);
    REQUIRE(!tv_set_option(0,2) && !word(300));
    field(240,0x31565450);
    REQUIRE(!tv_set_option(13,1) && !tv_set_option(0,-1) && !tv_set_option(0,6));
    REQUIRE(tv_set_option(0,2) && tv_set_option(0,2) && word(300)==3);
    REQUIRE(InterlockedCompareExchange((volatile LONG *)(map+300),0,3)==3);
    REQUIRE(!word(300));
    REQUIRE(tv_set_option(0,2) && word(300)==3);
    field(300,0);
    REQUIRE(word(208)==1 && word(212)==2 && word(216)==1);
    field(180,0);
    REQUIRE(!tv_panel_bounds(&game) && !game);
    field(180,1);
    heartbeat(43);
    REQUIRE(tv_panel_bounds(&game));
    Sleep(550);
    REQUIRE(!tv_focused() && tv_connected());
    REQUIRE(!tv_set_option(0,2) && !word(300));
    Sleep(2550);
    REQUIRE(!tv_connected() && tv_reader_seen());
    REQUIRE(!tv_panel_bounds(&game) && !game);
    heartbeat(404040404040LL);
    REQUIRE(tv_focused() && tv_connected());
    field(176, 0);
    REQUIRE(!tv_connected() && !tv_focused());
    REQUIRE(!tv_set_option(0,2) && !word(300));
    field(176, 1);
    REQUIRE(tv_set_option(0,2) && word(300)==3);
    field(128, 3);
    REQUIRE(!write_pattern() && !tv_publish(pixels) && !tv_connected());
    REQUIRE(!word(300) && !tv_set_option(0,2));
    field(300,1);
    tv_close();
    REQUIRE(!word(300) && !tv_set_option(0,2));
    REQUIRE(!tv_reader_seen());
    REQUIRE(!word(140) && !word(144) && !wide_word(152));
    REQUIRE(!tv_open(folder));
    REQUIRE(UnmapViewOfFile(map) && CloseHandle(mapping) && CloseHandle(f));
    REQUIRE(GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES);
    REQUIRE(tv_open(folder));
    REQUIRE(!tv_reader_seen());
    tv_close();
    tv_close();

    /* Refuse an existing file, even when it is small and writable. */
    f = CreateFileW(path, GENERIC_READ | GENERIC_WRITE | DELETE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, CREATE_NEW,
        FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, NULL);
    REQUIRE(f != INVALID_HANDLE_VALUE);
    DWORD count = 0;
    REQUIRE(WriteFile(f, "KEEP", 4, &count, NULL) && count == 4);
    REQUIRE(!tv_open(folder) && wcslen(tv_error()));
    tv_close();
    REQUIRE(GetFileSize(f, NULL) == 4 && SetFilePointer(f, 0, NULL, FILE_BEGIN) == 0);
    REQUIRE(ReadFile(f, pixels, 4, &count, NULL) && count == 4 && !memcmp(pixels, "KEEP", 4));
    REQUIRE(CloseHandle(f));
    REQUIRE(RemoveDirectoryW(folder));
    puts("VSRF tests passed: PLX6 tag, reader latch, mapping, pixels, skipped polls, focus, settings request, timeout, cleanup, collision.");
    return 0;
}
