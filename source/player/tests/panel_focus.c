// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the exact presence, position and hiding rules with a self-owned
// off-screen client. Simulate focus switches without taking user focus.
#define _WIN32_WINNT 0x0a00
#include <windows.h>
#include <stdio.h>
static HWND foreground;
static HWND fake_foreground(void) { return foreground; }
#define GetForegroundWindow fake_foreground
#include "../panel.c"
#undef GetForegroundWindow
static uint8_t frame[960*540*4];
#define CHECK(c) do { if (!(c)) {fprintf(stderr,"Failed line %d (Windows %lu)\n",__LINE__,GetLastError());panel_close();return 1;} } while (0)

int main(void) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    wchar_t folder[MAX_PATH];
    DWORD n=GetCurrentDirectoryW(MAX_PATH,folder);
    CHECK(n>0 && n<MAX_PATH);
    HWND prior=GetForegroundWindow();
    HWND host=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,L"STATIC",
           L"Americas | VODKA - Plex6 offline test",WS_POPUP,-20000,-10000,2560,720,
           NULL,NULL,GetModuleHandleW(NULL),NULL);
    CHECK(host && SetWindowPos(host,HWND_BOTTOM,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_SHOWWINDOW));
    foreground=host;
    uint64_t box=21699ull|8283ull<<16|21300ull<<32|42598ull<<48;
    DWORD pid=GetCurrentProcessId();
    CHECK(!panel_tick(folder,pid+1,box,frame,1));
    CHECK(!panel_tick(L".",pid,box,frame,1));
    CHECK(panel_tick(folder,pid,box,frame,1));
    CHECK(panel.shown && IsWindowVisible(panel.window));
    RECT actual,client;
    CHECK(GetWindowRect(panel.window,&actual) && GetWindowRect(host,&client));
    CHECK(actual.left-client.left==848 && actual.top-client.top==91);
    CHECK(actual.right-actual.left==832 && actual.bottom-actual.top==468);
    CHECK(!panel_tick(folder,pid,box,frame,0));
    CHECK(panel_tick(folder,pid,box,frame,1));
    foreground=NULL;
    CHECK(!panel_tick(folder,pid,box,frame,1) && !IsWindowVisible(panel.window));
    foreground=host;
    CHECK(panel_tick(folder,pid,box,frame,0));
    CHECK(!panel_tick(folder,0,0,frame,0) && !IsWindowVisible(panel.window));
    CHECK(panel_tick(folder,pid,box,frame,0));
    panel_close();
    DestroyWindow(host);
    CHECK(GetForegroundWindow()!=host && (!prior || GetForegroundWindow()!=panel.window));
    puts("PASS exact host, rejected PID/path, 32:9 placement, repaint, simulated app switch, loss of TV focus and cleanup.");
    return 0;
}
