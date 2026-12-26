# Plex6 0.2.14 player

See the [controls and restore guide](../../README.md) and [credits](NOTICE.txt).

Build in this directory on Windows x64 with Python 3 and LLVM-MinGW including windres. The offline playback checks also need FFmpeg with libx264 and an installed VLC 3 runtime.

```powershell
python -B build.py --cc x86_64-w64-mingw32-clang.exe
python -B build.py --cc x86_64-w64-mingw32-clang.exe --test --ffmpeg C:\path\to\ffmpeg.exe
```

The output goes to `build`. The tests create a temporary mock library and render previews using the shipping UI. Run the isolated startup test with `python -B tests/autostart.py <receiver-test-exe> build/Plex6.exe --prompt <existing-Plex6Prompt.exe>` with the player and game closed.

The player polls XInput only with the player in front or with input focus from the TV. Triangle (Y) requests TV settings in the library and during playback when the TV has granted input focus. R1 refreshes the in-game library. Search and linking retain their original button mappings. The receiver consumes the request once via the VSRF header. The test in tests/settings_test.c runs the input poll with a simulated controller and a temporary TV mapping.

Keep link and resume files private. Do not include saved credentials, caches or settings in redistributed builds.
