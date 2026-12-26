// Plex6 interface. Cache the background across draws, including during playback.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "skin.h"
static float clamp01(float a) { return fminf(1.f,fmaxf(0.f,a)); }
static float ease(float n) { n=clamp01(n); return n*n*(3.f-2.f*n); }
static void select_theme(int id)
{
    if ((unsigned)id>=THEME_COUNT) id=THEME_SUNSET;
    if (style==&styles[id]) return;
    style=&styles[id];
    if (id==THEME_MINIMAL) {
        memset(scene,0,sizeof scene);
    } else if (id==THEME_NIGHT) {
        memcpy(scene,skin_night,sizeof scene);
    } else if (id==THEME_PLEX) {
        // A faint pair of folded chevrons in amber light behind the library.
        for(int y=0;y<HEIGHT;y++) for(int x=0;x<WIDTH;x++){
            float dx=(x-875.f)/630.f,dy=(y-105.f)/470.f;
            float glow=clamp01(1-dx*dx-dy*dy);
            float k=x+fabsf(y-248.f)*.64f;
            float stripe=clamp01((k-698)/98.f)*clamp01(797-k)
                       +clamp01((k-852)/152.f)*clamp01(1005-k);
            unsigned base=lerp(BG,0x383126,glow*glow);
            scene[y][x]=lerp(base,0xbd8525,stripe*(.018f+.12f*glow));
        }
    } else {
        for(int y=0;y<HEIGHT;y++) for(int x=0;x<WIDTH;x++){
            float t=1.f-ease((x-136.f-y*.00125f*y)/(371.f-y*.24f));
            float v=.37f*ease((y-300)/250.f);
            scene[y][x]=lerp(skin_background[y][x],0x121429,t*.98f+v*(1-t));
        }
    }
}
static float sdf(float i,float j,float w,float h,float r)
{
    float x=fabsf(i-w*.5f)-w*.5f+r,y=fabsf(j-h*.5f)-h*.5f+r;
    return fminf(fmaxf(x,y),0.f)+sqrtf(fmaxf(x,0.f)*fmaxf(x,0.f)+fmaxf(y,0.f)*fmaxf(y,0.f))-r;
}
static void tint(int x,int y,unsigned color,float alpha)
{
    if ((unsigned)x<WIDTH && (unsigned)y<HEIGHT && alpha>0.f)
        px[y*WIDTH+x]=lerp(px[y*WIDTH+x],color,alpha);
}
// Gradient fill, hairline inset edge and optional soft outside shadow.
static void pane(int x,int y,int w,int h,float r,unsigned a,unsigned b,float alpha,
                 unsigned edge,float stroke,float line_alpha,int halo)
{
    GdiFlush();
    if(is_theme(THEME_MINIMAL)||is_theme(THEME_PLEX))halo=0;
    int pad=halo?17:1;
    for(int j=max(-y,-pad);j<min(HEIGHT-y,h+pad);j++) for(int i=max(-x,-pad);i<min(WIDTH-x,w+pad);i++){
        float d=sdf(i+.5f,j+.5f,(float)w,(float)h,r);
        if (d>0 && halo) {
            float k=clamp01(1-d/17);
            tint(x+i,y+j,halo==1?BG:lerp(is_theme(THEME_NIGHT)?SEA:0xff845a,HOT,i/(float)w),k*k*(halo==1?.38f:.35f));
        }
        if (d>.5f) continue;
        float t=.62f*i/w+.38f*j/h;
        tint(x+i,y+j,a==b?a:lerp(a,b,t),alpha*clamp01(.5f-d));
        if(stroke) tint(x+i,y+j,edge,line_alpha*clamp01(.5f-d)*clamp01(d+stroke+.5f));
    }
}
static void glass(int x,int y,int w,int h,int r,float opacity)
{
    int flat=is_theme(THEME_MINIMAL)||is_theme(THEME_PLEX);
    pane(x,y,w,h,flat?min(r,6):r,style->panel,style->panel2,flat?1:opacity,
        EDGE,flat?1.f:1.4f,is_theme(THEME_MINIMAL)?.57f:.34f,1);
}
static void focus_panel(int x,int y,int w,int h,int r)
{
    if(is_theme(THEME_MINIMAL) || is_theme(THEME_PLEX)) {
        pane(x,y,w,h,min(6,r),GOLD,HOT,1,GOLD,1,1,0);
        return;
    }
    pane(x-5,y-5,w+10,h+10,r+5,is_theme(THEME_NIGHT)?SEA:GOLD,HOT,1,WHITE,1,.30f,2);
    pane(x-3,y-3,w+6,h+6,r+3,INK,INK_DIM,1,0,0,0,0);
    pane(x,y,w,h,r,GOLD,HOT,1,WHITE,1.5f,.50f,0);
}
static void line(float x,float y,float xx,float yy,float radius,unsigned color)
{
    GdiFlush();
    float dx=xx-x,dy=yy-y,scale=1.f/fmaxf(.0001f,dx*dx+dy*dy);
    for (int j=(int)(fminf(y,yy)-radius-1);j<=fmaxf(y,yy)+radius+1;j++)
        for (int i=(int)(fminf(x,xx)-radius-1);i<=fmaxf(x,xx)+radius+1;i++){
            float sx=i+.5f-x,sy=j+.5f-y,f=clamp01((sx*dx+sy*dy)*scale);
            sx-=f*dx; sy-=f*dy;
            tint(i,j,color,clamp01(radius+.5f-sqrtf(sx*sx+sy*sy)));
        }
}
static void disc(int x,int y,int r,unsigned c,float stroke)
{
    pane(x-r,y-r,2*r,2*r,r,c,c,stroke?0:1,c,stroke,1,0);
}
static void centered(int x,int cy,int w,int size,int bold,unsigned c,const char *s)
{
    text(x,cy-(size+12)/2,w,size,bold,2,c,s);
}
static void left(int x,int cy,int w,int size,int bold,unsigned c,const char *s)
{
    text(x,cy-(size+12)/2,w,size,bold,0,c,s);
}
static void wordmark(int x,int y,int player)
{
    GdiFlush();
    for(int j=0;j<(player?PLAYER_H:BRAND_H);j++) for(int i=0;i<(player?PLAYER_W:BRAND_W);i++) {
        // The original artwork has white and gold ink on charcoal (18,18,18).
        // Recover both coverages when compositing so the sky shows through
        // the counters and the antialiased edges have no dark box or fringe.
        uint32_t c=player?skin_player_wordmark[j][i]:skin_wordmark[j][i];
        int r=(c>>16)&255,b=c&255;
        float gold=clamp01((r-b-2.f)/234.f);
        float white=clamp01((b-20.f+18.f*gold)/233.f);
        float alpha=gold+white;
        if(alpha>0.f) tint(x+i,y+j,lerp(0xffffff,style->logo,gold/alpha),clamp01(alpha));
    }
}
static void brand(const struct ui *u)
{
    wordmark(39,19,0);
    glass(602,25,320,41,10,.72f);
    const char *status=u->mode==PREVIEW?"PC   /   PREVIEW":u->mode==MENU?"TV   /   SETUP":
        u->tv_focus?"TV  /  CONTROLLER":u->connected?"TV  /  CONNECTED":"WAITING FOR TV";
    centered(608,45,155,15,1,SEA,status);
    pane(767,36,1,19,0,TEXT_DIM,TEXT_DIM,.44f,0,0,0,0);
    unsigned icon=TEXT_DIM;
    disc(791,45,10,icon,1.6f); disc(791,43,3,icon,0);
    pane(785,48,12,5,2.5f,icon,icon,1,0,0,0,0);
    SYSTEMTIME t; GetLocalTime(&t); char clock[28];
    snprintf(clock,sizeof clock,"%u:%02u %s",t.wHour%12?t.wHour%12:12,t.wMinute,t.wHour<12?"AM":"PM");
    centered(805,45,76,16,0,WHITE,clock);
    int live=u->connected||u->mode==PREVIEW;
    GdiFlush();
    for(int j=-14;j<=0;j++) for(int i=-11;i<=11;i++){
        float rad=sqrtf((float)(j*j+i*i));
        if(abs(i)>-j*1.12f) continue;
        float d=fminf(fabsf(rad-13),fabsf(rad-7.5f));
        tint(897+i,52+j,live?icon:EDGE,clamp01(1.7f-d));
    }
    disc(897,50,2,live?WHITE:PEACH,0);
}
static void keytag(int x,int cy,const char *key,unsigned color,int w)
{
    color=button_color(color);
    if (!strcmp(key,"+")) {
        pane(x+7,cy-11,8,22,2,color,color,.94f,0,0,0,0);
        pane(x,cy-4,22,8,2,color,color,.94f,0,0,0,0);
        line(x+11,cy-9,x+11,cy+9,2.5f,style->panel);
        line(x+2,cy,x+20,cy,2.5f,style->panel);
        return;
    }
    int round=w==23;
    pane(x,cy-(round?11:9),w,round?23:19,round?11.5f:5,0,0,0,color,1.6f,1,0);
    centered(x,cy,w,round?15:12,1,color,key);
}
static void prompt(int x,const char *key,const char *word,int width,int w,unsigned c)
{
    keytag(x,494,key,c,w);
    left(x+w+8,494,width,16,0,WHITE,word);
}
static void tray(void) { glass(38,474,884,41,10,.87f); }
static void settings_hint(int x,int y,int size)
{
    keytag(x,y,"Y",0xffcf47,23);
    left(x+31,y,92,size,1,WHITE,"Settings");
}
static void prompts(const struct ui *u,const char *first,const char *select,const char *extra,const char *reload)
{
    tray();
    if(u->pad && has_tv_settings(u)){
        if(first)prompt(57,"+",first,74,22,TEXT_DIM);
        if(select)prompt(170,"A",select,66,23,0x60c66c);
        prompt(267,"B","Back",60,23,0xf14c58);
        prompt(362,"LB","Servers",76,27,TEXT_DIM);
        if(extra)prompt(489,"X",extra,61,23,0x379bff);
        if(reload)prompt(605,"RB",reload,80,28,TEXT_DIM);
        settings_hint(764,494,16);
    }else if(u->pad){
        if(first)prompt(80,"+",first,74,22,TEXT_DIM);
        if(select)prompt(198,"A",select,75,23,0x60c66c);
        prompt(303,"B","Back",60,23,0xf14c58);
        if(u->auth.phase==READY && !u->search_open && (u->mode==CAST||u->mode==PREVIEW))prompt(398,"LB","Servers",106,27,TEXT_DIM);
        if(extra)prompt(709,"X",extra,68,23,0x379bff);
        if(reload)prompt(816,"Y",reload,72,23,0xffcf47);
    } else if(has_tv_settings(u)){
        if(first)prompt(50,"← ↑ ↓ →",first,75,60,TEXT_DIM);
        if(select)prompt(199,"Enter",select,79,45,TEXT_DIM);
        prompt(333,"Backspace","Back",54,79,TEXT_DIM);
        prompt(481,"S","Servers",72,23,TEXT_DIM);
        if(extra)prompt(599,"X",extra,62,23,TEXT_DIM);
        if(reload)prompt(699,"R",reload,68,23,TEXT_DIM);
        settings_hint(802,494,16);
    } else {
        if(first)prompt(54,"← ↑ ↓ →",first,75,60,TEXT_DIM);
        if(select)prompt(202,"Enter",select,84,45,TEXT_DIM);
        prompt(337,"Backspace","Back",55,79,TEXT_DIM);
        if(u->auth.phase==READY && !u->search_open && (u->mode==CAST||u->mode==PREVIEW))prompt(486,"S","Servers",82,23,TEXT_DIM);
        if(extra)prompt(709,"X",extra,68,23,0x52acff);
        if(reload)prompt(816,"Y",reload,72,23,0xffcf47);
    }
}
static void bottom(const char *a,const char *b)
{
    tray(); left(60,494,621,15,0,WHITE,a); text(682,480,218,15,1,1,SEA,b);
}
static void row(int y,int h,int selected,const char *label,const char *extra)
{
    if(selected)focus_panel(64,y+2,511,h-4,10);
    else glass(64,y+2,511,h-4,10,.85f);
    unsigned c=selected?INK:WHITE;
    left(83,y+h/2,423,21,1,c,label);
    if (extra) text(425,y+6,126,18,1,1,c,extra);
    else centered(533,y+h/2-2,24,29,0,c,"›");
}
