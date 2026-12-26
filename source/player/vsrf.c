/* Producer for the VIper In-Game TV v0.1.17 consumer.
 * Wire format: github.com/viper-mods/mod-in-game-tv/blob/96c1d5e/src/vsrf.rs
 * Liveness: github.com/viper-community/viper-mod-manager/blob/main/crates/viper-play/src/surface_host.rs
 * The producer never touches the game process. The only shared data is the VSRF file. */
#include "vsrf.h"
#include <windows.h>
#include <string.h>
#include <wchar.h>

enum {
    WIDTH = 960, HEIGHT = 540, IMAGE_BYTES = WIDTH * HEIGHT * 4,
    PAGE_BYTES = 4096, SLOT_BYTES = (IMAGE_BYTES + PAGE_BYTES - 1) & ~(PAGE_BYTES - 1),
    REGION_BYTES = PAGE_BYTES + 3 * SLOT_BYTES,
    META = 32, META_SIZE = 32, MIDDLE = 128, FRONT = 136,
    PRODUCER_STATE = 140, PRODUCER_PID = 144, PRODUCER_HEARTBEAT = 152,
    READER_HEARTBEAT = 160, VISIBLE = 176, FOCUS = 180, PUBLISHED = 184,
    PRODUCER_TAG = 192, GAME_PID = 196, PANEL_RECT = 200,
    PANEL_FRAMES = 208, VIDEO_FRAMES = 212, VIDEO_MODE = 216,
    TV_CAPS = 240, TV_ACTUAL = 244, TV_REQUEST = 300, TV_PROTOCOL = 0x31565450,
    DIRTY = 4, LIVE_MS = 3000, INPUT_MS = 500
};
_Static_assert(sizeof(void *) == 8 && sizeof(LONG) == 4, "Build for Win64");

static struct {
    HANDLE file, mapping;
    uint8_t *base;
    unsigned back;
    uint64_t sequence, last_heartbeat, seen_at;
    int fault, reader_seen;
} tv;
static const wchar_t *error_text = L"";

const wchar_t *tv_error(void) { return error_text; }
static int fail(const wchar_t *why) { error_text = why; return 0; }

/* Interlocked operations work across processes on the same mapped pages. All
 * fields are naturally aligned. Only the middle index changes ownership. */
static LONG swap32(size_t offset, LONG value) {
    return InterlockedExchange((volatile LONG *)(tv.base + offset), value);
}
static LONG read32(size_t offset) {
    return InterlockedCompareExchange((volatile LONG *)(tv.base + offset), 0, 0);
}
static uint64_t read64(size_t offset) {
    return (uint64_t)InterlockedCompareExchange64((volatile LONG64 *)(tv.base + offset), 0, 0);
}
static void write64(size_t offset, uint64_t value) {
    InterlockedExchange64((volatile LONG64 *)(tv.base + offset), (LONG64)value);
}
static void release_region(void) {
    if (tv.base) UnmapViewOfFile(tv.base);
    if (tv.mapping) CloseHandle(tv.mapping);
    if (tv.file && tv.file != INVALID_HANDLE_VALUE) CloseHandle(tv.file);
    memset(&tv, 0, sizeof tv);
}

int tv_open(const wchar_t *dir) {
    if (tv.base) return fail(L"The TV producer is already running.");
    if (!dir || !*dir) return fail(L"Select the folder of the running game host.");
    const int drive = ((dir[0] >= L'A' && dir[0] <= L'Z') ||
                       (dir[0] >= L'a' && dir[0] <= L'z')) &&
                      dir[1] == L':' && (dir[2] == L'\\' || dir[2] == L'/');
    if (!drive && !(dir[0] == L'\\' && dir[1] == L'\\'))
        return fail(L"Provide an absolute Windows folder path.");

    static const wchar_t name[] = L"tv_surface.shm";
    size_t n = wcslen(dir);
    if (n > 32767 - _countof(name)) return fail(L"The TV folder path is too long.");
    DWORD attributes = GetFileAttributesW(dir);
    if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY))
        return fail(L"The selected TV host folder is unavailable.");
    wchar_t *path = HeapAlloc(GetProcessHeap(), 0, (n + 1) * sizeof *path + sizeof name);
    if (!path) return fail(L"Not enough memory for the TV folder path.");
    memcpy(path, dir, n * sizeof *path);
    if (path[n-1] != L'\\' && path[n-1] != L'/') path[n++] = L'\\';
    memcpy(path + n, name, sizeof name);

    /* A new temporary file only. Windows removes this file after both endpoints
     * release it, including on abnormal termination. Never unlink by path. */
    tv.file = CreateFileW(path, GENERIC_READ | GENERIC_WRITE | DELETE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, CREATE_NEW,
        FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, NULL);
    DWORD status = GetLastError();
    HeapFree(GetProcessHeap(), 0, path);
    if (tv.file == INVALID_HANDLE_VALUE) {
        tv.file = NULL;
        if (status == ERROR_FILE_EXISTS || status == ERROR_ALREADY_EXISTS ||
            status == ERROR_SHARING_VIOLATION)
            return fail(L"tv_surface.shm already exists. Stop the game and other TV producers. "
                        L"If a stale file remains, move it aside before retrying.");
        return fail(L"Cannot create tv_surface.shm. Check folder permissions. If the previous "
                    L"TV session is still open, close the game and retry.");
    }
    tv.mapping = CreateFileMappingW(tv.file, NULL, PAGE_READWRITE, 0, REGION_BYTES, NULL);
    if (tv.mapping)
        tv.base = MapViewOfFile(tv.mapping, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, REGION_BYTES);
    if (!tv.base) {
        release_region();
        return fail(L"Windows could not map the TV frame buffers.");
    }
    memset(tv.base, 0, REGION_BYTES);
    swap32(4, 1);
    write64(8, REGION_BYTES);
    swap32(16, WIDTH);
    swap32(20, HEIGHT);
    write64(24, PAGE_BYTES);
    swap32(FRONT, 0);
    swap32(MIDDLE, 1);
    tv.back = 2;
    swap32(PRODUCER_PID, (LONG)GetCurrentProcessId());
    write64(PRODUCER_HEARTBEAT, GetTickCount64());
    swap32(PRODUCER_STATE, 1);
    swap32(PRODUCER_TAG, 0x36584c50); /* "PLX6" in the reserved header area. */
    swap32(0, 0x46525356); /* "VSRF" last so a concurrently opening reader sees a ready header. */
    error_text = L"";
    return 1;
}

