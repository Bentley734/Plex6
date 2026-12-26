/* Plex6 skin. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdint.h>

/* The UI thread calls this once before drawing. Returns 1 on success.
 * Rows are top-to-bottom BGRA. Wordmarks use a dark matte. */
int skin_load(void);
extern uint32_t skin_background[540][960];
extern uint32_t skin_night[540][960];
extern uint32_t skin_tile[5][104][176];
enum { BRAND_W = 117, BRAND_H = 54, PLAYER_W = 91, PLAYER_H = 42 };
extern uint32_t skin_wordmark[BRAND_H][BRAND_W];
extern uint32_t skin_player_wordmark[PLAYER_H][PLAYER_W];
