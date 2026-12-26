// Plex6 • one opaque top-down 16:9 frame for the PC and the TV.
// SPDX-License-Identifier: GPL-3.0-or-later
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <math.h>
#include <string.h>
#include "ui.h"

enum { BG=0x0b1020, WHITE=0xf5f6fb, MUTED=0xb5bfd9, PEACH=0xffad79, SEA=0x73e4d1, INK=0x12172b };
static HDC dc;
static HBITMAP bitmap;
static HGDIOBJ old;
static uint32_t *px;
static uint32_t scene[HEIGHT][WIDTH];
static HFONT fonts[2][64];

static COLORREF rgb(unsigned c) { return RGB(c>>16,(c>>8)&255,c&255); }
static void box(int x,int y,int w,int h,unsigned color)
{
    RECT r={x,y,x+w,y+h};
    SetDCBrushColor(dc,rgb(color));
    FillRect(dc,&r,GetStockObject(DC_BRUSH));
}
static void text(int x,int y,int width,int size,int bold,int right,unsigned color,const char *s)
{
    if (!s || !s[0]) return;
    wchar_t wide[512];
    if (!MultiByteToWideChar(CP_UTF8,0,s,-1,wide,ARRAYSIZE(wide))) return;
    HFONT *font=&fonts[!!bold][size];
    if (!*font) *font=CreateFontW(-size,0,0,0,bold?700:400,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,L"Segoe UI");
    HGDIOBJ before=SelectObject(dc,*font);
    SetTextColor(dc,rgb(color));
    RECT r={x,y,x+width,y+size+12};
    DrawTextW(dc,wide,-1,&r,DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS|(right==2?DT_CENTER:right?DT_RIGHT:0));
    SelectObject(dc,before);
}
static unsigned lerp(unsigned a,unsigned b,float f)
{
    int k=(int)(max(0.f,min(1.f,f))*256);
    return ((((a&0xff00ff)*(256-k)+(b&0xff00ff)*k)>>8)&0xff00ff) |
           ((((a&0x00ff00)*(256-k)+(b&0x00ff00)*k)>>8)&0x00ff00);
}

