// SPDX-License-Identifier: GPL-3.0-or-later
// Use a synthetic 32:9 receiver. The test owns this window, never activates it,
// and never targets an external window, the game, or a user's account.
#undef _WIN32_WINNT
#include "../panel.c"

static uint8_t *shared;
static double next_tick;
static unsigned ticks, submitted;

static int open_test_panel(void) {
    HANDLE f=CreateFileW(L"tv_surface.shm",GENERIC_READ|GENERIC_WRITE,
                         FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,NULL,OPEN_EXISTING,0,NULL);
    if (f==INVALID_HANDLE_VALUE) return 0;
    HANDLE m=CreateFileMappingW(f,NULL,PAGE_READWRITE,0,0,NULL);
    CloseHandle(f);
    if (!m) return 0;
    shared=MapViewOfFile(m,FILE_MAP_ALL_ACCESS,0,0,4096);
    CloseHandle(m);
    if (!shared) return 0;
    RECT out, client={0,0,5120,1440};
    if (project(0,client,&out) || project(UINT64_MAX,client,&out)) return 0;
    return 1;
}

static int submit_test_picture(const uint8_t *frame) {
    const uint64_t box=21699ull | 8283ull<<16 | 21300ull<<32 | 42598ull<<48;
    if (now()>=next_tick) {
        next_tick=now()+.250;
        ++ticks;
        InterlockedExchange((LONG *)(shared+176),1);
        InterlockedExchange((LONG *)(shared+180),1);
        InterlockedExchange((LONG *)(shared+196),123);
        InterlockedExchange64((LONG64 *)(shared+200),box);
        InterlockedExchange64((LONG64 *)(shared+160),ticks);
    }
    uint32_t pid=0;
    RECT area,client={0,0,5120,1440};
    if (!project(tv_panel_bounds(&pid),client,&area) || pid!=123 ||
        area.right-area.left!=1664 || area.bottom-area.top!=936) return 0;
    // The same DIB conversion and UpdateLayeredWindow call as playback.
    if (!commit(frame,area)) {
        fprintf(stderr,"Test panel commit failed: %lu\n",GetLastError());
        return 0;
    }
    if (!panel.shown) {
        if (!SetWindowPos(panel.window,HWND_BOTTOM,0,0,0,0,SWP_NOSIZE|SWP_NOMOVE|
                          SWP_NOACTIVATE|SWP_SHOWWINDOW)) return 0;
        panel.shown=1;
        if (GetForegroundWindow()==panel.window) return 0;
    }
    DIBSECTION dib;
    if (!GdiFlush() || !GetObjectW(panel.dib,sizeof dib,&dib)) return 0;
    const uint8_t *image=dib.dsBm.bmBits;
    unsigned counter=0;
    for (unsigned i=0;i<9;i++) {
        unsigned x=(160+64*i)*1664/1280, y=64*936/720;
        if (image[(y*1664+x)*4]>127) counter|=1u<<i;
    }
    if (counter!=frame_number()) return 0;
    tv_count_video(1,1,1);
    submitted++;
    return 1;
}

static int close_test_panel(void) {
    const DWORD flags=WS_EX_NOACTIVATE|WS_EX_TRANSPARENT|WS_EX_TOOLWINDOW|WS_EX_LAYERED;
    int ok=panel.shown && (GetWindowLongW(panel.window,GWL_EXSTYLE)&flags)==flags;
    if (panel.shown) {
        // Losing focus must hide it before another video frame arrives.
        panel_tick(L"",0,0,NULL,0);
        if (panel.shown || IsWindowVisible(panel.window)) ok=0;
    }
    if (!ticks || submitted<ticks*4 || *(uint32_t *)(shared+208)!=submitted ||
        *(uint32_t *)(shared+212)!=submitted) ok=0;
    printf("Simulated slow receiver: %u ticks, %u checked Windows picture submissions\n",ticks,submitted);
    panel_close();
    UnmapViewOfFile(shared);
    return ok;
}
