// Plex6 0.2.19
// Navigation and checkpoints adapted from Bentley734's Netsix PC, 2026-12-25.
// SPDX-License-Identifier: GPL-3.0-or-later

#define _UNICODE
#include <windows.h>
#include <commdlg.h>
#include <objbase.h>
#include <shellapi.h>
#include <xinput.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>
#include "catalog.h"
#include "history.h"
#include "vsrf.h"
#include "panel.h"

static struct ui u;
static struct pv_config cfg;
static struct pv_resume_store store;
static char resume_path[MAX_PATH], id_path[MAX_PATH];
static wchar_t runner[MAX_PATH], normal[MAX_PATH], home[MAX_PATH], state_dir[MAX_PATH];
static int stopped, dirty, mapped, probing, done;
static int from_tv, quiet_request;
static unsigned generation;
static ULONGLONG now, seek_at, update_at, controls_until;
static HWND window;
static const uint8_t *frame;
static int pad_reset = 1;
static char id[33];

static int join(wchar_t *dst, const wchar_t *dir, const wchar_t *leaf)
{
    int n=swprintf(dst,MAX_PATH,L"%ls\\%ls",dir,leaf);
    return n>0 && n<MAX_PATH;
}

// The inherited player uses CRT file paths. Fail on unrepresentable characters.
static int narrow_path(char *dst, const wchar_t *dir, const wchar_t *name)
{
    wchar_t path[MAX_PATH], back[MAX_PATH];
    return join(path,dir,name) &&
        WideCharToMultiByte(CP_ACP,0,path,-1,dst,MAX_PATH,NULL,NULL) &&
        MultiByteToWideChar(CP_ACP,0,dst,-1,back,MAX_PATH) && !wcscmp(path,back);
}

const char *tv_client_id(void)
{
    if (probing==1) return "fixture";
    if (*id) return id;
    FILE *f=fopen(id_path,"rb");
    if (f) {
        size_t n=fread(id,1,32,f);
        fclose(f);
        if (n==32 && strspn(id,"0123456789abcdef")==32) return id;
        id[0]=0;
    }
    GUID guid;
    if (FAILED(CoCreateGuid(&guid))) return "";
    for (int i=0;i<16;++i) snprintf(id+i*2,3,"%02x",((unsigned char *)&guid)[i]);
    f=fopen(id_path,"wb");
    if (!f) id[0]=0;
    else {
        size_t written=fwrite(id,1,32,f);
        if (fclose(f) || written!=32) id[0]=0;
    }
    return id;
}

static int paths(const wchar_t *probe)
{
    if (probe) {
        DWORD n=GetFullPathNameW(probe,MAX_PATH,home,NULL);
        if (!n || n>=MAX_PATH) return 0;
        wcscpy(runner,home); wcscpy(state_dir,home);
    } else {
        DWORD n=GetModuleFileNameW(NULL,home,MAX_PATH);
        wchar_t *slash;
        if (!n || n>=MAX_PATH || !(slash=wcsrchr(home,L'\\'))) return 0;
        *slash=0;
        wchar_t local[MAX_PATH];
        n=GetEnvironmentVariableW(L"LOCALAPPDATA",local,MAX_PATH);
        if (!n || n>=MAX_PATH || !join(normal,local,L"vodka-continued") ||
            !join(state_dir,local,L"Plex6")) return 0;
        wchar_t legacy[MAX_PATH],saved[MAX_PATH],current[MAX_PATH];
        if (join(legacy,local,L"NetsixTV") && join(saved,legacy,L"link.v1") && join(current,state_dir,L"link.v1")
            && GetFileAttributesW(saved)!=INVALID_FILE_ATTRIBUTES && GetFileAttributesW(current)==INVALID_FILE_ATTRIBUTES)
            wcscpy(state_dir,legacy);
        wcscpy(runner,normal);
    }
    return narrow_path(resume_path,state_dir,L"tv-resume.txt") &&
           narrow_path(id_path,state_dir,L"client-id.txt");
}

static int read_preference(const wchar_t *leaf,void *data,size_t len);
static int write_preference(const wchar_t *name,const void *data,DWORD len);
static void preferences(int save)
{
    // Keep quality and the audible level in the first two bytes for older
    // players. The third remembers the level to restore after muting.
    const wchar_t *file=L"tv-prefs.bin";
    uint8_t data[3];
    if (save) {
        data[0]=(uint8_t)u.high;
        data[1]=(uint8_t)u.volume;
        data[2]=(uint8_t)u.restore_volume;
        u.volume_error=!write_preference(file,data,sizeof data);
    } else {
        int extended=read_preference(file,data,sizeof data);
        if ((extended || read_preference(file,data,2)) && data[0]<=2 &&
            data[1]<=(extended ? VIDEO_VOLUME_MAX : VIDEO_VOLUME_NORMAL)) {
            u.high=data[0]; u.volume=data[1];
            u.restore_volume=u.volume ? u.volume :
                extended && data[2]>0 && data[2]<=VIDEO_VOLUME_MAX ? data[2] : VOLUME_STEP;
        }
    }
}

