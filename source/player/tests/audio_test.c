// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the decoder's actual audio policy without loading VLC or playing sound.
#include <assert.h>
#include "../video_player.c"

struct libvlc_media_player_t {
    int track, gain, muted;
    int gains, mutes, fail_gain, fail_mute;
};

static int get_track(vlc_player *mp) { return mp->track; }
static int get_mute(vlc_player *mp) { return mp->muted; }
static void set_mute(vlc_player *mp, int mute)
{
    ++mp->mutes;
    if (!mute) assert(mp->gain > 0);
    if (!mp->fail_mute) mp->muted = mute;
}
static int set_gain(vlc_player *mp, int gain)
{
    assert(gain > 0 && gain <= 200);
    ++mp->gains;
    if (mp->fail_gain) return -1;
    mp->gain = gain;
    return 0;
}

int main(void)
{
    api.audio_get_track = get_track;
    api.audio_get_mute = get_mute;
    api.audio_set_mute = set_mute;
    api.audio_set_volume = set_gain;
    struct audio_output out = {-1, -1};
    vlc_player mp = {.track = -1, .muted = 1};
    video_set_volume(150);
    assert(player.volume == 150);
    video_set_volume(250);
    assert(player.volume == 200);
    assert(!update_audio(&mp, &out, player.volume, 0, 0));
    assert(!mp.gains && !mp.mutes);
    mp.track = 0;
    update_audio(&mp, &out, player.volume, 0, 0);
    update_audio(&mp, &out, player.volume, 0, 0);
    assert(mp.gains == 1 && mp.mutes == 1 && !mp.muted && mp.gain == 200);

    // Changing volume while paused must keep audio silent until resume.
    update_audio(&mp, &out, 200, 1, 0);
    video_set_volume(25);
    update_audio(&mp, &out, player.volume, 1, 0);
    assert(mp.muted && mp.gains == 1 && mp.mutes == 2);
    update_audio(&mp, &out, player.volume, 0, 0);
    assert(!mp.muted && mp.gain == 25);

    // Simulate a track command being acknowledged before its ID changes.
    update_audio(&mp, &out, 25, 0, 1);
    assert(mp.gains == 3);
    mp.track = 17;
    mp.gain = 0;
    update_audio(&mp, &out, 25, 0, 0);
    assert(mp.gain == 25 && mp.gains == 4);

    // Mute survives pause, track dropout and an output replaced under the same ID.
    update_audio(&mp, &out, 0, 0, 0);
    update_audio(&mp, &out, 0, 1, 0);
    update_audio(&mp, &out, 0, 0, 0);
    assert(mp.muted && mp.gains == 4);
    mp.track = -1;
    assert(!update_audio(&mp, &out, 0, 0, 0));
    mp.track = 17;
    mp.muted = 0;
    update_audio(&mp, &out, 0, 0, 0);
    assert(mp.muted && mp.gains == 4);

    // A transient output failure must be retried, never cached as a success.
    mp.fail_gain = 1;
    update_audio(&mp, &out, 35, 0, 0);
    assert(mp.muted && mp.gain == 25);
    mp.fail_gain = 0;
    mp.fail_mute = 1;
    update_audio(&mp, &out, 35, 0, 0);
    assert(mp.muted && mp.gain == 35);
    mp.fail_mute = 0;
    update_audio(&mp, &out, 35, 0, 0);
    assert(!mp.muted && out.level == 35);
    mp.fail_mute = 1;
    update_audio(&mp, &out, 0, 0, 0);
    assert(!mp.muted);
    mp.fail_mute = 0;
    update_audio(&mp, &out, 0, 0, 0);
    assert(mp.muted && out.level == 0);
    puts("PASS Plex6 decoder gain, pause, mute, track recovery and retries");
    return 0;
}
