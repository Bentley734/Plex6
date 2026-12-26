// Plex6 account linking and server selection. SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <wchar.h>
#include "plex_video.h"
enum { LINK_MAX=32 };
enum link_phase { READY=0, CREATING, CODE, FETCHING, PICK, CONNECTING, ISSUE, CONFIRM_FORGET };
struct link_view {
    enum link_phase phase;
    int count, choice, seconds, remembered, failed_save;
    char code[5], message[144], names[LINK_MAX][112];
    unsigned char profile[16];  // Random local resume-file namespace per pairing.
};
// All methods are called on the TV event loop. Requests use an isolated worker.
void link_begin(struct link_view *v,const wchar_t *folder,int choose);
int link_tick(struct link_view *v,struct pv_config *out);
void link_choose(struct link_view *v);
void link_new_code(struct link_view *v);
void link_forget(struct link_view *v);
void link_cancel(struct link_view *v);
void link_finish(void);
#ifdef TV_LINK_TEST
int link_test_host(const wchar_t *port);
#endif
