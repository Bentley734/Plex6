// SPDX-License-Identifier: GPL-3.0-or-later
// Theme and picture preferences are independent of receiver settings and one
// another. Reading older or malformed records leaves the defaults intact.
static int read_preference(const wchar_t *leaf,void *data,size_t len)
{
    wchar_t path[MAX_PATH];
    if (!join(path,state_dir,leaf)) return 0;
    FILE *f=_wfopen(path,L"rb");
    if (!f) return 0;
    int ok=fread(data,len,1,f)==1 && fgetc(f)==EOF && !ferror(f);
    fclose(f);
    return ok;
}

static int write_preference(const wchar_t *name,const void *data,DWORD len)
{
    wchar_t path[MAX_PATH], temp[MAX_PATH], leaf[48];
    int size=swprintf(leaf,48,L"%ls-%lu.tmp",name,GetCurrentProcessId());
    if (size<=0 || size>=48 || !join(path,state_dir,name) || !join(temp,state_dir,leaf)) return 0;
    HANDLE f=CreateFileW(temp,GENERIC_WRITE,0,NULL,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,NULL);
    if (f==INVALID_HANDLE_VALUE) return 0;
    DWORD n=0;
    int ok=WriteFile(f,data,len,&n,NULL) && n==len;
    if (!CloseHandle(f)) ok=0;
    if (ok && MoveFileExW(temp,path,MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) return 1;
    DeleteFileW(temp);
    return 0;
}

static void load_picture(void)
{
    struct picture_options p;
    u.picture_error=0;
    u.picture=read_preference(L"tv-picture.bin",&p,sizeof p) && picture_valid(&p)?p:picture_defaults;
}

static int save_picture(void)
{
    return write_preference(L"tv-picture.bin",&u.picture,sizeof u.picture);
}

static void load_theme(void)
{
    uint8_t record[2];
    u.theme_error=0;
    u.theme=read_preference(L"tv-theme.bin",record,sizeof record) &&
        record[0]==1 && record[1]<THEME_COUNT ? record[1] : THEME_SUNSET;
}

static void apply_theme(int theme)
{
    if ((unsigned)theme>=THEME_COUNT) return;
    uint8_t record[]={1,(uint8_t)theme};
    u.theme_error=theme!=u.theme && !write_preference(L"tv-theme.bin",record,sizeof record);
    if (!u.theme_error) u.theme=theme;
}

static void settings_tab(int tab)
{
    u.settings_tab=tab;
    u.settings_row=tab==SETTINGS_THEMES?u.theme:0;
    u.confirm_reset=u.theme_error=0;
    dirty=1;
}

static void refresh_tv_options(void)
{
    int values[TV_OPTION_COUNT];
    int available=u.mode==CAST && tv_read_options(values);
    if (available && memcmp(values,u.tv_value,sizeof values)) {
        memcpy(u.tv_value,values,sizeof values);
        dirty=1;
    }
    if (available!=u.tv_options) {
        u.tv_options=available;
        if (!available && u.settings_tab==SETTINGS_TV) settings_tab(SETTINGS_PICTURE);
        dirty=1;
    }
}

static int settings_active(void)
{
    return has_tv_settings(&u) && (u.mode!=CAST || tv_focused());
}

static void open_settings(void)
{
    if (!settings_active()) return;
    u.popup=u.rail=0;
    settings_tab(SETTINGS_PICTURE);
    u.settings=1;
    refresh_tv_options();
    pad_reset=dirty=1;
}

static int adjust(int value,int step,int lo,int hi,int wrap)
{
    int next=value+step;
    if (next>hi) return wrap?lo:hi;
    if (next<lo) return wrap?hi:lo;
    return next;
}

static void settings_key(unsigned key)
{
    int row=u.settings_row, tab=u.settings_tab;
    dirty=1;
    if (key==BACK || key==EXIT_APP || key==TV_SETTINGS || !settings_active()) {
        u.settings=u.confirm_reset=u.theme_error=0;
        pad_reset=1;
        return;
    }
    if (key==SERVERS || key==RELOAD) {
        int dir=key==SERVERS?-1:1;
        do { tab=(tab+dir+SETTINGS_TAB_COUNT)%SETTINGS_TAB_COUNT; }
        while (tab==SETTINGS_TV && !u.tv_options);
        settings_tab(tab);
        return;
    }
    if (tab==SETTINGS_THEMES) {
        if (key==OK) apply_theme(row);
        else if (key==LEFT || key==UP || key==RIGHT || key==DOWN) {
            u.settings_row=(row+THEME_COUNT+((key==LEFT || key==UP)?-1:1))%THEME_COUNT;
            u.theme_error=0;
        }
        return;
    }
    if (tab==SETTINGS_AUDIO) {
        if (key==OK) toggle_mute();
        if (key==RIGHT || key==UP) set_volume(u.volume+VOLUME_STEP);
        if (key==LEFT || key==DOWN) set_volume(u.volume-VOLUME_STEP);
        return;
    }
    if (tab==SETTINGS_PICTURE && row==PIC_RESET && key==OK) {
        if (!u.confirm_reset) { u.confirm_reset=1; return; }
        u.confirm_reset=0;
        u.picture=picture_defaults;
        u.picture_error=!save_picture();
        return;
    }
    u.confirm_reset=0;
    if (key==UP || key==DOWN) {
        int count=tab==SETTINGS_TV ? TV_OPTION_COUNT : PIC_RESET+1;
        u.settings_row=(row+count+(key==UP?-1:1))%count;
        return;
    }
    if (key!=LEFT && key!=RIGHT && key!=OK) return;
    int dir=key==LEFT?-1:1;
    if (tab==SETTINGS_TV) {
        int value=u.tv_value[row];
        if (row==TV_FPS) {
            int i=0;
            while (i<4 && value>tv_fps_values[i]) i++;
            value=tv_fps_values[adjust(i,dir,0,4,1)];
        } else {
            int wrap=row!=TV_EV && row!=TV_BRIGHT;
            value=adjust(value,dir*(row==TV_BRIGHT?10:1),tv_min[row],tv_max[row],wrap);
        }
        if (tv_set_option(row,value)) u.tv_value[row]=value;
    } else if (row<PIC_RESET) {
        int value=adjust(u.picture.value[row],dir*picture_step[row],picture_min[row],picture_max[row],row==PIC_SCALE);
        if (value==u.picture.value[row]) return;
        u.picture.value[row]=(uint8_t)value;
        u.picture_error=!save_picture();
    }
}

static void settings_click(int x,int y)
{
    if (!settings_active() || (y>=474 && x>=780)) { settings_key(BACK); return; }
    if (y>=SETTINGS_TABS_Y && y<SETTINGS_TABS_Y+SETTINGS_TABS_H &&
        x>=SETTINGS_TABS_X && x<SETTINGS_TABS_X+SETTINGS_TABS_W) {
        int tabs=SETTINGS_TAB_COUNT-!u.tv_options;
        int i=0;
        while (i+1<tabs && x>=tab_start(i+1,tabs)) i++;
        int tab=visible_tab(i,u.tv_options);
        if (tab!=u.settings_tab) settings_tab(tab);
        return;
    }
    if (u.settings_tab==SETTINGS_AUDIO) {
        if (abs(y-AUDIO_Y)<=22) {
            if (x>=AUDIO_X-12 && x<=AUDIO_X+AUDIO_W+12) volume_from_bar(x,AUDIO_X,AUDIO_W);
            else if (abs(x-(AUDIO_X-46))<=22) settings_key(LEFT);
            else if (abs(x-(AUDIO_X+AUDIO_W+46))<=22) settings_key(RIGHT);
        } else if (x>=MUTE_X && x<MUTE_X+MUTE_W && y>=MUTE_Y && y<MUTE_Y+MUTE_H) settings_key(OK);
        return;
    }
    if (u.settings_tab==SETTINGS_THEMES) {
        if (x>=THEME_ROWS_X && x<THEME_ROWS_X+THEME_ROWS_W &&
            y>=THEME_ROWS_Y && y<THEME_ROWS_Y+THEME_COUNT*THEME_ROW_H) {
            u.settings_row=(y-THEME_ROWS_Y)/THEME_ROW_H;
            settings_key(OK);
        }
        return;
    }
    if (x<38 || x>=SETTINGS_RIGHT || y<SETTINGS_Y || y>=SETTINGS_Y+SETTINGS_ROWS*SETTINGS_H) return;
    int row=settings_scroll(u.settings_tab,u.settings_row)+(y-SETTINGS_Y)/SETTINGS_H;
    if (row!=u.settings_row) u.confirm_reset=0;
    u.settings_row=row;
    settings_key(x<284 || (!u.settings_tab && row==PIC_RESET) ? OK : x<360?LEFT:RIGHT);
}
