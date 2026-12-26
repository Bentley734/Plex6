#ifndef PLEX_TV_VSRF_H
#define PLEX_TV_VSRF_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* One local TV, one writer, one VIper reader. Call all functions from one thread. */
/* Pass the absolute directory of the running host executable. Returns 1 on success. */
int tv_open(const wchar_t *dir);
/* One complete top-down 960 x 540 BGRA8 image, no row padding. Returns 1 on success. */
int tv_publish(const uint8_t *packed_opaque_bgra);
/* Poll regularly while paused, too. Focus is VIper's Focus / Emulator Pass-Through. */
int tv_focused(void);
int tv_connected(void);
/* Queue one TV settings request. Repeated requests coalesce until read.
 * Returns zero unless this session currently holds the remote. */
int tv_request_settings(void);
/* True once a reader heartbeat was observed on this mapping, even with the TV off. */
int tv_reader_seen(void);
/* Only the Plex6 receiver supplies a focused screen rectangle. */
uint64_t tv_panel_bounds(uint32_t *game);
void tv_count_video(unsigned mode, int fresh, int presented);
void tv_close(void);
const wchar_t *tv_error(void);

#ifdef __cplusplus
}
#endif
#endif