static void set_volume(int level)
{
    if (u.mode==CAST && (!u.tv_focus || !tv_focused())) return;
    level=max(0,min(VIDEO_VOLUME_MAX,level));
    if (level==u.volume && !u.volume_error) return;
    if (level) u.restore_volume=level;
    else if (u.volume) u.restore_volume=u.volume;
    u.volume=level;
    video_set_volume((unsigned)level);
    preferences(1);
    dirty=1;
}

static void toggle_mute(void)
{
    set_volume(u.volume ? 0 : u.restore_volume ? u.restore_volume : VOLUME_STEP);
}

static void volume_from_bar(int x,int start,int width)
{
    int steps=VIDEO_VOLUME_MAX/VOLUME_STEP;
    set_volume(((x-start)*steps+width/2)/width*VOLUME_STEP);
}

// Only --probe may read an isolated, synthetic loopback configuration.
// Real playback never reads the game's plex.txt files or Plex desktop state.
static int fixture(struct pv_config *out)
{
    char path[MAX_PATH];
    if (probing!=1 || !narrow_path(path,home,L"plex.txt") || pv_config_read(path,out)) return 0;
    const char *prefix="http://127.0.0.1:";
    if (strncmp(out->base,prefix,strlen(prefix)) || !strstr(out->headers,"X-Plex-Token: synthetic-only\r\n")) return 0;
    const char *port=out->base+strlen(prefix);
    return *port && strlen(port)<=5 && strspn(port,"0123456789")==strlen(port) && atoi(port)>0 && atoi(port)<=65535;
}
static void refresh(void)
{
    catalog_load(&u,&cfg,&store);
    dirty=1;
}
static void account(int pick)
{
    catalog_cancel();
    SecureZeroMemory(&cfg,sizeof cfg);
    SecureZeroMemory(&store,sizeof store);
    u.rail=u.search_open=u.letter=u.rail_index=0;
    SecureZeroMemory(u.query,sizeof u.query);
    SecureZeroMemory(&u.continuing,sizeof u.continuing);
    u.depth=0; u.stack[0]=(struct location){0};
    u.loading=u.error=0;
    u.page=(struct pv_page){0};
    link_begin(&u.auth,state_dir,pick);
    dirty=1;
}
static void linked_library(void)
{
    // Scope local fallback to the link. No account token or machine ID in filenames.
    wchar_t leaf[64]=L"watch-";
    for (int i=0;i<16;i++) swprintf(leaf+6+2*i,3,L"%02x",u.auth.profile[i]);
    wcscat(leaf,L".txt");
    if (narrow_path(resume_path,state_dir,leaf)) pv_resume_load(resume_path,&store);
    else resume_path[0]=0;
    preferences(0);
    if (cfg.relay) u.high=0;
    refresh();
}
#include "session.inc"

static void warning(const wchar_t *s)
{
    if (!probing && !from_tv && !quiet_request) MessageBoxW(window,s,L"Plex6",MB_ICONWARNING|MB_OK);
    pad_reset=1;
}

static int connect_surface(void)
{
    if (mapped) return 1;
    if (!tv_open(runner)) { warning(tv_error()); return 0; }
    mapped=1;
    return 1;
}

static void choose_folder(void)
{
    if (mapped) {
        warning(L"Close Plex6 and the game before switching the TV folder.");
        return;
    }
    wchar_t file[MAX_PATH]={0};
    OPENFILENAMEW ofn={.lStructSize=sizeof ofn,.hwndOwner=window,
        .lpstrTitle=L"Choose the running Vodka Continued executable (location only)",
        .lpstrFilter=L"Windows programs\0*.exe\0\0",.lpstrInitialDir=runner,
        .lpstrFile=file,.nMaxFile=MAX_PATH,.Flags=OFN_FILEMUSTEXIST|OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST};
    if (GetOpenFileNameW(&ofn)) {
        wchar_t *slash=wcsrchr(file,L'\\');
        if (slash) { *slash=0; wcscpy(runner,file); u.alternate_dir=_wcsicmp(runner,normal)!=0; }
    }
    pad_reset=dirty=1;
}

