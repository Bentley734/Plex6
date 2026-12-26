// Synthetic playback through the real LibVLC decoder. Build with pacing.py.
// SPDX-License-Identifier: GPL-3.0-or-later
#define _WIN32_WINNT 0x0a00
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ui.h"
#include "direct.h"
#include "net.h"
#ifndef NETSIX
#include "vsrf.h"
#endif

// Link no HTTP or Plex implementation. Every read is from the generated clip.
static uint8_t *clip;
static size_t size;
struct net_stream { size_t pos; };
int net_open_range(const char *url,const char *headers,uint64_t offset,uint64_t length,net_stream **s)
{
    (void)url; (void)headers;
    if (length!=size || offset>=size || !(*s=malloc(sizeof **s))) return NET_ESETUP;
    (*s)->pos=offset;
    return 0;
}
int net_open(const char *url,const char *headers,net_stream **s)
{
    return net_open_range(url,headers,0,size,s);
}
long long net_length(net_stream *s) { return size-s->pos; }
long net_read(net_stream *s,void *buf,size_t n)
{
    n=min(n,size-s->pos);
    memcpy(buf,clip+s->pos,n);
    s->pos+=n;
    return (long)n;
}
void net_close(net_stream *s) { free(s); }
int pv_video_prepare_direct(const struct pv_config *cfg,const char *id,struct pv_video_request *r)
{
    (void)cfg; (void)id; (void)r;
    return PV_OK;
}
int pv_video_prepare_quality(const struct pv_config *cfg,const char *id,int seconds,
                             enum pv_quality quality,struct pv_video_request *r)
{
    (void)cfg; (void)id; (void)seconds; (void)quality; (void)r;
    return PV_RESPONSE;
}
void pv_video_stop_session(const struct pv_video_request *r) { (void)r; }
const char *pv_error_text(int error) { (void)error; return "Unexpected transcode fallback"; }

static struct ui u;
static LARGE_INTEGER freq;
static double now(void)
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart/freq.QuadPart;
}
static int compare(const void *a,const void *b)
{
    double d=*(const double *)a-*(const double *)b;
    return (d>0)-(d<0);
}
static int opaque(void)
{
    for (size_t i=3;i<4*u.w*u.h;i+=4) if (u.pixels[i]!=255) return 0;
    return 1;
}

// Read the nine-bit source index, so repeat presentations cannot inflate fps.
static unsigned frame_number(void)
{
    unsigned number=0;
    for (unsigned i=0;i<9;i++) {
        unsigned x=(160+64*i)*u.w/1280,y=64*u.h/720;
        if (u.pixels[4*(y*u.w+x)]>127) number|=1u<<i;
    }
    return number;
}

