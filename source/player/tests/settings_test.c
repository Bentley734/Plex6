// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the real input poll and player with a synthetic XInput pad and
// a local VSRF reader. No system input is emitted.
#define UNICODE
#include <windows.h>
#include <xinput.h>
#include <assert.h>
static XINPUT_STATE state;
static int held_key;
static DWORD WINAPI test_input(DWORD index, XINPUT_STATE *s)
{
    *s=state;
    return index==0?ERROR_SUCCESS:ERROR_DEVICE_NOT_CONNECTED;
}
#define XInputGetState test_input
#define GetForegroundWindow() ((HWND)(UINT_PTR)1)
#define GetAsyncKeyState(code) ((code)==held_key?-1:0)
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
static void type_key(int vk)
{
    press(0,0);
    held_key=vk;
    press(0,0);
    held_key=0;
    press(0,0);
}
static void theme_checks(volatile LONG *words)
{
    assert(u.settings && u.settings_tab==SETTINGS_PICTURE && u.tv_options);
    load_theme();
    assert(u.theme==THEME_SUNSET);
    tap(XINPUT_GAMEPAD_LEFT_SHOULDER);
    assert(u.settings_tab==SETTINGS_THEMES && u.settings_row==u.theme);
    tap(XINPUT_GAMEPAD_DPAD_UP);
    assert(u.settings_row==THEME_NIGHT && u.theme==THEME_SUNSET);
    tap(XINPUT_GAMEPAD_RIGHT_SHOULDER);
    assert(u.settings_tab==SETTINGS_PICTURE && u.settings_row==0);
    tap(XINPUT_GAMEPAD_LEFT_SHOULDER);
    assert(u.settings_row==THEME_SUNSET);
    tap(XINPUT_GAMEPAD_DPAD_RIGHT);
    tap(XINPUT_GAMEPAD_B);
    assert(!u.settings && u.theme==THEME_SUNSET);
    assert(GetFileAttributesW(L"tv-theme.bin")==INVALID_FILE_ATTRIBUTES);
    tap(XINPUT_GAMEPAD_Y);
    tap(XINPUT_GAMEPAD_LEFT_SHOULDER);
    for (int i=1;i<THEME_COUNT;i++) {
        tap(XINPUT_GAMEPAD_DPAD_DOWN);
        assert(u.settings_row==i && u.theme==i-1);
        tap(XINPUT_GAMEPAD_A);
        assert(u.settings && u.settings_tab==SETTINGS_THEMES && u.theme==i && !u.theme_error);
        u.theme=THEME_SUNSET;
        load_theme();
        assert(u.theme==i);
    }
    HANDLE lock=CreateFileW(L"tv-theme.bin",GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    assert(lock!=INVALID_HANDLE_VALUE);
    tap(XINPUT_GAMEPAD_DPAD_LEFT);
    tap(XINPUT_GAMEPAD_A);
    assert(u.theme_error && u.theme==THEME_NIGHT && u.settings_row==THEME_MINIMAL);
    CloseHandle(lock);
    tap(XINPUT_GAMEPAD_A);
    assert(!u.theme_error && u.theme==THEME_MINIMAL);
    // The TV can lose support mid-preview. Its tab disappears independently.
    words[240/4]=0;
    refresh_tv_options();
    assert(!u.tv_options && u.settings_tab==SETTINGS_THEMES);
    tap(XINPUT_GAMEPAD_LEFT_SHOULDER);
    assert(u.settings_tab==SETTINGS_AUDIO);
    tap(XINPUT_GAMEPAD_RIGHT_SHOULDER);
    assert(u.settings_tab==SETTINGS_THEMES && u.settings_row==THEME_MINIMAL);
    settings_click(240,50);
    assert(u.settings_tab==SETTINGS_PICTURE);
    settings_click(435,50);
    assert(u.settings_tab==SETTINGS_AUDIO);
    settings_click(630,50);
    assert(u.settings_tab==SETTINGS_THEMES);
    words[240/4]=0x31565450;
    refresh_tv_options();
    settings_click(500,50);
    assert(u.settings_tab==SETTINGS_TV);
    settings_click(630,50);
    assert(u.settings_tab==SETTINGS_THEMES);
    settings_click(38,112);
    settings_click(355,417);
    settings_click(356,416);
    assert(u.theme==THEME_MINIMAL);
    settings_click(38,113);
    assert(u.theme==THEME_SUNSET);
    settings_click(355,416);
    assert(u.theme==THEME_NIGHT);
    load_picture();
    assert(!memcmp(&u.picture,&picture_defaults,sizeof u.picture));
    for (int i=0;i<TV_OPTION_COUNT;i++) assert(!words[300/4+i]);
    tap(XINPUT_GAMEPAD_DPAD_UP);
    words[180/4]=0;
    tap(XINPUT_GAMEPAD_A);
    assert(!u.settings && u.theme==THEME_NIGHT);
    words[180/4]=1;
    load_theme();
    assert(u.theme==THEME_NIGHT);
    tap(XINPUT_GAMEPAD_Y);
}

static void audio_checks(volatile LONG *words)
{
    assert(u.player && u.frame_ready && !u.paused && !u.settings);
    assert(u.theme==THEME_NIGHT && !memcmp(&u.picture,&picture_defaults,sizeof u.picture));
    // Existing quality + volume records must survive the mute extension.
    const uint8_t old_muted[]={1,0};
    assert(write_preference(L"tv-prefs.bin",old_muted,sizeof old_muted));
    preferences(0);
    assert(!u.volume && u.restore_volume>0 && u.restore_volume<=VIDEO_VOLUME_MAX);
    const uint8_t old_prefs[]={2,65};
    assert(write_preference(L"tv-prefs.bin",old_prefs,sizeof old_prefs));
    preferences(0);
    assert(u.high==2 && u.volume==65);

    // The first press should work with the playback bar hidden.
    u.controls=0;
    u.seek=-1;
    tap(XINPUT_GAMEPAD_DPAD_UP);
    assert(u.volume==70 && !u.paused);
    u.controls=0;
    tap(XINPUT_GAMEPAD_DPAD_DOWN);
    assert(u.volume==65 && !u.paused);

    // Up/down inside the More popup only moves the selection.
    u.controls=1;
    u.action=7;
    tap(XINPUT_GAMEPAD_A);
    assert(u.popup==2 && u.option==0);
    tap(XINPUT_GAMEPAD_DPAD_DOWN);
    assert(u.option==1 && u.volume==65);
    tap(XINPUT_GAMEPAD_DPAD_UP);
    assert(u.option==0 && u.volume==65);
    tap(XINPUT_GAMEPAD_B);
    assert(!u.popup && u.action==7);
    tap(XINPUT_GAMEPAD_DPAD_RIGHT);
    assert(u.action==8);
    tap(XINPUT_GAMEPAD_A);
    assert(!u.volume && u.restore_volume==65 && u.player && !u.paused);
    u.volume=10; u.restore_volume=20; u.high=0;
    preferences(0);
    assert(!u.volume && u.restore_volume==65 && u.high==2);
    tap(XINPUT_GAMEPAD_A);
    assert(u.volume==65 && !u.paused);
    tap(XINPUT_GAMEPAD_DPAD_RIGHT);
    assert(u.action==0);
    tap(XINPUT_GAMEPAD_DPAD_LEFT);
    assert(u.action==8);

    u.paused=1;
    tap(XINPUT_GAMEPAD_Y);
    settings_click(370,50);
    assert(u.settings && u.settings_tab==SETTINGS_AUDIO);
    tap(XINPUT_GAMEPAD_DPAD_LEFT);
    assert(u.volume==60);
    tap(XINPUT_GAMEPAD_DPAD_DOWN);
    assert(u.volume==55);
    tap(XINPUT_GAMEPAD_DPAD_RIGHT);
    assert(u.volume==60);
    tap(XINPUT_GAMEPAD_DPAD_UP);
    assert(u.volume==65);
    settings_click(480,285);
    assert(u.volume==100);
    tap(XINPUT_GAMEPAD_DPAD_RIGHT);
    assert(u.volume==105);
    settings_click(730,285);
    assert(VIDEO_VOLUME_MAX==200 && u.volume==200);
    tap(XINPUT_GAMEPAD_DPAD_LEFT);
    assert(u.volume==195);
    tap(XINPUT_GAMEPAD_DPAD_RIGHT);
    tap(XINPUT_GAMEPAD_DPAD_UP);
    assert(u.volume==200 && !u.volume_error);
    u.volume=20; u.restore_volume=20; u.high=0;
    preferences(0);
    assert(u.volume==200 && u.high==2);
    tap(XINPUT_GAMEPAD_A);
    assert(!u.volume && u.restore_volume==200);
    u.volume=20; u.restore_volume=20; u.high=0;
    preferences(0);
    assert(!u.volume && u.restore_volume==200 && u.high==2);
    tap(XINPUT_GAMEPAD_A);
    assert(u.volume==200 && u.paused);
    settings_click(230,285);
    tap(XINPUT_GAMEPAD_DPAD_DOWN);
    assert(u.volume==0 && u.settings_tab==SETTINGS_AUDIO);
    settings_click(355,285);
    assert(u.volume==50);
    settings_click(480,365);
    assert(!u.volume && u.restore_volume==50);
    tap(XINPUT_GAMEPAD_A);
    assert(u.volume==50);
    tap(XINPUT_GAMEPAD_A);
    assert(!u.volume);
    settings_click(480,365);
    assert(u.volume==50);
    words[180/4]=0;
    tap(XINPUT_GAMEPAD_DPAD_UP);
    assert(!u.settings && u.volume==50);
    words[180/4]=1;
    tap(XINPUT_GAMEPAD_Y);
    tap(XINPUT_GAMEPAD_RIGHT_SHOULDER);
    assert(u.settings && u.settings_tab==SETTINGS_AUDIO);
    tap(XINPUT_GAMEPAD_B);
    assert(!u.settings && u.player && u.paused && u.seek==-1);
    u.volume=0; u.high=0;
    preferences(0);
    assert(u.volume==50 && u.high==2);
    transport_click(HUD_VOLUME_X+HUD_VOLUME_W/2,HUD_VOLUME_Y);
    assert(u.volume==100);
    transport_click(HUD_VOLUME_X+HUD_VOLUME_W,HUD_VOLUME_Y);
    assert(u.volume==200);
    tap(XINPUT_GAMEPAD_DPAD_UP);
    assert(u.volume==200 && u.paused);
    tap(XINPUT_GAMEPAD_DPAD_DOWN);
    assert(u.volume==195);
    transport_click(HUD_VOLUME_X,HUD_VOLUME_Y);
    tap(XINPUT_GAMEPAD_DPAD_DOWN);
    assert(!u.volume && u.paused);
    transport_click(HUD_VOLUME_X+HUD_VOLUME_W/4,HUD_VOLUME_Y);
    assert(u.volume==50 && u.player && !u.volume_error);
    assert(u.theme==THEME_NIGHT && !memcmp(&u.picture,&picture_defaults,sizeof u.picture));
    load_theme();
    load_picture();
    assert(u.theme==THEME_NIGHT && !memcmp(&u.picture,&picture_defaults,sizeof u.picture));
    for (int i=0;i<TV_OPTION_COUNT;i++) assert(!words[300/4+i]);
    u.paused=0;
}

static void preview_checks(void)
{
    u.mode=PREVIEW;
    u.tv_focus=0;
    window=GetForegroundWindow();
    tap(XINPUT_GAMEPAD_Y);
    assert(u.settings && !u.tv_options);
    tap(XINPUT_GAMEPAD_RIGHT_SHOULDER);
    assert(u.settings_tab==SETTINGS_AUDIO);
    tap(XINPUT_GAMEPAD_RIGHT_SHOULDER);
    assert(u.settings_tab==SETTINGS_THEMES && u.settings_row==THEME_NIGHT);
    tap(XINPUT_GAMEPAD_B);
    assert(!u.settings);
    type_key('Y');
    assert(u.settings && !u.tv_options);
    type_key('S');
    assert(u.settings_tab==SETTINGS_THEMES);
    type_key('R');
    assert(u.settings_tab==SETTINGS_PICTURE);
    type_key('Y');
    assert(!u.settings);
    u.popup=2; u.option=2; u.next_ready=1;
    assert(option_count()==4);
    option_activate();
    assert(u.settings && !u.popup);
    settings_key(BACK);
    u.player=0;
    rail_action(4);
    assert(u.settings);
    settings_key(BACK);
    u.search_open=1;
    tap(XINPUT_GAMEPAD_Y);
    assert(!u.settings && u.search_open);

    const uint8_t malformed[][3]={{1},{0,1},{1,THEME_COUNT},{1,2,3}};
    const int lengths[]={1,2,2,3};
    for (unsigned i=0;i<ARRAYSIZE(lengths);i++) {
        assert(write_preference(L"tv-theme.bin",malformed[i],lengths[i]));
        u.theme=THEME_NIGHT;
        load_theme();
        assert(u.theme==THEME_SUNSET);
    }
    assert(DeleteFileW(L"tv-theme.bin"));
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
    assert(u.settings_tab==SETTINGS_AUDIO && u.settings_row==0);
    tap(XINPUT_GAMEPAD_RIGHT_SHOULDER);
    assert(u.settings_tab==SETTINGS_TV && u.settings_row==0);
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
    assert(u.settings_tab==SETTINGS_AUDIO && u.settings_row==0);
    tap(XINPUT_GAMEPAD_LEFT_SHOULDER);
    assert(!u.settings_tab && u.settings_row==0 && u.player);
    theme_checks(words);
    tap(triangle);
    assert(!u.settings && !*request);
    audio_checks(words);
    press(0,0);
    words[180/4]=0;
    press(triangle,0); // Receiver focus dropped since the previous tick.
    assert(!u.settings && !*request);
    u.tv_focus=0;
    words[180/4]=1;
    press(0,0);press(triangle,0);
    assert(!u.settings && !*request);
    preview_checks();
    assert(UnmapViewOfFile((const void*)words));
    CloseHandle(mapping);
    CloseHandle(file);
    tv_close();
    puts("In-app settings passed for player, volume, mute, TV, themes, preview, persistence, mouse, keyboard and controller.");
    return 0;
}