#include "pad_buttons.h"
#include "picture_input.inc"
static int start(int mode)
{
    if ((mode==CAST || mode==SIGNAL_TEST) && !connect_surface()) return 0;
    if (mode!=SIGNAL_TEST) {
        if (!probing && !CreateDirectoryW(state_dir,NULL) && GetLastError()!=ERROR_ALREADY_EXISTS) {
            warning(L"Cannot create the local Plex6 preferences folder."); return 0;
        }
        if (!*tv_client_id()) { warning(L"Cannot create a device ID."); return 0; }
        preferences(0);
        load_picture();
        u.depth=0; u.stack[0]=(struct location){0};
        if (probing==1) { if (!fixture(&cfg)) return 0; pv_resume_load(resume_path,&store); refresh(); }
        else account(0);
    }
    u.mode=mode;
    pad_reset=dirty=1;
    return 1;
}

// An existing player can take the receiver's request without restarting an
// active stream, replacing the test card or losing a pending sign-in.
static void request_cast(void)
{
    quiet_request=1;
    if (u.mode==MENU) start(CAST);
    else if (u.mode==PREVIEW && !u.player && (IsIconic(window) || GetForegroundWindow()!=window)
             && connect_surface()) {
        u.settings=0;
        u.mode=CAST;
        pad_reset=dirty=1;
    }
    quiet_request=0;
}

static void blank(void)
{
    static uint32_t black[WIDTH*HEIGHT];
    if (mapped) {
        for (int i=0;i<WIDTH*HEIGHT;i++) black[i]=0xff000000;
        tv_publish((const uint8_t *)black);
    }
}

static void leave(void)
{
    u.settings=0;
    if (u.player) close_video(0);
    catalog_cancel();
    link_cancel(&u.auth);
    if (u.mode==CAST || u.mode==SIGNAL_TEST) blank();
    SecureZeroMemory(&cfg,sizeof cfg);
    u.mode=MENU;
    pad_reset=dirty=1;
}

#include "transport.inc"
static void rail_action(int index)
{
    u.rail=0;
    u.rail_index=index;
    if(index==4){ open_settings(); return; }
    if(index==1){ u.search_open=1; u.letter=0; return; }
    u.stack[0]=(struct location){.row=index==2?1:0};
    u.depth=index==3;
    if(u.depth)u.stack[1]=(struct location){.kind=WATCH};
    refresh();
}
static void type_query(wchar_t ch)
{
    size_t n=strlen(u.query);
    if(ch==8 && n) {
        do { n--; } while(n && (u.query[n]&0xc0)==0x80);
        u.query[n]=0;
    } else if(ch>=32 && ch!=127){
        char b[4];
        int k=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,&ch,1,b,sizeof b,NULL,NULL);
        if(k>0 && n+k<sizeof u.query) {
            memcpy(u.query+n,b,k);
            u.query[n+k]=0;
        }
    }
    dirty=1;
}
static void search_key(unsigned key)
{
    if(key==EXIT_APP||key==BACK) {u.search_open=0; pad_reset=1; return;}
    if(key==LEFT||key==RIGHT)u.letter=(u.letter+(key==LEFT?39:1))%40;
    if(key==UP||key==DOWN)u.letter=(u.letter+(key==UP?30:10))%40;
    if(key==EXTRA)type_query(8);
    if(key==OK){
        if(u.letter<36)type_query((wchar_t)(u.letter<26?'A'+u.letter:'0'+u.letter-26));
        else if(u.letter==36)type_query(' ');
        else if(u.letter==37)type_query(8);
        else if(u.letter==38)u.query[0]=0;
        else key=RELOAD;
    }
    if(key==RELOAD && u.query[strspn(u.query," ")]){
        u.search_open=0;
        pad_reset=1;
        u.depth=1;
        u.stack[1]=(struct location){.kind=SEARCH};
        strcpy(u.stack[1].parent.title,u.query);
        refresh();
    }
}
static void navigate(unsigned key)
{
    if (u.settings) { settings_key(key); return; }
    if (key==TV_SETTINGS) {
        open_settings();
        return;
    }
    dirty=1;
    if (u.mode==MENU) {
        if (key==UP || key==DOWN) u.choice=(u.choice+(key==UP?3:1))%4;
        if (key==OK) {
            if (u.choice==3) choose_folder();
            else start((int[]){CAST,PREVIEW,SIGNAL_TEST}[u.choice]);
        }
        if (key==EXIT_APP || key==BACK) done=1;
        return;
    }
    if (u.search_open) { search_key(key); return; }
    if (key==EXIT_APP) key=BACK;
    if (key==BACK && u.player && !stopped && (u.popup || (u.frame_ready && !u.controls && !u.paused))) {
        transport_key(BACK);
        return;
    }
    if (u.mode==SIGNAL_TEST) {
        if (key==BACK) leave();
        if (key==OK) start(CAST);
        return;
    }
    struct link_view *a=&u.auth;
    if (a->phase!=READY) {
        if (a->phase==CONFIRM_FORGET) {
            if (key==OK) link_forget(a);
            else if (key==BACK) account(1);
        } else if (key==BACK) leave();
        else if ((a->phase==PICK || a->phase==ISSUE) && a->remembered && key==EXTRA)
            a->phase=CONFIRM_FORGET;
        else if (a->phase==ISSUE && (key==RELOAD || key==OK)) account(1);
        else if (a->phase==CODE && key==RELOAD) link_new_code(a);
        else if (a->phase==PICK) {
            if (key==OK) link_choose(a);
            if (key==UP || key==DOWN) a->choice=(a->choice+a->count+(key==UP?-1:1))%a->count;
            if (key==LEFT || key==RIGHT) a->choice=max(0,min(a->count-1,a->choice+(key==LEFT?-4:4)));
            if (key==RELOAD) account(1);
        }
        return;
    }
    if (!u.player && key==SERVERS) { account(1); return; }
    struct location *at=location(&u);
    if (!u.player && u.rail) {
        if(key==BACK||key==RIGHT) { u.rail=0; return; }
        if(key==UP||key==DOWN){ u.rail_index=(u.rail_index+(key==UP?4:1))%5; return; }
        if(key==OK) { rail_action(u.rail_index); return; }
    }
    if (key==BACK) {
        if (u.player) close_video(1);
        else if (u.depth) { --u.depth; catalog_load(&u,&cfg,&store); }
        else leave();
        return;
    }
    if (u.player) { transport_key(key); return; }
    if (key==RELOAD) { if (u.error) account(0); else refresh(); return; }
    if (key==EXTRA) { u.high=(u.high+1)%3; preferences(1); return; }
    if(key==LEFT && !at->offset && at->row==0) {
        u.rail=1;
        u.rail_index=!u.depth?0:u.stack[1].kind==SEARCH?1:u.stack[1].kind==WATCH?3:2;
        return;
    }
    if (u.loading || u.error) { if (key==OK && u.error) account(0); return; }
    if (key==OK) { controls_until=0; open_row(); return; }
    int first=at->kind==LIBRARIES, count=u.page.count+first;
    if ((key==UP||key==LEFT) && at->row>0) --at->row;
    else if ((key==DOWN||key==RIGHT) && at->row+1<count) ++at->row;
    else if ((key==RIGHT||key==DOWN) && u.page.count && at->offset+u.page.count<u.page.total) {
        at->offset+=PV_PAGE_SIZE;
        at->row=first;
        catalog_load(&u,&cfg,&store);
    } else if ((key==LEFT||key==UP) && at->offset>=PV_PAGE_SIZE) {
        at->offset-=PV_PAGE_SIZE;
        at->row=PV_PAGE_SIZE-1+first;
        catalog_load(&u,&cfg,&store);
    }
}

