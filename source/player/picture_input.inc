// SPDX-License-Identifier: GPL-3.0-or-later
// Player calibration belongs to Plex6. Device settings stay with the receiver.
static void load_picture(void)
{
    wchar_t path[MAX_PATH];
    u.picture=picture_defaults;
    u.picture_error=0;
    if (!join(path,state_dir,L"tv-picture.bin")) return;
    FILE *f=_wfopen(path,L"rb");
    if (!f) return;
    struct picture_options p;
    if (fread(&p,sizeof p,1,f)==1 && fgetc(f)==EOF && !ferror(f) && picture_valid(&p))
        u.picture=p;
    fclose(f);
}

static int save_picture(void)
{
    wchar_t path[MAX_PATH], temp[MAX_PATH], leaf[48];
    swprintf(leaf,48,L"tv-picture-%lu.tmp",GetCurrentProcessId());
    if (!join(path,state_dir,L"tv-picture.bin") || !join(temp,state_dir,leaf)) return 0;
    HANDLE f=CreateFileW(temp,GENERIC_WRITE,0,NULL,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,NULL);
    if (f==INVALID_HANDLE_VALUE) return 0;
    DWORD n=0;
    int ok=WriteFile(f,&u.picture,sizeof u.picture,&n,NULL) && n==sizeof u.picture;
    if (!CloseHandle(f)) ok=0;
    if (ok && MoveFileExW(temp,path,MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) return 1;
    DeleteFileW(temp);
    return 0;
}

static void refresh_tv_options(void)
{
    int values[TV_OPTION_COUNT];
    int available=tv_read_options(values);
    if (available && memcmp(values,u.tv_value,sizeof values)) {
        memcpy(u.tv_value,values,sizeof values);
        dirty=1;
    }
    if (available!=u.tv_options) {
        u.tv_options=available;
        if (!available && u.settings_tab) u.settings_tab=u.settings_row=0;
        dirty=1;
    }
}

static void open_settings(void)
{
    if (!has_tv_settings(&u) || !tv_focused()) return;
    u.popup=u.rail=u.settings_tab=u.settings_row=u.confirm_reset=0;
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
    int count=tab ? TV_OPTION_COUNT : PIC_RESET+1;
    dirty=1;
    if (key==BACK || key==EXIT_APP || key==TV_SETTINGS || !tv_focused()) {
        u.settings=u.confirm_reset=0;
        pad_reset=1;
        return;
    }
    if (!tab && row==PIC_RESET && key==OK) {
        if (!u.confirm_reset) { u.confirm_reset=1; return; }
        u.confirm_reset=0;
        u.picture=picture_defaults;
        u.picture_error=!save_picture();
        return;
    }
    u.confirm_reset=0;
    if ((key==SERVERS || key==RELOAD) && u.tv_options) {
        u.settings_tab=!tab;
        u.settings_row=0;
        return;
    }
    if (key==UP || key==DOWN) {
        u.settings_row=(row+count+(key==UP?-1:1))%count;
        return;
    }
    if (key!=LEFT && key!=RIGHT && key!=OK) return;
    int dir=key==LEFT?-1:1;
    if (tab) {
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
    if (y>=474 && x>=780) { settings_key(BACK); return; }
    if (u.tv_options && y<90 && x>=205 && x<595) {
        if ((x>=400)!=u.settings_tab) settings_key(SERVERS);
        return;
    }
    if (x<38 || x>=SETTINGS_RIGHT || y<SETTINGS_Y || y>=SETTINGS_Y+SETTINGS_ROWS*SETTINGS_H) return;
    int row=settings_scroll(u.settings_tab,u.settings_row)+(y-SETTINGS_Y)/SETTINGS_H;
    if (row!=u.settings_row) u.confirm_reset=0;
    u.settings_row=row;
    settings_key(x<284 || (!u.settings_tab && row==PIC_RESET) ? OK : x<360?LEFT:RIGHT);
}
