# Plex6 0.2.16 player

See the [controls and restore guide](../../README.md) and [credits](NOTICE.txt).

Build in this directory on Windows x64 with Python 3 and LLVM-MinGW including windres. The offline playback checks also need FFmpeg with libx264 and an installed VLC 3 runtime.

```powershell
python -B build.py --cc x86_64-w64-mingw32-clang.exe
python -B build.py --cc x86_64-w64-mingw32-clang.exe --test --ffmpeg C:\path\to\ffmpeg.exe
```

The output goes to `build`. The tests create a temporary mock library and render previews using the shipping UI. Run the isolated startup test with `python -B tests/autostart.py <receiver-test-exe> build/Plex6.exe --prompt <existing-Plex6Prompt.exe>` with the player and game closed.

With the TV focused, press **Y** in the library or during playback to open settings on the TV. Up and down select an option, left and right adjust it, and **B** or **Y** returns to the previous screen. **LB** and **RB** switch tabs. Outside settings, **RB** refreshes the in-game library. Search and linking keep their usual controls.

**Picture** adjusts Plex6 video scaling, scanlines, brightness, contrast, saturation, gamma and temperature. The preview shows the current video when available and a sample image in the library. Choose **Reset picture** and press **A** twice to restore the seven defaults. Plex6 stores these choices in `%LOCALAPPDATA%\Plex6\tv-picture.bin`.

**Shared TV** appears when the receiver supports it. This tab controls exposure, glow, TV brightness, texture resolution, target FPS, picture in picture, TV behavior, aspect ratio and CRT scanlines. These choices affect all apps on the TV. The receiver manages them separately from Plex6 picture preferences.

The player polls XInput only with the player in front or with input focus from the TV. The test in `tests/settings_test.c` uses a simulated controller and a temporary TV mapping.

Keep link and resume files private. Do not include saved credentials, caches or settings in redistributed builds.
