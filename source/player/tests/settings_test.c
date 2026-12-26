// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the real input poll and player with a synthetic XInput pad and
// a local VSRF reader. No system input is emitted.
#define UNICODE
#include <windows.h>
#include <xinput.h>
#include <assert.h>
static XINPUT_STATE state;
static DWORD WINAPI test_input(DWORD index, XINPUT_STATE *s)
{
    *s=state;
    return index==0?ERROR_SUCCESS:ERROR_DEVICE_NOT_CONNECTED;
}
#define XInputGetState test_input
#define GetForegroundWindow() ((HWND)(UINT_PTR)1)
#include "../app.c"

static void press(WORD buttons, BYTE trigger)
{
    state.Gamepad.wButtons=buttons;
    state.Gamepad.bRightTrigger=trigger;
    now+=50;
    controls();
}
int main(void)
{
    wchar_t dir[MAX_PATH];
    assert(GetCurrentDirectoryW(MAX_PATH,dir) && tv_open(dir));
    HANDLE file=CreateFileW(L"tv_surface.shm",GENERIC_READ|GENERIC_WRITE,
        FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,NULL,OPEN_EXISTING,0,NULL);
    assert(file!=INVALID_HANDLE_VALUE);
    HANDLE mapping=CreateFileMappingW(file,NULL,PAGE_READWRITE,0,0,NULL);
    assert(mapping);
    volatile LONG *words=MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,4096);
    assert(words);
    words[160/4]=42;
    words[176/4]=words[180/4]=1;
    volatile LONG *request=words+220/4;
    u.auth.phase=READY;
    u.mode=CAST;
    u.connected=u.tv_focus=1;
    u.high=1;
    WORD triangle=XINPUT_GAMEPAD_Y;
    press(triangle,0); // Entering with a held button must do nothing.
    assert(!*request);
    for (int i=0;i<4;i++) {
        u.player=u.frame_ready=i!=0;
        u.paused=i==2;
        u.controls=i>=2;
        u.popup=i==3?1:0;
        press(0,0);
        press(triangle,255);
        press(triangle,0);
        assert(!*request);
        press(0,0);
        press(triangle,0);
        assert(*request==1 && !u.popup && u.high==1 && u.paused==(i==2));
        *request=0;
        for (int j=0;j<15;j++) press(triangle,0);
        assert(!*request);
    }
    press(0,0);
    words[180/4]=0;
    press(triangle,0); // Receiver focus dropped since the previous tick.
    assert(!*request);
    u.tv_focus=0;
    words[180/4]=1;
    press(0,0);press(triangle,0);
    assert(!*request);
    assert(UnmapViewOfFile((const void*)words));
    CloseHandle(mapping);
    CloseHandle(file);
    tv_close();
    puts("Triangle passed: library, hidden playback, pause, popup, held input, R2 and focus loss.");
    return 0;
}