// Keep the connected slot responsive without probing missing devices on each
// frame. On a focus change, sample immediately so opening buttons are masked.
static unsigned controller_buttons(int reset)
{
    static DWORD slot=XUSER_MAX_COUNT;
    static ULONGLONG retry_at;
    XINPUT_STATE s;
    DWORD lost=slot;
    if (slot<XUSER_MAX_COUNT) {
        if (XInputGetState(slot,&s)==ERROR_SUCCESS) return sample_buttons(&s.Gamepad,u.player&&!u.settings,has_tv_settings(&u));
        slot=XUSER_MAX_COUNT;
    } else if (!reset && now<retry_at) return 0;
    for (DWORD i=0;i<XUSER_MAX_COUNT;i++) {
        if (i==lost || XInputGetState(i,&s)!=ERROR_SUCCESS) continue;
        slot=i;
        return sample_buttons(&s.Gamepad,u.player&&!u.settings,has_tv_settings(&u));
    }
    retry_at=now+400;
    return 0;
}

// Poll keyboard only for our foreground window. In-game XInput needs fresh
// VIper focus feedback. Ignore the button used to enter focus until release.
static void controls(void)
{
    static unsigned previous, opening;
    static ULONGLONG repeat_at;
    static int before;
    unsigned keys=0,pad=0;
    int front=GetForegroundWindow()==window;
    int active=front || ((u.mode==CAST || u.mode==SIGNAL_TEST || u.mode==MENU) && u.tv_focus);
    if (!active) { pad_reset=1; return; }
    if (front) {
        static const int codes[]={VK_UP,VK_DOWN,VK_LEFT,VK_RIGHT,VK_RETURN,VK_BACK,'X','Y',VK_ESCAPE,'S','R'};
        for (unsigned i=0;i<ARRAYSIZE(codes);i++) if (GetAsyncKeyState(codes[i])<0) keys|=1u<<i;
        if (u.search_open) {
            int submit=keys&OK;
            keys&=(UP|DOWN|LEFT|RIGHT|EXIT_APP);
            if(submit)keys|=RELOAD;
        }
        if (u.player && !u.settings) keys&=UP|DOWN|LEFT|RIGHT|OK|BACK|EXIT_APP|RELOAD;
        if (!has_tv_settings(&u)) keys&=~PAD_REFRESH;
    }
    pad=controller_buttons(pad_reset || before!=front);
    // Ignore simultaneous trigger and emulated button reports. Re-arm
    // only after release so that lifting R2 cannot land on a menu action.
    if (pad==TRIGGER_HELD) { pad_reset=1; return; }
    unsigned held=pad|keys;
    if (pad_reset || before!=front) { previous=0; opening=held; before=front; pad_reset=0; }
    opening&=held; held&=~opening;
    if (held && !!pad!=u.pad) { u.pad=!!pad; dirty=1; }
    unsigned hit=held&~previous;
    if (held!=previous) repeat_at=now+420;
    else if (held && now>=repeat_at) { hit|=held&15; repeat_at=now+160; }
    previous=held;
    if (hit) {
        unsigned key=hit&EXIT_APP?EXIT_APP:hit&BACK?BACK:hit&-hit;
        // Keyboard Y/R share the same stable input bits as pad Y/RB. During
        // search or sign-in the existing Y action is still submit/new code.
        navigate(pad_action(key,has_tv_settings(&u)));
    }
}