#ifdef PANEL_PACING
#include "panel_fixture.inc"
#endif
static int measure(int fps)
{
    struct pv_config cfg={0};
    u.player=1; u.seek=-1;
    video_set_direct(1);
    video_set_volume(0);
    if (video_start(&cfg,"1")) return 1;
#if defined(NETSIX)
    // The phone plugin runs once per host update. Model 120 Hz so that the
    // consumer can sample a 60 Hz clip even when the two clocks drift.
    HANDLE timer=CreateWaitableTimerExW(NULL,NULL,2 /* high resolution */,TIMER_ALL_ACCESS);
    if (!timer) return 1;
    double next=now();
#elif !defined(BASELINE)
    HANDLE ready=video_frame_event();
    int wakes=0;
    if (!ready) return 1;
#endif
    double interval[512],first=0,last=0,warm=0,cost=0,deadline=now()+15;
    unsigned gen=0,start_gen=0,n=0,prior=0,skipped=0,repeat=0;
    while (now()<deadline && n<ARRAYSIZE(interval)) {
#if defined(NETSIX)
        double t=now();
        do next+=1./120; while (next<=t);
        LARGE_INTEGER delay={.QuadPart=-(LONGLONG)((next-t)*1e7)-1};
        if (!SetWaitableTimer(timer,&delay,0,NULL,NULL,FALSE) ||
            WaitForSingleObject(timer,1000)!=WAIT_OBJECT_0) return 1;
#elif defined(BASELINE)
        MsgWaitForMultipleObjects(0,NULL,FALSE,12,QS_ALLINPUT);
#else
        if (MsgWaitForMultipleObjects(1,&ready,FALSE,12,QS_ALLINPUT)==WAIT_OBJECT_0) ++wakes;
#endif
        double before=now();
        video_status(&u.status);
        if (u.status.state==VIDEO_FAILED || u.status.state==VIDEO_EOF) break;
        if (!video_frame(&gen,u.pixels,&u.w,&u.h) || u.status.state!=VIDEO_PLAYING) continue;
        u.frame_ready=1;
        const uint8_t *frame=draw(&u);
        if (!frame || !u.status.direct) return 1;
#ifndef NETSIX
        if (!tv_publish(frame)) return 1;
#ifdef PANEL_PACING
        if (!submit_test_picture(frame)) return 1;
#endif
#ifndef BASELINE
        if (frame!=u.pixels) { fprintf(stderr,"Expected unscaled video, got %ux%u\n",u.w,u.h); return 1; }
#endif
#endif
        double done=now();
        if (!warm) {
            if (!opaque()) { fputs("Non-opaque decode\n",stderr); return 1; }
            warm=done+1;
        }
        if (done<warm) continue;
        unsigned number=frame_number();
        if (!first) { first=last=done; start_gen=gen; prior=number; continue; }
        if (number==prior) { ++repeat; continue; }
        if (number<prior || number>=(unsigned)fps*7) return 1;
        skipped+=number-prior-1;
        prior=number;
        interval[n++]=1000*(done-last);
        cost+=1000*(done-before);
        last=done;
        if (done-first>=4) break;
    }
#if defined(NETSIX)
    CloseHandle(timer);
#elif !defined(BASELINE)
    if (wakes<2) { fputs("Missing frame notifications\n",stderr); return 1; }
#endif
    if (!n || last-first<4 || !opaque()) {
        fprintf(stderr,"Insufficient playback or invalid alpha (%s)\n",u.status.message);
        return 1;
    }
    qsort(interval,n,sizeof *interval,compare);
    double delivered=n/(last-first);
    printf("%ux%u, %.2f callbacks/s, %.2f distinct/s, %u skipped, %u repeated, "
           "p50/p95 %.2f/%.2f ms, mean copy+draw %.3f ms\n",
           u.w,u.h,(gen-start_gen)/(last-first),delivered,skipped,repeat,
           interval[n/2],interval[(95*n-1)/100],cost/n);
#if !defined(BASELINE) && !defined(NETSIX)
    return delivered<.85*fps || delivered>1.1*fps;
#else
    return 0;
#endif
}

int main(int argc,char **argv)
{
    if (argc!=2 || !QueryPerformanceFrequency(&freq)) return 1;
    FILE *f=fopen("clip.mp4","rb");
    if (!f || fseek(f,0,SEEK_END)) return 1;
    long length=ftell(f);
    if (length<=0 || length>64*1024*1024 || fseek(f,0,SEEK_SET)) return 1;
    size=(size_t)length;
    clip=malloc(size);
    if (!clip || fread(clip,1,size,f)!=size || fclose(f)) return 1;
#ifndef NETSIX
    wchar_t dir[MAX_PATH];
    DWORD len=GetCurrentDirectoryW(ARRAYSIZE(dir),dir);
    if (!len || len>=ARRAYSIZE(dir) || !tv_open(dir)) return 1;
#ifdef PANEL_PACING
    if (!open_test_panel()) return 1;
#endif
#endif
    int rc=measure(atoi(argv[1]));
    video_shutdown();
    view_destroy();
#ifndef NETSIX
#ifdef PANEL_PACING
    if (!close_test_panel()) rc=1;
#endif
    tv_close();
#ifndef BASELINE
    if (video_frame_event()) rc=1;
#endif
#endif
    free(clip);
    return rc;
}
