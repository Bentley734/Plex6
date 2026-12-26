// SPDX-License-Identifier: GPL-3.0-or-later
// The decoder owns its last frame. Work only on a newly drawn copy in the
// output DIB so that repeated adjustments on a paused frame never compound.
static void filter_picture(const struct picture_options *p,int x,int y,int w,int h)
{
    if (!picture_filtered(p)) return;
    static struct picture_options previous;
    static uint8_t palette[2][3][256];
    const uint8_t *v=p->value;
    if (memcmp(&previous,p,sizeof *p)) {
        previous=*p;
        for (int i=0;i<256;i++) {
            double level=0.5+(i/255.0-0.5)*(v[PIC_CONTRAST]/100.0);
            double value=pow(max(0.0,level),100.0/v[PIC_GAMMA])*v[PIC_BRIGHT]*2.55;
            for (int c=0;c<3;c++) {
                double corrected=value*(1.0+(1-c)*(v[PIC_TEMP]-10)*0.025);
                int channel=(int)min(255.0,corrected+0.5);
                palette[0][c][i]=(uint8_t)channel;
                palette[1][c][i]=(uint8_t)((channel*(10-v[PIC_LINES])+5)/10);
            }
        }
    }
    GdiFlush();
    int saturation=v[PIC_SAT];
    for (int j=0;j<h;j++) {
        uint32_t *dst=px+(y+j)*WIDTH+x;
        const uint8_t (*lut)[256]=palette[j&1];
        for (int i=0;i<w;i++) {
            uint32_t color=dst[i];
            int r=(color>>16)&255,g=(color>>8)&255,b=color&255;
            if (saturation!=100) {
                int luma=(54*r+183*g+19*b+128)>>8;
                r=luma+(r-luma)*saturation/100;
                g=luma+(g-luma)*saturation/100;
                b=luma+(b-luma)*saturation/100;
                r=max(0,min(255,r)); g=max(0,min(255,g)); b=max(0,min(255,b));
            }
            dst[i]=0xff000000u | (lut[0][r]<<16) | (lut[1][g]<<8) | lut[2][b];
        }
    }
}

static void video_picture(const struct ui *u,int native_width,int preview)
{
    int live=u->player && u->frame_ready && u->w && u->h;
    if (!live && !preview) return;
    if (native_width && !preview) {
        unsigned top=((HEIGHT-u->h)/2)*WIDTH, count=u->h*WIDTH;
        for (unsigned i=0;i<top;i++) px[i]=0xff000000u;
        memcpy(px+top,u->pixels,count*sizeof *px);
        for (unsigned i=top+count;i<WIDTH*HEIGHT;i++) px[i]=0xff000000u;
        filter_picture(&u->picture,0,top/WIDTH,WIDTH,u->h);
        return;
    }
    const uint8_t *src=live ? u->pixels : (const uint8_t *)skin_background;
    int sw=live?(int)u->w:WIDTH, sh=live?(int)u->h:HEIGHT;
    int scale=u->picture.value[PIC_SCALE], factor=min(WIDTH/sw,HEIGHT/sh);
    int w=WIDTH,h=HEIGHT;
    if ((scale==SCALE_NATIVE || scale==SCALE_INTEGER) && factor) {
        int k=scale==SCALE_NATIVE?1:factor;
        w=sw*k; h=sh*k;
    } else if (scale!=SCALE_STRETCH) {
        w=min(WIDTH,HEIGHT*sw/sh);
        h=max(1,w*sh/sw);
        w=max(w,1);
    }
    int width=preview?432:WIDTH, height=preview?243:HEIGHT;
    int x=preview?474:0, y=preview?145:0;
    w=max(1,w*width/WIDTH); h=max(1,h*height/HEIGHT);
    if (width!=w || height!=h) box(x,y,width,height,0);
    x+=(width-w)/2; y+=(height-h)/2;
    picture(src,sw,sh,x,y,w,h);
    filter_picture(&u->picture,x,y,w,h);
}