static int tick(void)
{
    static ULONGLONG last_card, last_publish;
    unsigned previous_generation=generation;
    now=GetTickCount64();
    static WORD minute=60;
    SYSTEMTIME wall; GetLocalTime(&wall);
    if(wall.wMinute!=minute){minute=wall.wMinute; if(!u.player)dirty=1;}
    int connected=mapped && tv_connected();
    int focused=connected && tv_focused();
    if (u.connected!=connected || u.tv_focus!=focused) {
        if (u.connected && !connected && u.mode==CAST && u.player && !u.paused && !stopped) { u.popup=0; transport_activate(2); }
        if (focused && !u.tv_focus) {
            u.pad=1;
            if (u.player) { u.action=2; wake_controls(); }
        }
        if (!focused && u.mode==CAST) u.popup=u.settings=0;
        pad_reset=1;
        u.connected=connected; u.tv_focus=focused;
        dirty=1;
    }
    if (u.mode==CAST || u.mode==PREVIEW) {
        int pending=u.auth.phase!=READY;
        if (link_tick(&u.auth,&cfg)) dirty=1;
        if (pending && u.auth.phase==READY) linked_library();
    }
    if ((u.mode==CAST || u.mode==PREVIEW) && u.auth.phase==READY) {
        int loading=u.loading;
        if (catalog_poll(&u)) dirty=1;
        if (loading && !u.loading && !u.error && location(&u)->kind!=LIBRARIES) {
            for (int i=0;i<u.page.count;++i) {
                struct pv_item *it=&u.page.items[i];
                if (it->has_watch_state || (it->kind!=PV_MOVIE && it->kind!=PV_EPISODE)) continue;
                const struct pv_resume_entry *e=pv_resume_find(&store,cfg.base,it->id);
                if (e) it->resume_seconds=e->seconds;
            }
        }
        if (u.player) poll_player();
    }
    if (u.settings) refresh_tv_options();
    if (!probing) controls();
    int visible=u.player && !stopped && (u.paused || u.popup || u.seek>=0 || now<controls_until);
    if (u.controls!=visible) { u.controls=visible; dirty=1; }
    if (!visible) {u.popup=0;u.action=2;}
    if (u.mode==SIGNAL_TEST && now-last_card>=33) { last_card=now; dirty=1; }
    int send=u.mode==CAST || u.mode==SIGNAL_TEST || (mapped && u.mode==MENU);
    int repaint=dirty;
    if (dirty) {
        frame=draw(&u);
        if (!frame) return 0;
        dirty=0;
        if (window && !IsIconic(window)) InvalidateRect(window,NULL,FALSE);
    }
    // Refresh static menus for a late or reconnected consumer.
    if (send && frame && (repaint || now-last_publish>=500)) {
        if (!tv_publish(frame)) return 0;
        last_publish=now;
    }
    // Maintain the in-game feed above even when Windows can draw faster.
    // A late menu poll or repaint must never count as a new movie frame.
    int playing=u.mode==CAST && u.player && u.frame_ready && !stopped &&
                !u.paused && u.seek<0 && u.status.state==VIDEO_PLAYING;
    uint32_t game=0;
    uint64_t box=playing && mapped && !probing && !u.alternate_dir ? tv_panel_bounds(&game) : 0;
    int presented=panel_tick(normal,game,box,frame,repaint);
    if (mapped) tv_count_video(playing?1:u.player?2:0,playing && generation!=previous_generation,presented);
    return 1;
}

