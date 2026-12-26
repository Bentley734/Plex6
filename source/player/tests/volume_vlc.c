// Optional integration test against installed VLC 3 and a private player.
// Pass a local silent WAV generated from FFmpeg's anullsrc.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "../video_player.c"

int main(int argc, char **argv)
{
    if (argc!=2 || init_vlc()) return 1;
    vlc_media *(*from_path)(vlc_instance *, const char *) =
        (__typeof__(from_path))GetProcAddress(vlc_library, "libvlc_media_new_path");
    int (*get_volume)(vlc_player *) =
        (__typeof__(get_volume))GetProcAddress(vlc_library, "libvlc_audio_get_volume");
    if (!from_path || !get_volume) return 1;
    vlc_media *media=from_path(engine,argv[1]);
    if (!media) return 1;
    vlc_player *mp=api.media_player_new_from_media(media);
    api.media_release(media);
    if (!mp) return 1;
    int success=0;
    api.audio_set_mute(mp,1);
    if (api.media_player_play(mp)) goto cleanup;
    struct audio_output output={-1,-1};
    const int steps[]={0,5,35,65,100,105,125,150,175,195,200,0,200,100,45,0,45};
    for (unsigned i=0;i<ARRAYSIZE(steps);i++) {
        int level=steps[i], matched=0;
        video_set_volume(level);
        for (int attempt=0;attempt<150;attempt++) {
            if (api.media_player_get_state(mp)==VLC_PLAYING &&
                update_audio(mp,&output,player.volume,0,0) && output.level==level &&
                api.audio_get_mute(mp)==!level && (!level || abs(get_volume(mp)-level)<=1)) {
                if (++matched==5) break;
            } else matched=0;
            Sleep(20);
        }
        printf("Plex6 requested %d%%, VLC gain %d%%, mute %d\n",level,get_volume(mp),api.audio_get_mute(mp));
        if (matched<5) goto cleanup;
    }
    success=1;
cleanup:
    api.media_player_stop(mp);
    api.media_player_release(mp);
    api.release(engine);
    return !success;
}
