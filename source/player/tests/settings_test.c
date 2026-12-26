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
static void tap(WORD button)
{
    press(0,0);
    press(button,0);
    press(0,0);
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
    wcscpy(state_dir,dir);
    load_picture();
    assert(picture_valid(&u.picture));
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
        assert(!*request && u.settings && !u.tv_options && !u.popup && u.high==1 && u.paused==(i==2));
        for (int j=0;j<15;j++) press(triangle,0);
        assert(!*request && u.settings);
        tap(XINPUT_GAMEPAD_B);
        assert(!u.settings && u.player==(i!=0) && u.paused==(i==2));
    }
    words[240/4]=0x31565450;
    words[244/4+TV_FPS]=24;
    words[244/4+TV_BRIGHT]=100;
    tap(triangle);
    assert(u.settings && u.tv_options && !u.settings_tab);
    for (int i=0;i<PIC_RESET;i++) {
        assert(u.settings_row==i);
        tap(XINPUT_GAMEPAD_DPAD_RIGHT);
        load_picture();
        assert(!u.picture_error && u.picture.value[i]==picture_defaults.value[i]+picture_step[i]);
        tap(XINPUT_GAMEPAD_DPAD_DOWN);
    }
    tap(XINPUT_GAMEPAD_A);
    assert(u.confirm_reset);
    tap(XINPUT_GAMEPAD_DPAD_UP);
    assert(!u.confirm_reset && u.picture.value[PIC_TEMP]==11);
    tap(XINPUT_GAMEPAD_DPAD_DOWN);
    tap(XINPUT_GAMEPAD_A);
    tap(XINPUT_GAMEPAD_A);
    load_picture();
    assert(!memcmp(&u.picture,&picture_defaults,sizeof u.picture));
    tap(XINPUT_GAMEPAD_RIGHT_SHOULDER);
    assert(u.settings_tab && u.settings_row==0);
    const int expected[]={1,1,110,1,30,1,1,1,1,1,1,1,1};
    for (int i=0;i<TV_OPTION_COUNT;i++) {
        assert(u.settings_row==i);
        tap(XINPUT_GAMEPAD_DPAD_RIGHT);
        assert(words[300/4+i]==expected[i]+1 && !*request);
        words[300/4+i]=0;
        words[244/4+i]=expected[i];
        refresh_tv_options();
        assert(u.tv_value[i]==expected[i]);
        tap(XINPUT_GAMEPAD_DPAD_DOWN);
    }
    tap(XINPUT_GAMEPAD_LEFT_SHOULDER);
    assert(!u.settings_tab && u.settings_row==0 && u.player);
    tap(triangle);
    assert(!u.settings && !*request);
    press(0,0);
    words[180/4]=0;
    press(triangle,0); // Receiver focus dropped since the previous tick.
    assert(!u.settings && !*request);
    u.tv_focus=0;
    words[180/4]=1;
    press(0,0);press(triangle,0);
    assert(!u.settings && !*request);
    assert(UnmapViewOfFile((const void*)words));
    CloseHandle(mapping);
    CloseHandle(file);
    tv_close();
    puts("In-app settings passed for Y, B, tabs, picture storage, TV options, R2, held input and focus loss.");
    return 0;
}
