// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>

enum { PIC_SCALE, PIC_LINES, PIC_BRIGHT, PIC_CONTRAST, PIC_SAT, PIC_GAMMA, PIC_TEMP, PIC_RESET };
enum { SCALE_FIT, SCALE_NATIVE, SCALE_INTEGER, SCALE_STRETCH };
struct picture_options { uint8_t version, value[PIC_RESET]; };
static const struct picture_options picture_defaults={1,{0,0,100,100,100,100,10}};
static const int picture_min[]={0,0,25,50,0,50,0};
static const int picture_max[]={3,4,200,200,200,200,20};
static const int picture_step[]={1,1,5,5,5,5,1};
static inline int picture_valid(const struct picture_options *p)
{
    if (p->version!=picture_defaults.version) return 0;
    for (int i=0;i<PIC_RESET;i++) {
        int v=p->value[i];
        if (v<picture_min[i] || v>picture_max[i] || v%picture_step[i]) return 0;
    }
    return 1;
}
static inline int picture_filtered(const struct picture_options *p)
{
    return p->value[PIC_LINES] || p->value[PIC_BRIGHT]!=100 || p->value[PIC_CONTRAST]!=100 ||
        p->value[PIC_SAT]!=100 || p->value[PIC_GAMMA]!=100 || p->value[PIC_TEMP]!=10;
}

// Order is part of the receiver ABI. Values are in displayed units except enums.
enum { TV_EV, TV_GLOW, TV_BRIGHT, TV_RES, TV_FPS, TV_PIP, TV_ZOOM, TV_MENUS,
       TV_REAR, TV_LOCK, TV_POWER, TV_ASPECT, TV_CRT, TV_OPTION_COUNT };
static const int tv_min[]={0,0,50,0,15,0,0,0,0,0,0,0,0};
static const int tv_max[]={5,3,300,2,60,5,1,2,1,1,1,4,1};
static const int tv_fps_values[]={15,24,30,45,60};
enum { SETTINGS_ROWS=8, SETTINGS_Y=106, SETTINGS_H=44, SETTINGS_RIGHT=446 };
static inline int settings_scroll(int tab,int row)
{
    return !tab || row<SETTINGS_ROWS ? 0 : row-SETTINGS_ROWS+1;
}
