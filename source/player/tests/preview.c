// Render sample screens without contacting Plex or opening a TV file.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "../ui.h"
#include "../skin.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
static struct ui u;
static void check_brand(const uint8_t *pixels,int x,int y,int w,int h)
{
    unsigned white=0,gold=0;
    for(int j=0;j<h;j++)for(int i=0;i<w;i++){
        const uint8_t *p=pixels+4*((y+j)*WIDTH+x+i);
        if(p[2]>218 && p[1]>218 && p[0]>218) white++;
        if(p[2]>200 && p[1]>129 && p[0]<55) gold++;
    }
    // The p and 6 counters should reveal the underlying dark header.
    const uint8_t *p=pixels+4*((y+h/2)*WIDTH+x+w*15/100);
    const uint8_t *six=pixels+4*((y+h*72/100)*WIDTH+x+w*78/100);
    if(white<600 || gold<60 || p[2]>130 || six[2]>160) {
        fprintf(stderr,"Wordmark test failed (%u white, %u gold, counters %u %u)\n",white,gold,p[2],six[2]);
        exit(3);
    }
}
static void snapshot(const char *file)
{
    const uint8_t *pixels=draw(&u);
    FILE *f=fopen(file,"wb");
    if (!pixels || !f || fwrite(pixels,4,WIDTH*HEIGHT,f)!=WIDTH*HEIGHT || fclose(f)) exit(1);
    if(!strcmp(file,"library.bgra"))check_brand(pixels,39,19,BRAND_W,BRAND_H);
    if(!strcmp(file,"transport.bgra"))check_brand(pixels,40,18,PLAYER_W,PLAYER_H);
}
static void picture_checks(void)
{
    // A deterministic test card in the decoded frame. Rendering, including
    // on pause, must never modify it or apply a filter more than once.
    u.controls=u.paused=u.popup=0;
    u.player=u.frame_ready=1;
    u.status.state=VIDEO_PLAYING;
    u.seek=-1;
    u.w=WIDTH; u.h=HEIGHT;
    memset(u.pixels,128,WIDTH*HEIGHT*4);
    u.picture=picture_defaults;
    assert(draw(&u)==u.pixels);
    u.picture.value[PIC_LINES]=4;
    const uint8_t *out=draw(&u);
    assert(out!=u.pixels && out[0]==128 && out[3]==255 && out[4*WIDTH]==77);
    assert(draw(&u)[4*WIDTH]==77 && u.pixels[4*WIDTH]==128);
    u.picture=picture_defaults;
    u.picture.value[PIC_BRIGHT]=50;
    assert(draw(&u)[0]==64);
    u.picture=picture_defaults;
    u.picture.value[PIC_TEMP]=20;
    out=draw(&u);
    assert(out[0]==96 && out[1]==128 && out[2]==160);
    u.picture=picture_defaults;
    u.picture.value[PIC_GAMMA]=200;
    assert(draw(&u)[0]==181);
    u.picture=picture_defaults;
    u.picture.value[PIC_SAT]=0;
    u.pixels[0]=u.pixels[1]=0; u.pixels[2]=255;
    out=draw(&u);
    assert(out[0]==54 && out[1]==54 && out[2]==54);
    u.picture=picture_defaults;
    u.picture.value[PIC_CONTRAST]=50;
    assert(draw(&u)[0]==64);
    u.picture=picture_defaults;
    u.w=200; u.h=120;
    const int widths[]={900,200,800,960};
    for(int i=0;i<=SCALE_STRETCH;i++) {
        u.picture.value[PIC_SCALE]=(uint8_t)i;
        out=draw(&u)+4*WIDTH*(HEIGHT/2);
        int edge=(WIDTH-widths[i])/2;
        assert(out[4*edge]==128 && (!edge || out[4*(edge-1)]==0));
    }
}
int main(void)
{
    u.mode=MENU;
    u.picture=picture_defaults;
    u.seek=-1;
    snapshot("home.bgra");
    u.mode=SIGNAL_TEST;
    snapshot("signal.bgra");
    u.mode=CAST;
    u.connected=u.tv_focus=1;
    u.high=u.pad=1;
    u.auth.phase=CODE;
    strcpy(u.auth.code,"K7MX");
    u.auth.seconds=107;
    snapshot("link.bgra");
    u.auth.phase=PICK; u.auth.count=2;
    strcpy(u.auth.names[0],"Home cinema");
    strcpy(u.auth.names[1],"Archive");
    snapshot("servers.bgra");
    u.auth.phase=READY;
    u.page.count=u.page.total=3;
    strcpy(u.page.items[0].title,"Movies");
    strcpy(u.page.items[1].title,"TV Shows");
    u.page.items[1].kind=PV_SHOW;
    strcpy(u.page.items[2].title,"Home Videos");
    u.page.items[0].item_count=45;
    u.page.items[1].item_count=29;
    u.page.items[2].item_count=13;
    for(int i=0;i<3;i++)u.page.items[i].count_known=1;
    u.continuing.duration_ms=6000000;
    u.continuing.resume_seconds=3300;
    u.stack[0].row=1;
    snapshot("library.bgra");
    u.settings=u.tv_options=1;
    u.settings_row=PIC_BRIGHT;
    snapshot("picture.bgra");
    u.settings=0;
    u.search_open=1; snapshot("search.bgra"); u.search_open=0;
    u.pad=0; snapshot("desktop.bgra"); u.pad=1;
    memset(&u.page,0,sizeof u.page);
    u.depth=1;
    u.stack[1].kind=MOVIES;
    u.stack[1].row=1;
    strcpy(u.stack[1].parent.title,"Movies");
    u.page.count=4;
    u.page.total=108;
    strcpy(u.page.items[0].title,"Night crossing");
    strcpy(u.page.items[1].title,"The long drive south");
    u.page.items[1].resume_seconds=3312;
    strcpy(u.page.items[2].title,"Sands of November");
    strcpy(u.page.items[3].title,"Radio hundred");
    snapshot("titles.bgra");
    u.player=u.paused=u.frame_ready=u.controls=1;
    u.volume=50;u.action=2;u.next_ready=1;
    u.selected.kind=PV_EPISODE;
    strcpy(u.selected.series,"Vice City Nights");
    strcpy(u.selected.title,"Neon Horizons");
    strcpy(u.selected.genre,"Action / Crime");
    strcpy(u.selected.rating,"TV-MA");
    u.selected.year=2025;u.selected.channels=6;
    u.selected.season_number=1;u.selected.episode_number=3;
    u.next.season_number=1;u.next.episode_number=4;
    strcpy(u.next.title,"The Last Run");
    u.selected.duration_ms=5320000;
    u.w=WIDTH;u.h=HEIGHT;
    memcpy(u.pixels,skin_background,WIDTH*HEIGHT*4);
    u.status.position_seconds=2535;
    u.status.audio_available=1;u.status.state=VIDEO_PAUSED;u.status.rate_percent=100;
    u.status.subtitle_tracks=2;u.status.audio_tracks=2;u.status.audio_track=1;
    u.chapters=(struct pv_chapters){.count=10,.seconds={0,897,1401,2034,2772,3278,3611,3974,4321,4751}};
    snapshot("transport.bgra");
    u.settings=1;
    u.settings_row=PIC_TEMP;
    u.picture.value[PIC_TEMP]=14;
    snapshot("picture-video.bgra");
    u.settings_tab=1;
    u.settings_row=TV_EV;
    u.tv_value[TV_BRIGHT]=100;
    u.tv_value[TV_GLOW]=u.tv_value[TV_RES]=1;
    u.tv_value[TV_FPS]=30;
    snapshot("tv-settings.bgra");
    u.settings=u.settings_tab=0;
    u.picture=picture_defaults;
    u.paused=u.controls=0;
    u.status.state=VIDEO_PLAYING;
    snapshot("hidden.bgra");
    if(draw(&u)!=u.pixels)return 2;
    u.seek=2;
    if(draw(&u)==u.pixels)return 2;
    u.seek=-1;u.status.state=VIDEO_EOF;
    if(draw(&u)==u.pixels)return 2;
    u.status.state=VIDEO_PLAYING;
    for(unsigned h=399;h<=400;h++){
        u.h=h;
        const uint8_t *out=draw(&u);
        unsigned top=(HEIGHT-h)/2;
        if(!out||out==u.pixels||memcmp(out+4*WIDTH*top,u.pixels,4*WIDTH*h))return 2;
        for(unsigned i=0;i<WIDTH*HEIGHT;i++){
            if(i>=top*WIDTH&&i<(top+h)*WIDTH)continue;
            if(memcmp(out+4*i,"\0\0\0\xff",4))return 2;
        }
    }
    u.h=HEIGHT;
    u.controls=1;u.pad=1;u.popup=2;u.action=7;u.mode=CAST;u.option=2;
    snapshot("more.bgra");
    u.pad=0;u.popup=1;u.action=5;u.option=0;
    snapshot("options.bgra");
    if(draw(&u)==u.pixels)return 2;
    picture_checks();
    view_destroy();
    return 0;
}
