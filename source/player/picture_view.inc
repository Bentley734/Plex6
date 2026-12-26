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

    int tab=u->settings_tab, row=u->settings_row;
    int start=settings_scroll(tab,row);
    memcpy(px,scene,sizeof scene);
    wordmark(39,19,0);
    glass(205,22,390,54,14,.87f);
    if (u->tv_options) {
        pane(tab?400:210,27,190,44,10,0x58405e,0x6c3958,1,PEACH,1.5f,.9f,0);
        centered(210,49,190,20,1,tab?MUTED:WHITE,"Picture");
        centered(400,49,190,20,1,tab?WHITE:MUTED,"Shared TV");
    } else centered(205,49,390,21,1,WHITE,"Picture");
    char pos[32];
    snprintf(pos,sizeof pos,"%d  /  %d",row+1,tab?TV_OPTION_COUNT:SETTINGS_ROWS);
    glass(824,26,98,42,10,.87f);
    centered(824,47,98,17,1,WHITE,pos);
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
    if (u->confirm_reset) help="Press A again to reset the Plex6 picture.";
    centered(466,412,448,17,0,WHITE,help);
    centered(466,439,448,15,1,u->picture_error?PEACH:SEA,
        u->picture_error?"Could not save Plex6 settings":tab?"Changes apply to all TV apps":"Changes apply only to Plex6 videos");
    tray();
    prompt(61,"+","Move / adjust",124,22,TEXT_DIM);
    prompt(268,"A",u->confirm_reset?"Confirm":"Select",94,23,0x60c66c);
    if (u->tv_options) prompt(463,"LB / RB","Switch tabs",128,66,TEXT_DIM);
    prompt(809,"B","Back",64,23,0xf14c58);
}