static const char *option_text(const struct ui *u,int row,char buf[32])
{
    static const char *scale[]={"Auto","Native","Integer","Stretch"};
    static const char *glow[]={"Off","Soft","Vivid","High"};
    static const char *resolution[]={"360p","540p","720p"};
    static const char *pip[]={"Off","Top left","Top right","Bottom left","Bottom right","Center"};
    static const char *menus[]={"Dim","Full","Hide"};
    static const char *aspect[]={"Auto","16:9","4:3","21:9","Fill"};
    if (u->settings_tab) {
        int v=u->tv_value[row];
        switch (row) {
        case TV_EV: snprintf(buf,32,"+%d EV",v); break;
        case TV_GLOW: return glow[v];
        case TV_BRIGHT: snprintf(buf,32,"%d%%",v); break;
        case TV_RES: return resolution[v];
        case TV_FPS: snprintf(buf,32,"%d fps",v); break;
        case TV_PIP: return pip[v];
        case TV_MENUS: return menus[v];
        case TV_ASPECT: return aspect[v];
        default: return v?"On":"Off";
        }
    } else {
        if (row==PIC_RESET) return u->confirm_reset?"Confirm":"Reset";
        int v=u->picture.value[row];
        switch (row) {
        case PIC_SCALE: return scale[v];
        case PIC_LINES:
            if (!v) return "Off";
            snprintf(buf,32,"%d%%",10*v); break;
        case PIC_GAMMA: snprintf(buf,32,"%.2f",v/100.0); break;
        case PIC_TEMP:
            if (v==10) return "Neutral";
            snprintf(buf,32,"%+d",v-10); break;
        default: snprintf(buf,32,"%d%%",v);
        }
    }
    return buf;
}

static void settings_header(const struct ui *u)
{
    static const char *names[SETTINGS_TAB_COUNT]={"Picture","Audio","Shared TV","Themes"};
    int tabs=SETTINGS_TAB_COUNT-!u->tv_options;
    int total=u->settings_tab==SETTINGS_THEMES?THEME_COUNT:
        u->settings_tab==SETTINGS_TV?TV_OPTION_COUNT:SETTINGS_ROWS;
    memcpy(px,scene,sizeof scene);
    wordmark(39,19,0);
    glass(SETTINGS_TABS_X,22,SETTINGS_TABS_W,54,13,.94f);
    for(int i=0;i<tabs;i++){
        int tab=visible_tab(i,u->tv_options);
        int x=tab_start(i,tabs), w=tab_start(i+1,tabs)-x;
        int active=tab==u->settings_tab;
        if(active) {
            pane(x+5,27,w-10,44,8,SEA,SEA,.12f,0,0,0,0);
            pane(x+19,68,w-38,3,1.5f,SEA,SEA,1,0,0,0,0);
        }
        centered(x,48,w,20,active,active?SEA:MUTED,names[tab]);
    }
    if(u->settings_tab==SETTINGS_AUDIO)return;
    char pos[32];
    snprintf(pos,sizeof pos,"%d  /  %d",u->settings_row+1,total);
    glass(824,26,98,42,10,.94f);
    centered(824,47,98,17,1,WHITE,pos);
}

static void settings_footer(const struct ui *u)
{
    int themes=u->settings_tab==SETTINGS_THEMES;
    int audio=u->settings_tab==SETTINGS_AUDIO;
    tray();
    prompt(55,u->pad?"+":"← ↑ ↓ →",audio?"Volume":themes?"Preview":"Move / adjust",130,u->pad?22:60,TEXT_DIM);
    prompt(268,u->pad?"A":"Enter",audio?(u->volume?"Mute":"Unmute"):themes?"Apply":u->confirm_reset?"Confirm":"Select",94,u->pad?23:45,0x60c66c);
    prompt(463,u->pad?"LB / RB":"S / R","Switch tabs",128,66,TEXT_DIM);
    prompt(794,u->pad?"B":"Esc","Back",64,u->pad?23:38,0xf14c58);
}