static void wait_for_work(HANDLE host)
{
    HANDLE handles[2], ready=u.player?video_frame_event():NULL;
    DWORD count=0;
    if (host) handles[count++]=host;
    if (ready) handles[count++]=ready;
    // Wake on presentation, messages or host exit. Keep the input/status timeout.
    MsgWaitForMultipleObjects(count,handles,FALSE,12,QS_ALLINPUT);
}

// Only accepts an isolated local fixture, never the normal settings paths.
static int probe(void)
{
    if (!start(CAST)) return 1;
    int phase=0,shown=0;
    unsigned seen=0, last=0;
    ULONGLONG first=0, end=GetTickCount64()+25000;
    while (GetTickCount64()<end) {
        if (!tick() || u.error || u.status.state==VIDEO_FAILED || u.auth.phase==ISSUE) break;
        if (u.auth.phase!=READY) { Sleep(12); continue; }
        if (!u.loading && u.page.count && phase==0) {
            navigate(LEFT); navigate(DOWN); navigate(OK);
            if(!u.search_open) break;
            navigate(OK); navigate(RIGHT); navigate(OK);
            if(strcmp(u.query,"AB"))break;
            navigate(EXTRA); navigate(BACK);
            if(u.rail||u.search_open||strcmp(u.query,"A"))break;
            navigate(RIGHT);
            if(location(&u)->row!=1)break;
            navigate(OK); phase=1;
        }
        else if (!u.loading && u.page.count && phase==1 && location(&u)->kind==MOVIES) { navigate(OK); phase=2; }
        else if (u.player && u.frame_ready && generation!=last) {
            if (!first) first=now;
            if (u.controls) shown=1;
            last=generation; seen++;
            if (now-first>=3000 && seen>=12 && u.status.has_position && u.status.position_seconds>=5) {
                if (!shown || u.controls || !u.has_cover[0] || u.status.direct!=(u.high==2)) break;
                navigate(OK);
                if (!u.controls || u.paused) break;
                navigate(OK);
                Sleep(400);
                if (!tick() || !u.paused || u.status.state!=VIDEO_PAUSED || u.saved!=1) break;
                controls_until=0;
                if(!tick()||!u.controls)break;
                navigate(LEFT);navigate(LEFT);navigate(LEFT);
                if(u.action!=SPEAKER_BUTTON)break;
                navigate(LEFT);navigate(OK);
                if(u.popup!=2 || option_count()<3)break;
                navigate(DOWN);navigate(DOWN);
                if(u.option!=2 || u.mode!=CAST)break;
                navigate(BACK);
                if(u.popup || u.action!=7)break;
                navigate(RIGHT);navigate(RIGHT);navigate(RIGHT);navigate(RIGHT);
                if(u.action!=2)break;
                navigate(RIGHT);navigate(RIGHT);navigate(RIGHT);navigate(OK);
                if(u.popup!=1)break;
                navigate(BACK); if(u.popup || !u.player) break;
                if(u.chapters.count!=3 || u.chapters.seconds[2]!=9) break;
                navigate(LEFT);navigate(LEFT);navigate(LEFT);
                navigate(OK);
                Sleep(400);
                if (!tick() || u.paused || u.status.state!=VIDEO_PLAYING) break;
                if(u.status.direct) {
                    int prior=u.status.audio_track;
                    navigate(RIGHT);navigate(RIGHT);navigate(RIGHT);navigate(OK);
                    navigate(OK);navigate(DOWN);navigate(OK);navigate(BACK);
                    navigate(RIGHT);navigate(OK);
                    Sleep(950);
                    if(!tick())break;
                    printf("Direct controls: audio %d -> %d/%d, captions %d/%d, speed %d%%\n",prior,
                        u.status.audio_track,u.status.audio_tracks,u.status.subtitle_track,
                        u.status.subtitle_tracks,u.status.rate_percent);
                    if(u.status.rate_percent!=125 || !u.status.subtitle_track ||
                        u.status.audio_tracks<2 || u.status.audio_track==prior)break;
                }
                printf("PROBE OK  %u decoded frames, %ux%u to %dx%d, HUD auto-hide, restore, pause/resume OK\n",seen,u.w,u.h,WIDTH,HEIGHT);
                fflush(stdout); return 0;
            }
        }
        wait_for_work(NULL);
    }
    fprintf(stderr,"Probe failed (step %d, catalog %d, player %d, frames %u).\n",phase,u.error,u.status.state,seen);
    return 1;
}