#include "theme.inc"
static int init(void)
{
    BITMAPINFO bi={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=WIDTH,.biHeight=-HEIGHT,
        .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    dc=CreateCompatibleDC(NULL);
    if (!dc) return 0;
    bitmap=CreateDIBSection(dc,&bi,DIB_RGB_COLORS,(void **)&px,NULL,0);
    if (!bitmap || !px) { view_destroy(); return 0; }
    old=SelectObject(dc,bitmap);
    SetBkMode(dc,TRANSPARENT);
    if (!coast()) { view_destroy(); return 0; }
    return 1;
}

void view_destroy(void)
{
    if (dc && old) SelectObject(dc,old);
    if (bitmap) DeleteObject(bitmap);
    if (dc) DeleteDC(dc);
    bitmap=NULL; dc=NULL; old=NULL; px=NULL;
    for (int b=0;b<2;b++) for (int s=0;s<64;s++) {
        if (fonts[b][s]) DeleteObject(fonts[b][s]);
        fonts[b][s]=NULL;
    }
}

static void picture(const uint8_t *data,int w,int h,int x,int y,int dw,int dh)
{
    BITMAPINFO bi={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=w,.biHeight=-h,
        .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    SetStretchBltMode(dc,HALFTONE);
    SetBrushOrgEx(dc,0,0,NULL);
    StretchDIBits(dc,x,y,dw,dh,0,0,w,h,data,&bi,DIB_RGB_COLORS,SRCCOPY);
}

static void menu(const struct ui *u)
{
    const char *options[]={"Watch Plex on TV","Preview Plex on PC","Test TV signal","Choose runner folder"};
    static const char *hint[]={"Link your account and play on an in-game TV.",
        "Browse and play here without using the game.",
        "Send moving color bars without connecting to Plex.",
        "Select the .exe that runs the game. It will stay closed."};
    brand(u);
    glass(39,85,563,372,18,.86f);
    text(65,94,510,31,1,0,WHITE,"Where do you want to watch?");
    for (int i=0;i<4;i++) row(157+i*64,55,u->choice==i,options[i],NULL);
    text(65,413,516,18,0,0,MUTED,hint[u->choice]);
    bottom(u->pad?"D-pad   Move        A   Select        B   Exit":"↑ ↓   Move        Enter   Select        Esc   Exit",
            u->alternate_dir?"Custom folder":"Default folder");
}

static void linking(const struct ui *u)
{
    const struct link_view *a=&u->auth;
    brand(u);
    glass(38,85,565,366,18,.86f);
    const char *back=u->pad?"B   Back":"Backspace   Back";
    if (a->phase==CODE || a->phase==CREATING) {
        text(64,97,523,34,1,0,WHITE,"Link your Plex account");
        text(66,152,520,22,0,0,MUTED,"On your phone or computer, open");
        text(65,184,520,35,1,0,SEA,"plex.tv/link");
        text(66,254,520,21,0,0,MUTED,"Sign in and enter this code");
        for (int i=0;i<4;i++) {
            int x=67+i*116;
            pane(x,299,102,89,10,0x393450,0x302b48,1,0xa390c6,1.3f,.72f,1);
            pane(x+8,382,86,3,1.5f,GOLD,HOT,1,0,0,0,0);
            char glyph[2]={a->phase==CODE?a->code[i]:'-',0};
            centered(x,341,102,54,1,WHITE,glyph);
        }
        char note[96];
        if (a->phase==CREATING) strcpy(note,"Requesting a code…");
        else snprintf(note,sizeof note,"Waiting for approval    •    %d:%02d remaining",a->seconds/60,a->seconds%60);
        text(66,403,515,20,0,0,PEACH,note);
        bottom(back,a->phase==CODE?"Y   New code":"");
    } else if (a->phase==PICK) {
        char index[96];
        snprintf(index,sizeof index,"Server %d of %d",a->choice+1,a->count);
        text(64,96,511,34,1,0,WHITE,"Choose a server");
        for (int n=0;n<4;n++) {
            int i=4*(a->choice/4)+n;
            if (i<a->count) row(151+n*57,50,i==a->choice,a->names[i],NULL);
        }
        text(65,397,500,19,1,0,SEA,index);
        bottom(u->pad?"D-pad   Move       A   Select       B   Back":"↑ ↓   Move       Enter   Select       Backspace   Back","X   Sign out");
    } else if (a->phase==CONFIRM_FORGET) {
        text(64,150,525,34,1,0,WHITE,"Sign out of Plex6?");
        text(65,216,526,20,0,0,MUTED,"This removes the saved sign-in on this PC.");
        text(65,256,526,20,0,0,MUTED,"Your Plex account and media stay unchanged.");
        bottom(u->pad?"B   Cancel":"Backspace   Cancel",u->pad?"A   Sign out":"Enter   Sign out");
    } else if (a->phase==ISSUE) {
        text(64,142,521,35,1,0,WHITE,"Connection interrupted");
        text(65,210,534,20,0,0,PEACH,a->message);
        text(65,269,525,20,0,0,MUTED,a->remembered?"Check that Plex Media Server is online.":"Check your network and try again.");
        bottom(u->pad?"A   Retry       B   Back":"Enter   Retry       Backspace   Back",a->remembered?"X   Sign out":"");
    } else {
        text(64,170,523,33,1,0,WHITE,a->phase==FETCHING?"Finding your servers…":"Connecting to Plex…");
        if (a->phase==CONNECTING) text(65,233,504,22,0,0,SEA,a->names[a->choice]);
        bottom(back,"");
    }
}
static void pattern(const struct ui *u)
{
    static const unsigned bars[]={0xf0f3ef,0xf5d445,0x56e0db,0x59cf72,0xbc64ce,0xe45256,0x475acc};
    box(0,0,WIDTH,HEIGHT,BG);
    brand(u);
    for (int i=0;i<7;i++) box(53+i*122,99,122,176,bars[i]);
    for (int i=0;i<14;i++) box(53+i*61,275,61,27,lerp(0x111111,WHITE,i/13.f));
    int x=54+(int)((GetTickCount64()%4000)*842/4000);
    box(53,312,854,14,0x2a344d);
    box(x,307,10,24,WHITE);
    text(50,344,850,31,1,0,WHITE,u->connected?"TV reader detected":"Waiting for the TV reader");
    text(50,396,865,21,0,0,MUTED,u->connected?
        "Check the colors and moving white marker on the in-game screen.":
        "Face Jason's TV and select Watch Plex6.");
    bottom(u->pad?"A   Open Plex on TV        B   Back":"Enter   Open Plex on TV        Backspace   Back","960 × 540   /   BGRA");
}

static void clock_text(char *out,int seconds)
{
    seconds=max(0,seconds);
    if (seconds>=3600) snprintf(out,24,"%d:%02d:%02d",seconds/3600,(seconds/60)%60,seconds%60);
    else snprintf(out,24,"%d:%02d",seconds/60,seconds%60);
}

static const char *quality(const struct ui *u)
{
    return u->high==2?"Direct":u->high?"720p":"360p";
}
#include "carousel.inc"
#include "now_playing.inc"
static void player(struct ui *u,int native_width)
{
    int ready=u->frame_ready && u->w && u->h;
    int failed=u->status.state==VIDEO_FAILED, ended=u->status.state==VIDEO_EOF;
    if (native_width) {
        // A wide movie already fits at 1:1. Copy the packed rows once and
        // clear only the bars, leaving any odd row on the bottom.
        unsigned top=((HEIGHT-u->h)/2)*WIDTH, count=u->h*WIDTH;
        for (unsigned i=0;i<top;i++) px[i]=0xff000000u;
        memcpy(px+top,u->pixels,count*sizeof *px);
        for (unsigned i=top+count;i<WIDTH*HEIGHT;i++) px[i]=0xff000000u;
    } else {
        box(0,0,WIDTH,HEIGHT,0);
        if (ready) {
            int w=min(WIDTH,(int)(HEIGHT*u->w/u->h));
            int h=max(1,(int)(w*u->h/u->w));
            w=max(w,1);
            picture(u->pixels,u->w,u->h,(WIDTH-w)/2,(HEIGHT-h)/2,w,h);
        }
    }
    if (!ready || failed || ended) {
        GdiFlush(); memcpy(px,scene,sizeof scene); glass(33,156,886,161,14,.9f);
        text(50,179,860,32,1,0,WHITE,u->selected.title);
        text(50,243,859,23,0,0,PEACH,failed?u->status.message:ended?
            (u->autoplay<0?"Playback interrupted":"Playback finished"):"Opening video…");
        if (failed || ended) bottom(u->pad?"A   Retry / replay        B   Back":"Enter   Retry / replay        Backspace   Back",
                                   "");
        return;
    }
    if (!u->paused && !u->controls && u->seek<0) return;
    playback_overlay(u);
}

const uint8_t *draw(struct ui *u)
{
    // The UI owns these opaque pixels until the next video_frame call.
    int native_width=u->player && u->frame_ready && u->w==WIDTH && u->h && u->h<=HEIGHT;
    int bare=native_width && u->status.state==VIDEO_PLAYING && !u->paused && !u->controls && u->seek<0;
    if (bare && u->h==HEIGHT) return u->pixels;
    if (!dc && !init()) return NULL;
    GdiFlush();
    if (u->player) {
        player(u,native_width);
        if (bare) return (const uint8_t *)px;
    }
    else if (u->mode==SIGNAL_TEST) pattern(u);
    else {
        memcpy(px,scene,sizeof scene);
        if (u->mode==MENU) menu(u);
        else if (u->auth.phase!=READY) linking(u);
        else browse(u);
    }
    GdiFlush();
    for (int i=0;i<WIDTH*HEIGHT;i++) px[i]|=0xff000000u;
    return (const uint8_t *)px;
}

