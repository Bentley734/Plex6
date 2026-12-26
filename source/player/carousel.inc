// Plex6 horizontal shelves and sidebar. SPDX-License-Identifier: GPL-3.0-or-later
static void rail_icon(int n,int x,int y,int active)
{
    unsigned c=active?0xff8f92:0xaba9c2;
    if(n==0){
        for(int i=-10;i<=10;i++) for(int j=-11;j<=10;j++){
            float a=clamp01(10.5f-fabsf(i*.88f)+min(j,0));
            if(abs(i)<=2 && j>=3) a=0;
            if(j==10&&abs(i)>8)a=0;
            tint(x+i,y+j,lerp(0xffab5e,0xc56afe,(i-j+20)/40.f),a);
        }
    } else if(n==1){
        disc(x-2,y-2,8,c,1.8f); line(x+3,y+3,x+9,y+9,1,c);
    } else if(n==2){
        for(int i=-10;i<0;i+=5)pane(x+i,y-9,6,19,1.5,0,0,0,c,1.5,1,0);
        line(x+2,y-8,x+7,y+9,.9f,c); line(x+6,y-9,x+11,y+8,.9f,c);
        line(x+2,y-8,x+6,y-9,.9f,c);line(x+7,y+9,x+11,y+8,.9f,c);
    } else if(n==3){
        pane(x-10,y-6,21,16,3,0,0,0,c,1.7,1,0);
        line(x-5,y-10,x,y-5,.95,c);line(x+5,y-10,x,y-5,.95,c);
    } else {
        disc(x,y,4,c,1.6);
        for(int i=0;i<24;i++){
            float a=i*.26179939f,b=a+.26179939f;
            float r=(i%4==0||i%4==3)?10.5f:8.f,s=((i+1)%4==0||(i+1)%4==3)?10.5f:8.f;
            line(x+r*sinf(a),y-r*cosf(a),x+s*sinf(b),y-s*cosf(b),.9f,c);
        }
    }
}
static int active_rail(const struct ui *u)
{
    if (u->rail) return u->rail_index;
    return !u->depth?0:u->stack[1].kind==SEARCH?1:u->stack[1].kind==WATCH?3:2;
}
static void rail(const struct ui *u)
{
    glass(38,142,51,257,10,.87f);
    int active=active_rail(u);
    for(int i=0;i<5;i++){
        int cy=174+i*48;
        if(i==active)pane(45,cy-19,37,38,6,0x8c829e,0x9a8fbc,.26f,0xff9e95,u->rail?1.6f:0,1,0);
        rail_icon(i,63,cy,i==active);
    }
}
static void artwork(int x,int y,int w,int h,int tile,const uint8_t *data)
{
    GdiFlush();
    for(int j=0;j<h;j++)for(int i=max(-x,0);i<min(WIDTH-x,w);i++){
        int dx=x+i,dy=y+j;
        float d=sdf(i+.5f,j+.5f,w,h,6.4f);
        if (d>.5f) continue;
        unsigned c;
        if(data){
            int sh=min(COVER,COVER*h/w),sw=min(COVER,COVER*w/h);
            int pos=((COVER-sh)/2+j*sh/h)*COVER+(COVER-sw)/2+i*sw/w;
            memcpy(&c,data+4*pos,4);
        } else {
            int sw=min(176,104*w/h);
            c=skin_tile[tile][j*104/h][(176-sw)/2+i*sw/w];
        }
        tint(dx,dy,c,clamp01(.5f-d));
    }
}
static void upper(char *s){
    for(;*s;s++) if(*s>='a'&&*s<='z')*s=(char)(*s-'a'+'A');
}
static int tile_for(const struct pv_item *item,int i,int library)
{
    if(!library)return (i+1)%5;
    char s[160]; snprintf(s,sizeof s,"%s",item->title); upper(s);
    if(strstr(s,"HOME")||strstr(s,"PERSONAL")||strstr(s,"FAMILY"))return 3;
    if(strstr(s,"LIVE")||strstr(s,"SPORT"))return 4;
    if(item->kind==PV_SHOW||strstr(s,"TV SHOW")) return 2;
    return 1;
}
static void card(const struct ui *u,int i,int index,int x,int focused)
{
    int more=i<0,library=u->stack[u->depth].kind==LIBRARIES;
    const struct pv_item *item=more?&u->continuing:&u->page.items[i];
    const char *title=more?"Continue Watching":item->title;
    unsigned c=focused?INK:WHITE,d=focused?0x522d47:TEXT_DIM;
    int y=focused?219:225,h=focused?171:159,w=focused?171:168;
    if(focused) x-=2;
    if(focused)focus_panel(x,y,w,h,11);
    else glass(x,y,w,h,11,.83f);
    int ax=x+9,ay=y+9,aw=w-18,ah=focused?102:91;
    const uint8_t *cover=!library && !more && u->has_cover[i]?u->covers[i]:NULL;
    artwork(ax,ay,aw,ah,more?0:tile_for(item,index,library),cover);
    int resume=item->resume_seconds;
    int64_t duration_ms=item->duration_ms;
    char detail[96];
    if (resume && duration_ms>resume*1000LL) {
        int time_left=(int)((duration_ms-resume*1000LL+59999)/60000);
        snprintf(detail,sizeof detail,"%dm left",time_left);
        int span=aw-14;
        pane(ax+7,ay+ah-10,span,4,2,0x463e54,0x584d62,.9f,0,0,0,0);
        pane(ax+7,ay+ah-10,max(4,(int)(span*1000LL*resume/duration_ms)),4,2,0xff715c,0xffac70,1,0,0,0,0);
    } else if(more) strcpy(detail,"Pick up where you left off");
    else if(library && item->count_known) snprintf(detail,sizeof detail,"%d item%s",item->item_count,item->item_count==1?"":"s");
    else if(library) strcpy(detail,item->kind==PV_SHOW?"TV library":"Video library");
    else if(duration_ms>=60000) snprintf(detail,sizeof detail,"%lld min",(long long)(duration_ms/60000));
    else strcpy(detail,item->kind==PV_SHOW?"View seasons":item->kind==PV_SEASON?"View episodes":item->kind==PV_EPISODE?"Episode":"Movie");
    int ty=ay+ah+19;
    left(x+12,ty,w-(more?18:42),more?15:16,1,c,title);
    left(x+12,ty+20,w-23,more&&!resume?12:14,0,d,detail);
    if(!more&&x+w-24<WIDTH){
        line(x+w-23,ty+2,x+w-17,ty+8,.9f,d);
        line(x+w-17,ty+8,x+w-23,ty+14,.9f,d);
    }
}
static void keyboard_view(struct ui *u)
{
    glass(118,110,630,326,16,.94f);
    left(144,144,553,25,1,WHITE,"Search movies and TV shows");
    pane(144,171,578,44,8,0x16152b,0x27253d,1,0x807799,1,.8,0);
    left(158,192,548,20,0,u->query[0]?WHITE:MUTED,u->query[0]?u->query:"Type or choose letters");
    for(int i=0;i<40;i++){
        int x=144+(i%10)*58,y=232+(i/10)*46;
        int on=i==u->letter;
        if(on)focus_panel(x+2,y,49,34,7);
        else pane(x+2,y,49,34,7,0x484361,0x383651,.85f,0,0,0,0);
        char ch[2]={i<26?'A'+i:i<36?'0'+i-26:0,0};
        centered(x+2,y+17,49,i<36?17:12,1,on?INK:WHITE,i<36?ch:((const char*[]){"Space","Del","Clear","Find"})[i-36]);
    }
    bottom(u->pad?"D-pad   Move       A   Enter key       B   Cancel       X   Delete":"Type a title       Enter   Search       Esc   Cancel",u->pad?"Y   Search":"");
}
static void browse(struct ui *u)
{
    struct location *at=location(u);
    int first=at->kind==LIBRARIES,count=u->page.count+first;
    brand(u);
    rail(u);
    if (u->search_open) { keyboard_view(u); return; }
    char heading[192],label[96];
    const char *names[]={"Home","Search","Libraries","Continue Watching",u->mode==CAST?"TV settings":"Servers & settings"};
    snprintf(heading,sizeof heading,"%s",u->rail?names[u->rail_index]:first?"My libraries":at->kind==WATCH?"Continue watching":at->parent.title);
    upper(heading);
    left(120,155,647,27,1,0x101023,heading);
    left(118,153,647,27,1,WHITE,heading);
    if (u->rail) snprintf(label,sizeof label,"%s",u->pad?"A   /   OPEN":"ENTER  /  OPEN");
    else if(u->loading) strcpy(label,"PLEX   /   LOADING");
    else if(u->error)strcpy(label,"PLEX   /   RETRY");
    else if(first)snprintf(label,sizeof label,"PLEX  /  %d %s",u->page.total,u->page.total==1?"LIBRARY":"LIBRARIES");
    else snprintf(label,sizeof label,"%s   /   %d OF %d",at->kind==SEARCH?"SEARCH":u->local?"LOCAL":"PLEX",count?at->row+at->offset+1:0,u->page.total);
    int lw=first&&!u->rail&&!u->loading&&!u->error?159:min(278,31+(int)strlen(label)*8);
    glass(118,176,lw,29,7,.84f);
    centered(118,190,lw,14,1,0x80eadd,label);
    if(u->loading||u->error||!count){
        glass(118,235,539,112,11,.89f);
        left(138,270,503,20,1,WHITE,u->loading?"Connecting to Plex…":u->error?u->message:at->kind==SEARCH?"No matching titles":"No titles here yet");
        left(138,308,499,16,0,MUTED,u->loading?"Loading this shelf":u->error?"Refresh to reconnect, or choose another server.":"Go back or choose another library.");
    } else {
        int start=max(0,at->row-3);
        for(int i=start;i<count;i++) {
            int x=118+183*(i-start);
            if (x>=WIDTH)break;
            card(u,i-first,i,x,!u->rail&&i==at->row);
        }
        if (!first && at->row>=0 && at->row<count && strlen(u->page.items[at->row].title)>13) {
            glass(118,408,570,33,8,.78f);
            left(131,424,544,16,1,WHITE,u->page.items[at->row].title);
        }
    }
    if(u->auth.failed_save)left(118,453,514,14,1,PEACH,"Sign-in saved for this session only");
    prompts(u,"Browse","Select",quality(u),"Refresh");
}
