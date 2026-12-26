// Netsix for Windows. GPL-3.0-or-later.
#pragma once

#include <stdint.h>
#include "plex_video.h"

// TV build, 2026-12-25. LibVLC caps the long edge, including vertical video.
#define VIDEO_WIDTH 960
#define VIDEO_HEIGHT 960
#define VIDEO_RGBA_BYTES (VIDEO_WIDTH * VIDEO_HEIGHT * 4)

enum video_state {
    VIDEO_IDLE,
    VIDEO_OPENING,
    VIDEO_PLAYING,
    VIDEO_PAUSED,
    VIDEO_EOF,
    VIDEO_FAILED,
    VIDEO_STOPPING
};

struct video_status {
    enum video_state state;
    int audio_available;
    char message[128];     // Also carries transient playback-control feedback.
    int audio_tracks, subtitle_tracks;
    int audio_track, subtitle_track;  // One-based. Zero indicates inactive/off.
    int rate_percent;      // VLC's requested playback speed. Defaults to 100.
    // Playback position in the original title, updated at video presentation.
    int position_seconds;
    int has_position;
    int duration_seconds;  // May be zero on a live transcode. Prefer the Plex metadata.
    int direct;            // The current picture comes from the original file.
};

// Start, stop, and shutdown are called by the UI thread. Start copies the
// configuration and returns immediately. A prior stop may still be draining I/O.
int video_start(const struct pv_config *config, const char *movie_id);
int video_start_at(const struct pv_config *config, const char *movie_id, int seconds);
void video_pause(int paused);
// Queue one change on the running decoder. No server requests or persisted settings.
void video_cycle_audio(void);
void video_cycle_subtitles(void);
void video_cycle_rate(void);
// 0 mutes, 100 is unity and 200 is the maximum boost. Default to 50.
enum { VIDEO_VOLUME_NORMAL=100, VIDEO_VOLUME_MAX=200 };
void video_set_volume(unsigned volume);
// Applies when the next stream starts.
void video_set_quality(enum pv_quality quality);
// Opt-in. Resumes, seeks and failed direct starts use the 720p transcode.
void video_set_direct(int active);
void video_stop(void);
void video_shutdown(void);
void video_status(struct video_status *out);

// UI thread only. Borrowed auto-reset Win32 event, valid until video_shutdown.
// A null handle means to keep polling. Use video_frame for the latest generation.
void *video_frame_event(void);

// Pass VIDEO_RGBA_BYTES of storage and a generation initially set to zero.
// A new frame is packed opaque BGRA with stride width * 4. Zero means no change.
int video_frame(unsigned *generation, uint8_t *bgra, unsigned *width, unsigned *height);
