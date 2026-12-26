// Plex6 playback input. SPDX-License-Identifier: GPL-3.0-or-later
static void wake_controls(void)
{
    controls_until=GetTickCount64()+3000;
    u.controls=1;
    dirty=1;
}
static void seek_to(int t)
{
    int limit=duration()>1000?(int)(duration()/1000)-1:2592000;
    u.seek=max(0,min(limit,t));
    seek_at=GetTickCount64()+300;
}
static void cue(int forward)
{
    int current=u.seek>=0?u.seek:u.status.position_seconds;
    if(forward) {
        for(int i=0;i<u.chapters.count;i++) if(u.chapters.seconds[i]>current+1) {
            seek_to(u.chapters.seconds[i]);return;
        }
        if(u.next_ready==1) advance();
    } else {
        for(int i=u.chapters.count-1;i>=0;i--) if(u.chapters.seconds[i]<current-3) {
            seek_to(u.chapters.seconds[i]);return;
        }
        seek_to(0);
    }
}
static int option_count(void)
{
    return u.popup==1?2:3+(u.next_ready==1);
}
static void option_activate(void)
{
    if(u.popup==1) {
        if(u.option==0)video_cycle_subtitles();
        else video_cycle_audio();
    } else if(u.popup==2) {
        if(!u.option)video_cycle_rate();
        else if(u.option==1){u.popup=0; checkpoint(PV_TIMELINE_STOPPED,0);start_stream(0,0);}
        else if(u.option==2){u.popup=0;open_settings();}
        else if(u.next_ready==1 && u.option==3){u.popup=0;advance();}
    }
}
// Button indexes match transport_x() and play_buttons(). A mouse click selects
// its own button, independent of the last controller selection.
static void transport_activate(int action)
{
    if(action<0 || action>=TRANSPORT_COUNT)return;
    wake_controls();
    u.action=action;
    switch(action){
    case 0: cue(0);break;
    case 1: case 3:
        seek_to((u.seek>=0?u.seek:u.status.position_seconds)+(action==3?10:-10));
        break;
    case 2:
        if (stopped) start_stream(u.status.state==VIDEO_FAILED || u.autoplay<0 ? u.status.position_seconds : 0,0);
        else {
            u.paused=!u.paused;
            video_pause(u.paused);
            checkpoint(u.paused?PV_TIMELINE_PAUSED:PV_TIMELINE_PLAYING,0);
        }
        break;
    case 4: cue(1);break;
    case 5: case 7:
        u.popup=action==5?1:2;
        u.option=0;
        break;
    case 6: video_cycle_rate();break;
    case SPEAKER_BUTTON: toggle_mute();break;
    }
}
static void transport_key(unsigned key)
{
    if(key!=UP && key!=DOWN && key!=LEFT && key!=RIGHT && key!=OK && key!=BACK)return;
    // The end/error screen shows a dedicated retry button even with no HUD.
    if(stopped){
        u.popup=0;
        if(key==OK)transport_activate(2);
        return;
    }
    if(!u.frame_ready)return;
    if(!u.controls && !u.paused && !u.popup){
        u.action=2;
        if(key!=UP && key!=DOWN){wake_controls();return;}
    }
    wake_controls();
    if(u.popup){
        int n=option_count();
        if(key==LEFT||key==UP)u.option=(u.option+n-1)%n;
        if(key==RIGHT||key==DOWN)u.option=(u.option+1)%n;
        if(key==OK)option_activate();
        if(key==BACK)u.popup=0;
        return;
    }
    switch(key){
    case LEFT: case RIGHT:
        u.action=(u.action+(key==RIGHT?1:TRANSPORT_COUNT-1))%TRANSPORT_COUNT;
        break;
    case OK: transport_activate(u.action);break;
    case UP: case DOWN:
        set_volume(u.volume+(key==UP?VOLUME_STEP:-VOLUME_STEP));
        break;
    }
}
static void transport_click(int x,int y)
{
    if(stopped || !u.frame_ready || (!u.controls && !u.paused)){transport_key(OK);return;}
    wake_controls();
    if(y>=512){
        if(x>=40 && x<139)transport_key(OK);
        else if(x>=150 && x<284){
            if(u.popup)transport_key(BACK);
            else close_video(1);
        }else if(!u.popup && x>=783 && x<813)transport_key(DOWN);
        else if(!u.popup && x>=889 && x<919)transport_key(UP);
        else if(!u.popup && x>=813 && x<889)transport_activate(SPEAKER_BUTTON);
        return;
    }
    if(u.popup){
        if(x<587 || x>=919 || y<178 || y>=216+option_count()*34){transport_key(BACK);return;}
        if(x>=596 && x<909 && y>=211 && (y-211)%34<29 && (y-211)/34<option_count()){
            u.option=(y-211)/34;
            transport_key(OK);
        }
        return;
    }
    if(y>=411&&y<=443&&x>=50&&x<=910&&duration()>0) {
        seek_to((int)((max(0,min(840,x-60))*duration())/840000));return;
    }
    if(y>=444&&y<=491){
        for(int i=0;i<TRANSPORT_COUNT;i++) if(abs(x-transport_x(i))<=21){transport_activate(i);return;}
        if(x>=HUD_VOLUME_X-6 && x<=HUD_VOLUME_X+HUD_VOLUME_W+6)
            volume_from_bar(x,HUD_VOLUME_X,HUD_VOLUME_W);
        return;
    }
    if(u.next_ready==1&&x>=756&&x<902&&y>=351&&y<411){advance();return;}
    if(y>=78 && y<338)transport_activate(2);
}
