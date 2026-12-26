// Plex6 • GPL-3.0-or-later
#pragma once
#include <stdint.h>
#include <wchar.h>

// The receiver supplies normalized bounds. All pixels come from the local player.
int panel_tick(const wchar_t *folder, uint32_t game, uint64_t bounds,
               const uint8_t *pixels, int changed);
void panel_close(void);