static void themes_page(const struct ui *u)
{
    // Preview on a small sample shelf, without requesting covers, changing
    // the current library, or touching the decoder's frame.
    glass(38,98,318,368,14,.96f);
    for(int i=0;i<THEME_COUNT;i++){
        int y=THEME_ROWS_Y+i*THEME_ROW_H+THEME_ROW_H/2;
        int on=u->settings_row==i;
        if(on)focus_panel(THEME_ROWS_X+13,y-30,THEME_ROWS_W-26,60,9);
        left(68,y-10,224,22,1,on?INK:WHITE,styles[i].name);
        left(68,y+13,236,15,0,on?INK_DIM:TEXT_DIM,styles[i].description);
        if(i==u->theme){
            unsigned c=on?INK:SEA;
            disc(318,y,11,c,1.6f);
            line(313,y,317,y+4,1.2f,c);
            line(317,y+4,323,y-4,1.2f,c);
        }
    }
    centered(46,438,302,16,1,u->theme_error?PEACH:SEA,u->theme_error?"Could not save. Try again.":
        u->settings_row==u->theme?"Current theme":"Apply to keep this theme");

    glass(370,98,552,368,14,.95f);
    left(388,125,255,19,1,WHITE,"Library preview");
    text(651,111,251,15,1,1,SEA,style->name);
    pane(385,147,522,297,3,EDGE,EDGE,.6f,0,0,0,0);
    picture((const uint8_t *)scene,WIDTH,HEIGHT,387,149,518,293);
    wordmark(407,167,1);
    left(407,243,242,18,1,WHITE,"MY LIBRARIES");
    const char *titles[]={"Movies","TV Shows","Home Videos"};
    for(int i=0;i<3;i++){
        int x=407+i*142;
        if(i==0)focus_panel(x,265,128,111,8);
        else glass(x,265,128,111,8,.93f);
        artwork(x+7,272,114,69,i+1,NULL);
        left(x+10,358,110,15,1,i==0?INK:WHITE,titles[i]);
    }
    settings_footer(u);
}

static void audio_page(const struct ui *u)
{
    char label[64];
    glass(102,103,756,350,16,.94f);
    centered(125,146,710,21,1,SEA,"Plex6 volume");
    snprintf(label,sizeof label,"%d%%",u->volume);
    int boosted=u->volume>VIDEO_VOLUME_NORMAL;
    centered(125,211,710,62,1,boosted?PEACH:WHITE,u->volume?label:"Muted");
    volume_bar(AUDIO_X,AUDIO_Y,AUDIO_W,u->volume,1);
    centered(AUDIO_X-30,AUDIO_Y+26,60,14,0,TEXT_DIM,"0%");
    centered(AUDIO_X+AUDIO_W/2-36,AUDIO_Y+26,72,14,1,WHITE,"100%");
    centered(AUDIO_X+AUDIO_W-30,AUDIO_Y+26,60,14,0,TEXT_DIM,"200%");
    for(int i=0;i<2;i++){
        int x=i?AUDIO_X+AUDIO_W+46:AUDIO_X-46;
        disc(x,AUDIO_Y,20,TEXT_DIM,1.5f);
        line(x-7,AUDIO_Y,x+7,AUDIO_Y,1.3f,WHITE);
        if(i)line(x,AUDIO_Y-7,x,AUDIO_Y+7,1.3f,WHITE);
    }
    focus_panel(MUTE_X,MUTE_Y,MUTE_W,MUTE_H,10);
    int cy=MUTE_Y+MUTE_H/2;
    speaker_icon(MUTE_X+49,cy,u->volume,INK);
    centered(MUTE_X+38,cy,MUTE_W-38,20,1,INK,u->volume?"Mute":"Unmute");
    if(!u->volume)snprintf(label,sizeof label,"Unmute to return to %d%%.",u->restore_volume?u->restore_volume:VOLUME_STEP);
    centered(114,419,732,17,0,u->volume_error?PEACH:TEXT_DIM,
        u->volume_error?"Could not save the volume. Adjust it again to retry.":
        boosted?"Volume boost is on. Lower the level if the sound distorts.":
        u->volume?"Use ↑ and ↓ during playback to adjust Plex6 without changing game audio.":label);
    settings_footer(u);
}

