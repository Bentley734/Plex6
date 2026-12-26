// Plex6 • a non-interactive Windows video layer for a stationary focused TV.
// The game's own TV texture stays active underneath and in free roam.
// SPDX-License-Identifier: GPL-3.0-or-later
#define _WIN32_WINNT 0x0a00
#include <windows.h>
#include <stdint.h>
#include <wchar.h>
#include "panel.h"

static struct {
    HWND window, target;
    DWORD pid;
    HDC dc;
    HBITMAP dib;
    HGDIOBJ previous;
    SIZE size;
    RECT position;
    int shown;
    ULONGLONG retry;
} panel;

static void hide(void) {
    if (panel.shown) {
        ShowWindow(panel.window,SW_HIDE);
        panel.shown=0;
    }
}
static void release_buffer(void) {
    if (panel.dc && panel.previous) SelectObject(panel.dc,panel.previous);
    if (panel.dib) DeleteObject(panel.dib);
    if (panel.dc) DeleteDC(panel.dc);
    panel.dc=NULL;
    panel.dib=NULL;
    panel.previous=NULL;
}
void panel_close(void) {
    hide();
    release_buffer();
    if (panel.window) DestroyWindow(panel.window);
    ZeroMemory(&panel,sizeof panel);
}

// UI stage width can differ from the client on ultrawide displays. Measure the
// panel in units of viewport height, preserving its aspect and optical centre.
static int project(uint64_t box, RECT client, RECT *out) {
    int x=box&65535, y=box>>16&65535, w=box>>32&65535, h=box>>48;
    int cw=client.right-client.left, ch=client.bottom-client.top;
    if (cw<320 || ch<240 || cw>16384 || ch>8640 ||
        w<4096 || h<9830 || h>62258 || x+w>65536 || y+h>65536 ||
        abs(2*x+w-65535)>w/3 || abs(2*y+h-65535)>h/2) return 0;
    int height=MulDiv(ch,h,65535), width=MulDiv(height,16,9);
    int left=(cw-width)/2+MulDiv(2*x+w-65535,width,2*w);
    int top=MulDiv(ch,y,65535);
    if (left<0 || top<0 || left+width>cw || top+height>ch ||
        width>5120 || height>2880) return 0;
    out->left=client.left+left; out->top=client.top+top;
    out->right=out->left+width; out->bottom=out->top+height;
    return 1;
}

static LRESULT CALLBACK window_proc(HWND hwnd,UINT msg,WPARAM w,LPARAM l) {
    if (msg==WM_NCHITTEST) return HTTRANSPARENT;
    if (msg==WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (msg==WM_ERASEBKGND) return 1;
    return DefWindowProcW(hwnd,msg,w,l);
}
static HWND make_window(void) {
    WNDCLASSW wc={.lpfnWndProc=window_proc,.hInstance=GetModuleHandleW(NULL),
                  .lpszClassName=L"Plex6FocusedVideo"};
    if (!RegisterClassW(&wc) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) return NULL;
    return CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE |
                           WS_EX_TOOLWINDOW, wc.lpszClassName, L"", WS_POPUP,
                           0,0,1,1,NULL,NULL,wc.hInstance,NULL);
}
static BITMAPINFO format(int w,int h) {
    BITMAPINFO b={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=w,.biHeight=-h,
        .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    return b;
}
static int prepare(int w,int h) {
    if (!panel.window && !(panel.window=make_window())) return 0;
    if (panel.dib && panel.size.cx==w && panel.size.cy==h) return 1;
    release_buffer();
    panel.dc=CreateCompatibleDC(NULL);
    if (!panel.dc) return 0;
    void *bits=NULL;
    BITMAPINFO b=format(w,h);
    panel.dib=CreateDIBSection(panel.dc,&b,DIB_RGB_COLORS,&bits,NULL,0);
    if (!panel.dib) { release_buffer(); return 0; }
    panel.previous=SelectObject(panel.dc,panel.dib);
    if (!panel.previous) { release_buffer(); return 0; }
    panel.size=(SIZE){w,h};
    SetStretchBltMode(panel.dc,HALFTONE);
    SetBrushOrgEx(panel.dc,0,0,NULL);
    return 1;
}

// Commit one complete picture to the compositor. This runs on the player
// thread. No game engine calls, injection or calls into a game window.
static int commit(const uint8_t *pixels,RECT r) {
    if (!prepare(r.right-r.left,r.bottom-r.top)) return 0;
    BITMAPINFO source=format(960,540);
    int copied=StretchDIBits(panel.dc,0,0,panel.size.cx,panel.size.cy,
        0,0,960,540,pixels,&source,DIB_RGB_COLORS,SRCCOPY);
    if (copied<=0) return 0;
    POINT at={r.left,r.top}, zero={0,0};
    if (!UpdateLayeredWindow(panel.window,NULL,&at,&panel.size,panel.dc,&zero,0,NULL,ULW_OPAQUE))
        return 0;
    panel.position=r;
    return 1;
}

// Authorize exactly the live foreground game, never the desktop or another
// application's display. The shared surface alone cannot choose the window.
static HWND foreground_game(const wchar_t *folder,DWORD expected) {
    HWND target=GetForegroundWindow();
    DWORD pid=0;
    if (!target || !expected || !GetWindowThreadProcessId(target,&pid) || pid!=expected ||
        IsIconic(target) || !IsWindowVisible(target)) return NULL;
    if (panel.target!=target || panel.pid!=pid || !panel.shown) {
        wchar_t title[96], image[MAX_PATH], wanted[MAX_PATH];
        static const wchar_t prefix[]=L"Americas | VODKA";
        if (!GetWindowTextW(target,title,96) || wcsncmp(title,prefix,_countof(prefix)-1) ||
            swprintf(wanted,MAX_PATH,L"%ls\\vodka-continued.exe",folder)<=0) return NULL;
        HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
        if (!process) return NULL;
        DWORD length=MAX_PATH;
        int match=QueryFullProcessImageNameW(process,0,image,&length) && !_wcsicmp(image,wanted);
        CloseHandle(process);
        if (!match) return NULL;
        panel.target=target;
        panel.pid=pid;
    }
    return target;
}

static int paint(HWND target,uint64_t box,const uint8_t *pixels,int changed) {
    RECT client,area;
    POINT origin={0,0};
    if (!GetClientRect(target,&client) || !ClientToScreen(target,&origin)) { hide(); return 0; }
    OffsetRect(&client,origin.x,origin.y);
    if (!project(box,client,&area)) { hide(); return 0; }
    if (panel.shown && !changed && EqualRect(&area,&panel.position)) return 0;
    if (!commit(pixels,area)) {
        hide();
        panel.retry=GetTickCount64()+1000;
        return 0;
    }
    if (GetForegroundWindow()!=target) { hide(); return 0; }
    if (!panel.shown) {
        if (!SetWindowPos(panel.window,HWND_TOPMOST,0,0,0,0,
             SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_SHOWWINDOW|SWP_NOOWNERZORDER)) return 0;
        panel.shown=1;
    }
    return 1;
}

int panel_tick(const wchar_t *folder,uint32_t game,uint64_t bounds,
               const uint8_t *pixels,int changed) {
    if (!pixels || !bounds || !game || GetTickCount64()<panel.retry) { hide(); return 0; }
    HWND target=foreground_game(folder,game);
    if (!target) { hide(); return 0; }
    DPI_AWARENESS_CONTEXT old=SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    int shown=paint(target,bounds,pixels,changed);
    if (old) SetThreadDpiAwarenessContext(old);
    return shown;
}
