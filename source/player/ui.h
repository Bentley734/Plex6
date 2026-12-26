// TV view model adapted from Netsix PC, 2026-12-25. SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#include "video_player.h"
#include "link.h"
#include "picture.h"
enum { WIDTH=960, HEIGHT=540, COVER=224, COVER_BYTES=COVER*COVER*4 };
enum shelf { LIBRARIES, MOVIES, SHOWS, SEASONS, EPISODES, WATCH, SEARCH };
struct location {
    enum shelf kind;
    int offset, row;
    struct pv_item parent;
};
struct ui {
    struct picture_options picture;
    int theme, theme_error;
    int settings, settings_tab, settings_row, confirm_reset, picture_error, tv_options;
    int tv_value[TV_OPTION_COUNT];
    struct link_view auth;
    struct location stack[4];
    int mode, choice, connected, tv_focus, controls, alternate_dir;
    int depth, loading, error, local, player, paused, pad, volume, high;
    int restore_volume, volume_error;
    int frame_ready, seek, next_ready, autoplay, saved;
    char message[128];
    struct pv_page page;
    struct pv_episode_position positions[PV_PAGE_SIZE], current;
    struct pv_item selected, next, continuing;
    struct pv_chapters chapters;
    int next_art, popup, option, action;
    uint8_t next_cover[COVER_BYTES];
    int rail, rail_index, search_open, letter;
    char query[49];
    struct video_status status;
    unsigned w,h;
    uint8_t pixels[VIDEO_RGBA_BYTES];
    uint8_t covers[PV_PAGE_SIZE][COVER_BYTES];
    int has_cover[PV_PAGE_SIZE];
};
static inline struct location *location(struct ui *u) {return &u->stack[u->depth];}
enum { VOLUME_STEP=5, SPEAKER_BUTTON=8, TRANSPORT_COUNT=SPEAKER_BUTTON+1,
    HUD_VOLUME_X=746, HUD_VOLUME_W=100, HUD_VOLUME_Y=466 };
static inline int transport_x(int i) {
    static const int x[TRANSPORT_COUNT]={308,354,404,454,500,560,606,652,711};
    return x[i];
}
int load_cover(const struct pv_config *config,const char *path,uint8_t *out);
enum { MENU, SIGNAL_TEST, PREVIEW, CAST };
static inline int has_tv_settings(const struct ui *u)
{
    return (u->mode==PREVIEW || (u->mode==CAST && u->tv_focus)) && u->auth.phase==READY && !u->search_open;
}
const uint8_t *draw(struct ui *u);
void view_destroy(void);