static void click_at(HWND h, LPARAM pos)
{
    RECT r;
    GetClientRect(h,&r);
    int w=min(r.right,r.bottom*WIDTH/HEIGHT),ht=w*HEIGHT/WIDTH;
    if (!w || !ht) return;
    int x=((int)LOWORD(pos)-(r.right-w)/2)*WIDTH/w;
    int y=((int)HIWORD(pos)-(r.bottom-ht)/2)*HEIGHT/ht;
    if (x<0 || x>=WIDTH || y<0 || y>=HEIGHT) return;
    if (u.settings) { settings_click(x,y); return; }
    if (has_tv_settings(&u)) {
        if (u.player && u.controls && x>=(u.pad?241:285) && x<400 && y>=512) {
            navigate(TV_SETTINGS);
            return;
        }
        if (u.pad && !u.player && y>=474 && y<=515 && x>=38 && x<922) {
            if(x>=729)navigate(TV_SETTINGS);
            else if(x>=581)navigate(RELOAD);
            else if(x>=474)navigate(EXTRA);
            else if(x>=350)navigate(SERVERS);
            else if(x>=255)navigate(BACK);
            else if(x>=160)navigate(OK);
            return;
        }
    }
    u.pad=0;
    dirty=1;
    if (u.mode==MENU) {
        if (x>=64 && x<575 && y>=157 && y<157+4*64 && (y-157)%64<55) {
            u.choice=(y-157)/64;
            navigate(OK);
        }
    } else if (u.auth.phase!=READY) {
        if (u.auth.phase==PICK && x>=64 && x<575 && y>=151 && y<379 && (y-151)%57<50) {
            int i=4*(u.auth.choice/4)+(y-151)/57;
            if (i<u.auth.count) { u.auth.choice=i; navigate(OK); }
        } else if (u.auth.phase==CODE && y>458 && x>600) navigate(RELOAD);
        else if (u.auth.phase==PICK && y>458 && x>700) navigate(EXTRA);
        else if (u.auth.phase==CONFIRM_FORGET && y>458) navigate(x>600?OK:BACK);
        else if (u.auth.phase==ISSUE) navigate(u.auth.remembered && y>458 && x>700?EXTRA:OK);
    } else if (u.player) transport_click(x,y);
    else if (u.mode==SIGNAL_TEST) navigate(OK);
    else if(u.search_open){
        if(x>=144&&x<724&&y>=232&&y<416){
            u.letter=(x-144)/58+10*((y-232)/46); navigate(OK);
        }else if(y>458)navigate(BACK);
    }else if(x>=38&&x<=89&&y>=150&&y<390)rail_action((y-150)/48);
    else if(y>=474 && y<=515 && x>=38 && x<922) {
        if(x>=800 && has_tv_settings(&u))navigate(TV_SETTINGS);
        else if(x>=695)navigate(RELOAD);
        else if(x>=595)navigate(EXTRA);
        else if(x>=479)navigate(SERVERS);
        else if(x>=331)navigate(BACK);
        else if(x>=194)navigate(OK);
    } else if (u.error) navigate(OK);
    else if (x>=114 && y>=214 && y<=395 && !u.loading && (x-114)%183<176) {
        int i=max(0,location(&u)->row-3)+(x-114)/183;
        if (i<u.page.count+(location(&u)->kind==LIBRARIES)) {
            u.rail=0;
            location(&u)->row=i;
            navigate(OK);
        }
    }
}

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_MOUSEMOVE: {
        static LPARAM last_pos;
        if (l!=last_pos && u.player && GetForegroundWindow()==h) {u.pad=0;wake_controls();}
        last_pos=l;
        return 0;
    }
    case WM_CHAR:
        if(u.search_open && (w==8 || w>=32)){ u.pad=0; type_query((wchar_t)w); return 0; }
        return DefWindowProcW(h,m,w,l);
    case WM_CLOSE: done=1; return 0;
    case WM_LBUTTONUP: click_at(h,l); return 0;
    case WM_RBUTTONUP: navigate(BACK); return 0;
    case WM_MOUSEWHEEL: navigate(GET_WHEEL_DELTA_WPARAM(w)>0?UP:DOWN); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc=BeginPaint(h,&ps);
        RECT r; GetClientRect(h,&r);
        FillRect(dc,&r,(HBRUSH)GetStockObject(BLACK_BRUSH));
        if (frame && r.right && r.bottom) {
            int x=min(r.right,r.bottom*WIDTH/HEIGHT),y=x*HEIGHT/WIDTH;
            BITMAPINFO bi={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=WIDTH,.biHeight=-HEIGHT,
                            .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
            StretchDIBits(dc,(r.right-x)/2,(r.bottom-y)/2,x,y,0,0,WIDTH,HEIGHT,frame,&bi,DIB_RGB_COLORS,SRCCOPY);
        }
        EndPaint(h,&ps); return 0;
    }
    default: return DefWindowProcW(h,m,w,l);
    }
}

