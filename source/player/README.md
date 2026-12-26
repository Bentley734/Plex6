# Plex6 0.2.19

See the [controls and restore guide](../../README.md) and [credits](NOTICE.txt).

## Volume

The slider runs from **0% to 200%**. The center mark at **100%** is normal volume. Use the upper half to boost quieter titles. If loud scenes sound distorted, reduce the level. Your existing setting stays in place after the update.

While Plex6 has TV focus, press **D-pad up or down** during playback to change volume in 5% steps. The first press works even with the controls hidden. When a popup is open, up and down select its options. To mute or restore the previous level, highlight the speaker at the right of the playback controls and press **A**.

From the library or player, press **Y** then **RB** for **Audio**. Adjust the slider with the D-pad and press **A** to mute or unmute. In PC preview, use **Y** then **R**, the arrow keys and **Enter**, or click the slider and mute button.

Plex6 remembers volume and mute with the existing quality preference in `%LOCALAPPDATA%\Plex6\tv-prefs.bin`. The volume is local to Plex6. Windows, game audio and the other TV apps keep their own levels.

## Themes

In Plex6, press **Y** to open settings and **LB** to go straight to **Themes**. Use the D-pad to preview each look. Press **A** to save the highlighted theme or **B** to leave without applying a preview.

- **Sunset** keeps the original waterfront view and is the default.
- **Plex** pairs a charcoal background with amber highlights.
- **Minimal** uses white text and monochrome controls on black.
- **Vice Nights** shows a moonlit waterfront with neon accents.

Plex6 saves your choice in `%LOCALAPPDATA%\Plex6\tv-theme.bin`. Themes leave poster colors, video and picture settings alone.

## Build and test

Build in this directory on Windows x64 with Python 3 and LLVM-MinGW including windres. The offline playback checks also need FFmpeg with libx264 and an installed VLC 3 runtime.

```powershell
python -B build.py --cc x86_64-w64-mingw32-clang.exe
python -B build.py --cc x86_64-w64-mingw32-clang.exe --test --ffmpeg C:\path\to\ffmpeg.exe
```

For an optional DirectSound integration test with a silent clip, run these commands from the player source directory after building.

```powershell
x86_64-w64-mingw32-clang.exe -std=gnu11 -O2 -I. tests/volume_vlc.c plex_video.c net.c tests/client_id.c -lwinhttp -o build/volume_vlc.exe
ffmpeg -f lavfi -i "anullsrc=r=48000:cl=stereo:d=10" -c:a pcm_s16le build/silence.wav
.\build\volume_vlc.exe (Resolve-Path .\build\silence.wav).Path
```

The output goes to `build`. The tests create a temporary mock library and render previews using the shipping UI. Run the isolated startup test with `python -B tests/autostart.py <receiver-test-exe> build/Plex6.exe --prompt <existing-Plex6Prompt.exe>` with the player and game closed.

With the TV focused, press **Y** in the library or during playback to open settings on the TV. Up and down select an option, left and right adjust it, and **B** or **Y** returns to the previous screen. **LB** and **RB** switch tabs. Outside settings, **RB** refreshes the in-game library. Search and linking keep their usual controls.

**Picture** adjusts Plex6 video scaling, scanlines, brightness, contrast, saturation, gamma and temperature. The preview shows the current video when available and a sample image in the library. Choose **Reset picture** and press **A** twice to restore the seven defaults. Plex6 stores these choices in `%LOCALAPPDATA%\Plex6\tv-picture.bin`.

**Shared TV** appears when the receiver supports it. This tab controls exposure, glow, TV brightness, texture resolution, target FPS, picture in picture, TV behavior, aspect ratio and CRT scanlines. These choices affect all apps on the TV. The receiver manages them separately from Plex6 picture preferences.

The player polls XInput only with the player in front or with input focus from the TV. The test in `tests/settings_test.c` uses a simulated controller and a temporary TV mapping.

Keep link and resume files private. Do not include saved credentials, caches or settings in redistributed builds.
