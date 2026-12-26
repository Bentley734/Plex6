// Playback logic adapted from Bentley734 Netsix PC app.c, 2026-12-25.
// SPDX-License-Identifier: GPL-3.0-or-later
static int64_t duration(void)
{
    return u.selected.duration_ms>0 ? u.selected.duration_ms : (int64_t)u.status.duration_seconds*1000;
}

// Only report timestamps confirmed by the decoder. A pending seek, a failed
// start or merely opening the player must never replace a resume point.
static void checkpoint(enum pv_timeline_state state,int complete)
{
    if (stopped || !u.status.has_position) return;
    int t=u.status.position_seconds;
    update_at=now+10000;
    int64_t ms=duration();
    if (complete && ms>0) t=(int)((ms+999)/1000);
    if (t<5 && !complete) return;
    history_send(&cfg,u.selected.id,state,t,ms);
    int changed=complete ? pv_resume_remove(&store,cfg.base,u.selected.id) :
        pv_resume_put(&store,cfg.base,&u.selected,&u.current,t);
    if (changed) u.saved=pv_resume_save(resume_path,&store)==0 ? 1 : -1;
    for (int i=0;i<u.page.count;++i) {
        struct pv_item *item=&u.page.items[i];
        if (item->kind==u.selected.kind && !strcmp(item->id,u.selected.id)) {
            item->resume_seconds=complete ? 0 : t;
            item->has_watch_state=1;
        }
    }
}

static void start_stream(int seconds,int pause)
{

    generation=0;
    stopped=u.frame_ready=u.autoplay=0;
    u.paused=pause;
    u.seek=-1;
    update_at=now+5000;
    video_set_volume(u.volume);
    video_set_quality(u.high ? PV_QUALITY_HIGH : PV_QUALITY_STANDARD);
    video_set_direct(u.high==2);
    video_start_at(&cfg,u.selected.id,seconds);
    if (pause) video_pause(1);
    video_status(&u.status);
    dirty=1;
}

static void play(struct pv_item item,struct pv_episode_position pos,int start)
{
    u.player=1;
    u.action=2; u.popup=u.option=0;
    u.selected=item;
    u.current=pos;
    u.saved=0;
    start_stream(start,0);
    catalog_next(&u,&cfg);
}

static void close_video(int returning)
{
    checkpoint(PV_TIMELINE_STOPPED,0);
    video_stop();

    u.player=u.frame_ready=0;
    u.seek=-1;
    if (returning && location(&u)->kind==WATCH) catalog_load(&u,&cfg,&store);
}

static void advance(void)
{
    if (u.next_ready!=1) return;
    struct pv_episode_position pos=*catalog_next_position();
    struct pv_item next=u.next;
    checkpoint(PV_TIMELINE_STOPPED,0);
    play(next,pos,0);
}

static void poll_player(void)
{
    if (u.seek>=0 && now>=seek_at) {
        checkpoint(PV_TIMELINE_STOPPED,0);
        start_stream(u.seek,u.paused);
    }
    struct video_status s;
    video_status(&s);
    if (memcmp(&s,&u.status,sizeof s)) dirty=1;
    u.status=s;
    if (video_frame(&generation,u.pixels,&u.w,&u.h)) {
        if(!u.frame_ready) controls_until=now+3000;
        u.frame_ready=dirty=1;
    }
    if (!stopped && u.seek<0 && (s.state==VIDEO_EOF || s.state==VIDEO_FAILED)) {
        int64_t ms=duration();
        int ended=s.state==VIDEO_EOF && s.has_position &&
            ms>0 && ((int64_t)s.position_seconds+4)*1000>=ms;
        checkpoint(PV_TIMELINE_STOPPED,ended);
        stopped=1;
        if (!ended && s.state==VIDEO_EOF) u.autoplay=-1;
        if (ended && u.next_ready>=0) u.autoplay=1;

        dirty=1;
    }
    if (u.autoplay==1) {
        if (u.next_ready==1) advance();
        else if (u.next_ready<0) { u.autoplay=0; dirty=1; }
    }
    if (!stopped && now>=update_at && s.has_position && u.seek<0) {
        checkpoint(u.paused ? PV_TIMELINE_PAUSED : PV_TIMELINE_PLAYING,0);
    }
}

static void open_row(void)
{
    struct location *at=location(&u);
    enum shelf kind=WATCH;
    struct pv_item item={0};
    int i=at->row-(at->kind==LIBRARIES);
    if (i>=0) {
        if (i>=u.page.count) return;
        item=u.page.items[i];
        if (at->kind==LIBRARIES) kind=item.kind==PV_SHOW ? SHOWS : MOVIES;
        else if (at->kind==SHOWS || (at->kind==SEARCH && item.kind==PV_SHOW)) kind=SEASONS;
        else if (at->kind==SEASONS) kind=EPISODES;
        else {
            struct pv_episode_position pos={0};
            if (at->kind==WATCH) pos=u.positions[i];
            else if (at->kind==EPISODES) {
                const struct location *show=at-1;
                strcpy(pos.show_id,show->parent.id);
                strcpy(pos.show_title,show->parent.title);
                pos.season=at->parent;
                pos.season_index=show->offset+show->row;
                pos.episode_index=at->offset+i;
            }
            play(item,pos,item.resume_seconds);
            return;
        }
    }
    if (u.depth>=3) return;
    ++u.depth;
    *location(&u)=(struct location){.kind=kind,.parent=item};
    catalog_load(&u,&cfg,&store);
}