static DWORD parent_pid(const wchar_t *arg)
{
    if (!arg || !*arg) return 0;
    DWORD pid=0;
    for (unsigned i=0;arg[i];++i) {
        if (i>=10 || arg[i]<L'0' || arg[i]>L'9') return 0;
        DWORD digit=(DWORD)(arg[i]-L'0');
        if (pid>(MAXDWORD-digit)/10) return 0;
        pid=pid*10+digit;
    }
    return pid==GetCurrentProcessId()?0:pid;
}

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE prev,wchar_t *args,int show)
{
    (void)prev; (void)args;
    int argc=0,result=0;
    wchar_t **argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    if (!argv) return 1;
    probing=argv && argc==3 && !wcscmp(argv[1],L"--probe");
#ifdef TV_LINK_TEST
    if (argc!=4 || wcscmp(argv[1],L"--link-probe") || !link_test_host(argv[3])) {
        LocalFree(argv);
        return 1;
    }
    probing=2;
#endif
    int setup=argc==2 && !wcscmp(argv[1],L"--menu");
    from_tv=argc>=2 && !wcscmp(argv[1],L"--from-tv");
    DWORD pid=from_tv && argc==3?parent_pid(argv[2]):0;
    if ((argc!=1 && !probing && !setup && !pid) || !paths(probing?argv[2]:NULL)) {
        LocalFree(argv);
        warning(L"Start Plex6.exe from a short local path. See README.md for setup.");
        return 1;
    }
    LocalFree(argv);
    HANDLE host=NULL, singleton=NULL, cast_event=NULL;
    if (from_tv) {
        // This handle tracks the original host even if Windows later reuses its PID.
        host=OpenProcess(SYNCHRONIZE,FALSE,pid);
        if (!host) return 1;
        if (WaitForSingleObject(host,0)!=WAIT_TIMEOUT) { CloseHandle(host); return 0; }
    }
    if (!probing) {
        // Create the optional auto-reset event first so concurrent starts cannot
        // signal a half-initialized player before it owns an event handle.
        cast_event=CreateEventW(NULL,FALSE,FALSE,L"Local\\Plex6-Cast-0.2");
        singleton=CreateMutexW(NULL,FALSE,L"Local\\Plex6-Player-0.2");
        if (!singleton || GetLastError()==ERROR_ALREADY_EXISTS) {
            if (singleton && from_tv && cast_event) SetEvent(cast_event);
            result=singleton?0:1;
            if (singleton) CloseHandle(singleton);
            if (cast_event) CloseHandle(cast_event);
            if (host) CloseHandle(host);
            warning(result?L"Cannot reserve the Plex6 player in this Windows session.":L"Plex6 is already open.");
            return result;
        }
    }
    load_theme();
    u.volume=u.restore_volume=50; u.high=1; u.seek=-1; dirty=1;
    if (probing) result=probe();
    else {
        SetProcessDPIAware();
        WNDCLASSW wc={.lpfnWndProc=proc,.hInstance=instance,.lpszClassName=L"Plex6",
        .hCursor=LoadCursorW(NULL,IDC_ARROW),.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(104))};
        DWORD style=WS_OVERLAPPEDWINDOW;
        RECT r={0,0,WIDTH,HEIGHT};
        AdjustWindowRect(&r,style,FALSE);
        if (!RegisterClassW(&wc)) { result=1; goto cleanup; }
        window=CreateWindowW(wc.lpszClassName,L"Plex6  |  Plex for Vodka Continued",style,
            CW_USEDEFAULT,CW_USEDEFAULT,r.right-r.left,r.bottom-r.top,NULL,NULL,instance,NULL);
        if (!window) { result=1; goto cleanup; }
        if (from_tv) {
            if (!start(CAST)) { result=1; goto cleanup; }
        } else if (!setup && GetFileAttributesW(runner)!=INVALID_FILE_ATTRIBUTES) start(CAST);
        ULONGLONG started=GetTickCount64();
        ShowWindow(window,from_tv?SW_SHOWMINNOACTIVE:show);
        while (!done) {
            if (host && (WaitForSingleObject(host,0)!=WAIT_TIMEOUT ||
                         (!tv_reader_seen() && GetTickCount64()-started>=25000))) break;
            MSG msg;
            while (PeekMessageW(&msg,NULL,0,0,PM_REMOVE)) {
                if (msg.message==WM_QUIT) { done=1; break; }
                TranslateMessage(&msg); DispatchMessageW(&msg);
            }
            if (done) break;
            if (cast_event && WaitForSingleObject(cast_event,0)==WAIT_OBJECT_0) request_cast();
            if (!done && !tick()) { warning(L"Cannot update the TV surface. Close the game and retry."); result=1; break; }
            wait_for_work(host);
        }
    }
cleanup:
    panel_close();
    if (window) DestroyWindow(window);
    leave();
    tv_close();
    link_finish(); video_shutdown(); catalog_finish(); history_finish(); view_destroy();
    if (cast_event) CloseHandle(cast_event);
    if (host) CloseHandle(host);
    if (singleton) CloseHandle(singleton);
    return result;
}



