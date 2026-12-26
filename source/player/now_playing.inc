// Plex6 in-video overlays, drawn over the current decoded frame only.
// SPDX-License-Identifier: GPL-3.0-or-later
static void frosted_video(void)
{
    if(is_theme(THEME_MINIMAL)) {
        box(0,0,WIDTH,78,0);
        box(40,338,880,172,0);
        box(0,510,WIDTH,30,0);
        box(40,338,880,1,EDGE);
        return;
    }
    // Sample only the areas behind the two panels. Interpolate a small box
    // filter so fine high-contrast detail doesn't interfere with the labels.
    static unsigned small[70][122];
    GdiFlush();
    for(int j=0;j<69;j++){
        if(j>11&&j<40) continue;
        for(int i=0;i<=120;i++){
            unsigned r=0,g=0,b=0;
            for(int k=0;k<8;k+=2)for(int l=0;l<8;l+=2){
                unsigned v=px[min(HEIGHT-1,8*j+k)*WIDTH+min(WIDTH-1,i*8+l)];
                r+=(v>>16)&255;g+=(v>>8)&255;b+=v&255;
            }
            small[j][i]=((r>>4)<<16)|((g>>4)<<8)|(b>>4);
        }
    }
    for(int y=0;y<HEIGHT;y++){
        int top=y<=77;
        if(!top&&y<313)continue;
        for(int x=0;x<WIDTH;x++){
            if(!top)tint(x,y,BG,.81f*ease((y-313)/224.f));
            float dist=top?-3:sdf(x+.5f-40,y+.5f-338,880,172,13);
            if(dist>.5f)continue;
            int i=x/8,j=y/8;
            float fx=(x%8)*.125f,fy=(y%8)*.125f;
            unsigned v=lerp(lerp(small[j][i],small[j][i+1],fx),lerp(small[j+1][i],small[j+1][i+1],fx),fy);
            unsigned base=lerp(v,BG,top?.73f:.79f);
            tint(x,y,base,clamp01(.5f-dist));
            if(top&&y==76)tint(x,y,WHITE,.25f);
            else if(!top&&dist>-2.2f){
                float a=clamp01(1-(x-40)/398.f-(y-338)/182.f),b=clamp01(1-(920-x)/384.f-(510-y)/180.f);
                unsigned c=lerp(lerp(EDGE,HOT,a),SEA,b);
                tint(x,y,c,(.42f+.53f*(a+b))*clamp01(2.1f+dist)*clamp01(.5f-dist));
            }
        }
    }
}
static void triangle(int x,int y,int dir,int r,unsigned c)
{
    GdiFlush();
    for(int i=0;i<r*2;i++) for(int j=-r;j<=r;j++)
        tint(x+dir*(i-(r*2)/3),y+j,c,clamp01(r+.35f-fabsf((float)j)-i*.5f));
}
static void player_header(const struct ui *u)
{
    wordmark(40,18,1);
    pane(154,29,99,21,5,BG,style->panel2,.78f,PEACH,1.4f,1,0);
    centered(154,39,99,12,1,PEACH,"NOW PLAYING");
    SYSTEMTIME t; GetLocalTime(&t);
    char buf[128];
    snprintf(buf,sizeof buf,"%u:%02u %s",t.wHour%12?t.wHour%12:12,t.wMinute,t.wHour<12?"AM":"PM");
    text(755,16,165,16,1,1,WHITE,buf);
    snprintf(buf,sizeof buf,"%s   •   %u × %u   •   %s",
             u->status.direct?"DIRECT":u->high?"720p TARGET":"360p TARGET",u->w,u->h,
             u->volume_error?"VOLUME NOT SAVED":!u->status.audio_available?"AUDIO OFF":
             !u->volume?"MUTED":u->pad?"CONTROLLER":"KEYBOARD");
    text(362,39,558,11,0,1,TEXT_DIM,buf);
}
static int chip(int x,const char *label)
{
    if(!label||!*label)return x;
    int w=min(151,13+(int)strlen(label)*6);
    if(x+w>745)return x;
    pane(x,395,w,15,3,MUTED,TEXT_DIM,.18f,WHITE,.65f,.1f,0);
    centered(x,402,w,10,1,WHITE,label);
    return x+w+6;
}
static void media_labels(const struct ui *u)
{
    const struct pv_item *it=&u->selected;
    char title[160],detail[300],buf[100];
    const char *series=it->kind==PV_EPISODE?(it->series[0]?it->series:u->current.show_title):"";
    snprintf(title,sizeof title,"%s",*series?series:it->title); upper(title);
    left(60,362,675,22,1,WHITE,title);
    if(it->kind==PV_EPISODE && it->season_number && it->episode_number)
        snprintf(detail,sizeof detail,"Season %d  •  Episode %d   “%s”",it->season_number,it->episode_number,it->title);
    else if(it->kind==PV_EPISODE && *series)snprintf(detail,sizeof detail,"%s",it->title);
    else if(it->kind==PV_EPISODE)snprintf(detail,sizeof detail,"%s",u->current.season.title[0]?u->current.season.title:"Episode");
    else if(it->duration_ms>0)snprintf(detail,sizeof detail,"Movie   •   %lld min",(long long)(it->duration_ms/60000));
    else strcpy(detail,"Movie");
    left(60,383,679,14,0,TEXT_DIM,detail);
    int x=60;
    if(it->genre[0]){strcpy(buf,it->genre); upper(buf);x=chip(x,buf);}
    if(it->year){snprintf(buf,sizeof buf,"%d",it->year);x=chip(x,buf);}
    x=chip(x,it->rating);
    if(it->channels>0){snprintf(buf,sizeof buf,"%d CH SOURCE",it->channels);x=chip(x,buf);}
    if(u->status.subtitle_tracks)x=chip(x,u->status.subtitle_track?"CC ON":"CC");
    if(x==60)chip(x,u->status.direct?"DIRECT PLAY":"PLEX TRANSCODE");
    if(u->next_ready==1){
        pane(760,354,140,53,7,EDGE,EDGE,.25f,TEXT_DIM,1,.32f,0);
        if(u->next_art)artwork(767,362,28,37,0,u->next_cover);
        else artwork(767,362,28,37,0,NULL);
        left(802,367,90,10,1,SEA,"UP NEXT");
        if(u->next.episode_number&&u->next.season_number)
            snprintf(buf,sizeof buf,"S%d  •  E%d",u->next.season_number,u->next.episode_number);
        else strcpy(buf,"Episode");
        left(802,380,90,12,1,WHITE,buf);
        left(802,393,93,10,0,TEXT_DIM,u->next.title);
    }
}
static void timeline(const struct ui *u,int elapsed,int total)
{
    int w=total>0?(int)(840LL*min(total,max(0,elapsed))/total):0;
    if(w>0 && (is_theme(THEME_NIGHT)||is_theme(THEME_SUNSET))) {
        for(int j=-11;j<=11;j++){
            float k=1-abs(j)/11.f;
            for(int i=0;i<w;i++) tint(60+i,427+j,lerp(HOT,GOLD,i/(float)w),k*k*.36f);
        }
    }
    pane(60,424,840,6,3,MUTED,MUTED,.27f,0,0,0,0);
    if(w) pane(60,424,w,6,min(3.f,w*.5f),HOT,is_theme(THEME_NIGHT)?SEA:GOLD,1,0,0,0,0);
    if(total>0)for(int i=0;i<u->chapters.count;i++) {
        int at=u->chapters.seconds[i];
        if(at>0&&at<total) pane(60+(int)(840LL*at/total),421,2,12,1,WHITE,WHITE,.45f,0,0,0,0);
    }
    if(total>0)pane(52+w,419,16,16,8,HOT,GOLD,1,WHITE,1.6f,1,2);
    char a[24],b[24],rest[30];
    clock_text(a,elapsed); clock_text(b,max(0,total-elapsed));snprintf(rest,sizeof rest,"−%s",b);
    left(60,442,111,12,0,TEXT_DIM,a);
    if(total>0)text(792,430,108,12,0,1,TEXT_DIM,rest);
}
static void rate_text(char *out,int rate)
{
    if(rate<=0)rate=100;
    if(rate%10==0)snprintf(out,24,"%d.%d×",rate/100,rate%100/10);
    else snprintf(out,24,"%d.%02d×",rate/100,rate%100);
}
static void speaker_icon(int x,int y,int volume,unsigned c)
{
    pane(x-10,y-4,6,8,1,c,c,1,0,0,0,0);
    for(int j=0;j<=5;j++) line(x-6+j,y-3-j,x-6+j,y+3+j,.65f,c);
    if(!volume){
        line(x+3,y-3,x+9,y+3,1,c);
        line(x+3,y+3,x+9,y-3,1,c);
    } else {
        for(int r=6;r<=(volume>45?10:6);r+=4)for(int j=-4;j<4;j++){
            float a=.19f*j,b=a+.19f;
            line(x-1+r*cosf(a),y+r*sinf(a),x-1+r*cosf(b),y+r*sinf(b),.82f,c);
        }
    }
}
static void volume_bar(int x,int y,int width,int level,int large)
{
    int h=large?6:3,r=large?12:6;
    int filled=width*level/VIDEO_VOLUME_MAX, normal=width*VIDEO_VOLUME_NORMAL/VIDEO_VOLUME_MAX;
    unsigned accent=level>VIDEO_VOLUME_NORMAL?PEACH:HOT;
    pane(x,y-h,width,h*2,h,EDGE,EDGE,.55f,0,0,0,0);
    if(filled) pane(x,y-h,filled,h*2,min(h,filled*.5f),GOLD,accent,1,0,0,0,0);
    // Mark normal gain on both sliders, even in monochrome.
    pane(x+normal-1,y-h-3,2,2*h+6,1,WHITE,WHITE,.86f,0,0,0,0);
    if(filled>normal) pane(x+normal-1,y-h,2,2*h,0,INK,INK,.68f,0,0,0,0);
    disc(x+filled,y,r,WHITE,0);
    if(large)disc(x+filled,y,r-4,level?accent:EDGE,0);
}
static void play_buttons(const struct ui *u)
{
    int active=u->action;
    int t=u->seek>=0?u->seek:u->status.position_seconds;
    int chapter=0;
    for(int k=0;k<u->chapters.count;k++)if(u->chapters.seconds[k]>t+1){chapter=1;break;}
    char speed[24];rate_text(speed,u->status.rate_percent);
    for(int i=0;i<TRANSPORT_COUNT;i++){
        int x=transport_x(i),y=466,on=active==i;
        int r=on?21:17;
        int enabled=i!=4||chapter||u->next_ready==1;
        unsigned color=on?INK:enabled?WHITE:EDGE;
        pane(x-r,y-r,2*r,2*r,r,on?HOT:EDGE,on?GOLD:EDGE,on?1:.22f,
             on?WHITE:MUTED,on?2:1.2f,on?.68f:.36f,on?2:0);
        if(i==0||i==4){
            int dir=i==4?1:-1;
            triangle(x-dir,y,dir,6,color);
            line(x+dir*6,y-5,x+dir*6,y+5,1.3f,color);
        }else if(i==1||i==3){
            int dir=i==3?1:-1;
            for(int j=0;j<31;j++){
                float a=(j+4)*.17f,b=a+.17f;
                line(x+dir*9*sinf(a),y+1-9*cosf(a),x+dir*9*sinf(b),y+1-9*cosf(b),.73f,color);
            }
            triangle(x-dir*1,y-8,-dir,3,color);
            centered(x-9,y,18,9,1,color,"10");
        }else if(i==2){
            if(u->paused)triangle(x-1,y,1,8,color);
            else for(int j=-1;j<=1;j+=2)pane(x+j*4-2,y-8,4,16,1.6f,color,color,1,0,0,0,0);
        }else if(i==5){
            pane(x-8,y-6,16,12,2,color,color,1,0,0,0,0);
            centered(x-8,y,16,9,1,on?GOLD:BG,"CC");
        }else if(i==6)centered(x-r,y,r*2,strlen(speed)>5?10:11,1,color,speed);
        else if(i==SPEAKER_BUTTON)speaker_icon(x,y,u->volume,color);
        else for(int j=0;j<3;j++)disc(x-6+j*6,y,2,color,0);
    }
    pane(529,452,1,28,0,WHITE,WHITE,.25f,0,0,0,0);
    pane(681,452,1,28,0,WHITE,WHITE,.25f,0,0,0,0);
    volume_bar(HUD_VOLUME_X,HUD_VOLUME_Y,HUD_VOLUME_W,u->volume,0);
    char volume[16];
    snprintf(volume,sizeof volume,"%d%%",u->volume);
    centered(856,HUD_VOLUME_Y,52,15,1,u->volume>VIDEO_VOLUME_NORMAL?PEACH:WHITE,volume);
    const char *labels[TRANSPORT_COUNT]={"PREVIOUS","BACK 10 s",u->paused?"PLAY":"PAUSE","AHEAD 10 s",
        chapter?"NEXT CHAPTER":u->next_ready==1?"NEXT EPISODE":"NEXT UNAVAILABLE",
        "AUDIO / CC","SPEED","MORE",u->volume?"MUTE":"UNMUTE"};
    int x=transport_x(active);
    centered(x-74,496,148,12,1,WHITE,labels[active]);
}
static void player_popup(const struct ui *u)
{
    char a[96],b[96],rate[24];
    if(u->popup) {
        int audio=u->popup==1;
        const struct video_status *s=&u->status;
        if(audio){
            if(!s->subtitle_tracks)strcpy(a,"Subtitles    •    Unavailable");
            else if(!s->subtitle_track)strcpy(a,"Subtitles    •    Off");
            else snprintf(a,sizeof a,"Subtitles    •    Track %d of %d",s->subtitle_track,s->subtitle_tracks);
            if(s->audio_tracks)snprintf(b,sizeof b,"Audio    •    Track %d of %d",s->audio_track,s->audio_tracks);
            else strcpy(b,"Audio    •    No alternate tracks");
        }else{
            rate_text(rate,s->rate_percent);
            snprintf(a,sizeof a,"Playback speed    •    %s",rate);
            strcpy(b,"Restart from the beginning");
        }
        const char *rows[4]={a,b};
        int n=2;
        if(!audio)rows[n++]="Settings";
        if(!audio && u->next_ready==1)rows[n++]="Play next episode";
        glass(587,178,332,38+n*34,10,.94f);
        left(600,195,305,13,1,SEA,audio?"SUBTITLES & AUDIO":"MORE  /  PLAYBACK");
        for(int i=0;i<n;i++){
            if(i==u->option)pane(596,211+i*34,313,29,6,GOLD,HOT,1,0,0,0,0);
            left(604,225+i*34,301,14,1,i==u->option?INK:WHITE,rows[i]);
        }
    }
    if(u->status.message[0] && (u->status.state==VIDEO_PAUSED||u->status.state==VIDEO_PLAYING)){
        glass(40,284,448,39,9,.9f);
        left(56,302,417,15,1,WHITE,u->status.message);
    }
}
static void playback_overlay(const struct ui *u)
{
    frosted_video();player_header(u);media_labels(u);
    int t=u->seek>=0?u->seek:u->status.position_seconds;
    int d=u->selected.duration_ms>0?(int)(u->selected.duration_ms/1000):u->status.duration_seconds;
    timeline(u,t,d);play_buttons(u);player_popup(u);
    const unsigned hint=WHITE;
    if(u->pad){
        unsigned a=button_color(0x54ce6f), b=button_color(0xf65865);
        disc(52,525,9,a,1.5f);centered(43,525,18,12,1,a,"A");
        disc(162,525,9,b,1.5f);centered(153,525,18,12,1,b,"B");
        left(68,525,69,14,1,hint,"Select");
        left(178,525,61,14,1,hint,u->popup?"Close":"Back");
        if(has_tv_settings(u))settings_hint(267,525,14);
    }else{
        left(42,525,97,13,1,hint,"Enter   Select");
        left(151,525,133,13,1,hint,u->popup?"Backspace   Close":"Backspace   Back");
        if(has_tv_settings(u))left(290,525,100,13,1,hint,"Y   Settings");
    }
    if(u->popup){
        centered(406,525,237,14,1,hint,"↑ ↓    Choose option");
    }else{
        centered(406,525,237,14,1,hint,"← →    Choose button");
        left(675,525,104,14,1,hint,"↑ ↓    Volume");
        centered(813,525,76,14,1,WHITE,u->volume?"Mute":"Unmute");
        for(int i=0;i<2;i++){
            int x=i?889:783;
            pane(x,515,30,20,6,EDGE,EDGE,.25f,TEXT_DIM,1,.5f,0);
            centered(x,525,30,16,1,WHITE,i?"+":"−");
        }
    }
}