static uint64_t reader_heartbeat(void) {
    uint64_t hb = read64(READER_HEARTBEAT);
    if (hb) tv.reader_seen = 1;
    return hb;
}
int tv_reader_seen(void) {
    if (tv.base && !tv.reader_seen) (void)reader_heartbeat();
    return tv.reader_seen;
}
static int active(uint64_t timeout_ms) {
    if (!tv.base || tv.fault) return 0;
    const uint64_t now = GetTickCount64();
    write64(PRODUCER_HEARTBEAT, now);
    const uint64_t hb = reader_heartbeat();
    /* VIper uses its own clock. Measure changes locally, never subtract the clocks. */
    if (hb != tv.last_heartbeat) {
        tv.last_heartbeat = hb;
        tv.seen_at = now;
    }
    return hb && now - tv.seen_at < timeout_ms && read32(VISIBLE) == 1;
}
int tv_connected(void) { return active(LIVE_MS); }
int tv_focused(void) { return active(INPUT_MS) && read32(FOCUS) == 1; }

#include "picture.h"
static int tv_options_ready(void) {
    return tv_focused() && read32(TV_CAPS)==TV_PROTOCOL;
}
int tv_read_options(int *values) {
    if (!tv_options_ready()) return 0;
    for (int i=0;i<TV_OPTION_COUNT;i++) {
        int pending=read32(TV_REQUEST+4*i);
        int v=pending>0 ? pending-1 : read32(TV_ACTUAL+4*i);
        values[i]=v>=tv_min[i] && v<=tv_max[i] ? v : tv_min[i];
    }
    return 1;
}
int tv_set_option(unsigned option, int value) {
    if (option>=TV_OPTION_COUNT || value<tv_min[option] || value>tv_max[option] || !tv_options_ready()) return 0;
    swap32(TV_REQUEST+4*option, value+1);
    if (tv_options_ready()) return 1;
    swap32(TV_REQUEST+4*option, 0);
    return 0;
}
static void clear_options(void) {
    for (int i=0;i<TV_OPTION_COUNT;i++) swap32(TV_REQUEST+4*i,0);
}

uint64_t tv_panel_bounds(uint32_t *game) {
    *game=0;
    // The receiver clock can be as slow as a few ticks per second. Its
    // immediate zero on focus loss takes precedence over this expiry.
    if (!active(950) || read32(FOCUS)!=1) return 0;
    uint64_t rect=read64(PANEL_RECT);
    if (rect) *game=(uint32_t)read32(GAME_PID);
    return *game?rect:0;
}

void tv_count_video(unsigned mode,int fresh,int presented) {
    if (!tv.base || tv.fault) return;
    if (fresh) InterlockedIncrement((volatile LONG *)(tv.base+VIDEO_FRAMES));
    if (fresh && presented) InterlockedIncrement((volatile LONG *)(tv.base+PANEL_FRAMES));
    if ((unsigned)read32(VIDEO_MODE)!=mode) swap32(VIDEO_MODE,(LONG)mode);
}

int tv_publish(const uint8_t *packed_opaque_bgra) {
    if (!tv.base) return fail(L"Open the TV producer before publishing frames.");
    if (tv.fault) return 0;
    if (!packed_opaque_bgra) return fail(L"Missing TV frame.");
    const unsigned index = tv.back;
    const size_t descriptor = META + index * META_SIZE;
    memcpy(tv.base + PAGE_BYTES + index * SLOT_BYTES, packed_opaque_bgra, IMAGE_BYTES);
    swap32(descriptor, WIDTH);
    swap32(descriptor + 4, HEIGHT);
    write64(descriptor + 24, ++tv.sequence);
    /* Publish only after all pixels and metadata are ready. The former middle
     * becomes the next writable slot. The reader owns its front until it swaps. */
    const unsigned previous = (unsigned)swap32(MIDDLE, (LONG)(index | DIRTY));
    tv.back = previous & 3;
    if (tv.back >= 3 || tv.back == index || previous > 6) {
        tv.fault = 1;
        swap32(PRODUCER_STATE, 0);
        clear_options();
        return fail(L"Invalid shared TV buffer state. Stop the game and restart the TV producer.");
    }
    write64(PUBLISHED, tv.sequence);
    (void)active(LIVE_MS);
    error_text = L"";
    return 1;
}

void tv_close(void) {
    if (!tv.base) return;
    swap32(PRODUCER_STATE, 0);
    clear_options();
    write64(PRODUCER_HEARTBEAT, 0);
    swap32(PRODUCER_PID, 0);
    release_region();
}