static void picture_page(const struct ui *u)
{
    static const char *picture_label[]={"Scaling","Scanlines","Brightness","Contrast","Saturation",
        "Gamma","Temperature","Reset picture"};
    static const char *tv_label[]={"Exposure","Glow","TV brightness","Texture resolution","Target FPS",
        "Picture in picture","PiP focus zoom","PiP behind menus","Hide back of TV","Lock nearest TV",
        "Power on at launch","TV aspect ratio","CRT scanlines"};
    static const char *scale_help[]={"Fit the video without cropping.","Show decoded pixels at 1:1 when they fit.",
        "Use the largest whole scale that fits.","Fill the TV, changing proportions if needed."};
    static const char *picture_help[]={NULL,"Darken alternating rows of the picture.","Adjust the light level of the video.",
        "Change the difference between light and dark.","Reduce or boost color intensity.",
        "Adjust midtones while preserving black.","Move left for cooler tones or right for warmer.",
        "Restore the seven Plex6 picture defaults."};
    static const char *tv_help[]={"Adjust exposure while glow is on.","Set the intensity of the TV glow.",
        "Change brightness for the entire TV.","Set the resolution of the TV texture.",
        "Choose the TV frame rate target.","Place a second picture on the game screen.",
        "Enlarge picture in picture when focused.","Choose how PiP appears behind menus.",
        "Show the picture on the front side only.","Automatically lock onto the nearest TV.",
        "Turn the TV on automatically at launch.","Set the aspect ratio for the entire TV.",
        "Apply a scanline effect across the entire TV."};

    settings_header(u);
    if(u->settings_tab==SETTINGS_AUDIO) { audio_page(u); return; }
    if(u->settings_tab==SETTINGS_THEMES) { themes_page(u); return; }
    int tab=u->settings_tab, row=u->settings_row;
    int start=settings_scroll(tab,row);
    glass(38,98,408,368,14,.94f);
    for (int i=0;i<SETTINGS_ROWS;i++) {
        int index=i+start, active=index==row;
        int cy=SETTINGS_Y+SETTINGS_H*i+SETTINGS_H/2;
        int reset=!tab && index==PIC_RESET;
        if (active) focus_panel(51,cy-17,382,34,8);
        unsigned c=active?INK:WHITE;
        left(63,cy,202,19,active,c,tab?tv_label[index]:picture_label[index]);
        char buf[32];
        centered(278,cy,133,18,1,active?INK:SEA,option_text(u,index,buf));
        if (active && !reset) {
            centered(262,cy-1,18,24,1,c,"‹");
            centered(408,cy-1,18,24,1,c,"›");
        }
    }
    glass(458,98,464,368,14,.94f);
    int live=u->player && u->frame_ready && u->w && u->h;
    left(475,122,234,18,1,WHITE,live?(u->paused?"Paused preview":"Live preview"):"Sample picture");
    text(683,108,222,15,1,1,PEACH,tab?"ALL TV APPS":"PLEX6 VIDEO");
    video_picture(u,0,1);
    const char *help=tab ? tv_help[row] : row==PIC_SCALE ? scale_help[u->picture.value[PIC_SCALE]] : picture_help[row];
    if (tab && row==TV_EV && !u->tv_value[TV_GLOW]) help="Turn on Glow below to see exposure changes.";
    if (u->confirm_reset) help=u->pad?"Press A again to reset the Plex6 picture.":"Press Enter again to reset the picture.";
    centered(466,412,448,17,0,WHITE,help);
    centered(466,439,448,15,1,u->picture_error?PEACH:SEA,
        u->picture_error?"Could not save Plex6 settings":tab?"Changes apply to all TV apps":"Changes apply only to Plex6 videos");
    settings_footer(u);
}
