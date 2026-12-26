# Plex6 0.2.19 receiver with Digamma TV 0.1.6

Each player draws Picture and Shared TV directly in its video frame. The receiver registers no settings menu. While a player owns input, a 32-bit PTV1 capability at byte 240 announces 13 current values at 244 and 13 absolute change requests at 300 (four bytes per field). A request holds the desired value plus one. The receiver drains pending changes when the controls are released. Each player saves its own picture controls separately. The receiver saves shared TV controls without persisting the temporary video source. See src/tv_settings.rs for field order and validation.

VISE registers Watch Plex6 and reports phone or menu occupancy. The receiver checks the camera, player and target. They share three timestamps in a process-specific mapping. Both apps use the same [compatible TV search and seated controls](DIGAMMA.md). The controller in src/room.rs enters TV view on selection and toggles on a clean L3 release. Returning control to the game clears the VSRF input flag while keeping the video feed connected.

Jason's living room TV model reads a 16:9 area at the bottom of a square texture. The square pair in src/glass.rs stores the original frame starting at row 420 of 960 so all 540 rows are visible. Its fallback resamples into the bottom 9/16 of the standard texture if the driver rejects a square image. Other confirmed TVs use the full rectangular texture. Close-up keeps the same mapping on the TV itself. Geometry and exposure changes refresh paused frames.

The TV uses FP16 emission when available. After the ordinary brightness control, the dedicated table in src/gpu_tex.rs maps channel t to (t + (gain - 1) * t²) * 2^EV. TV Brightness (EV) controls the native material on all confirmed TVs in both views. The key plex6_room_ev defaults to 4 and accepts 0 through 5. Digamma's optional VISE gameplay pass uses the player's own Picture settings plus the shared TV brightness, aspect ratio and CRT scanlines. Exposure, glow and texture resolution affect only the physical TV.

See [the package guide](../../README.md) for installation, rollback, controls and diagnosis.

This is a GPL-3.0-or-later derivative of [VIper In-Game TV 0.1.17](https://github.com/viper-mods/mod-in-game-tv/tree/96c1d5eeff3590a81b1492973668e2928637e889) with the Plex6 launcher, controller and VSRF integration. The upstream mod ID is preserved. Use the 0.2.19 player and the existing Plex6 prompt helper.

The sdk directory contains the four required crates from [VIper ccc2990](https://github.com/viper-community/viper/tree/ccc29904d46075e29bb124cf489ebd71b4f67c0e) and their license. Local changes are confined to this receiver's build. The SDK workspace lists those four crates. Game::request_video_ticks updates an expiring deadline in the receiver state. ThreadGate::admit_for checks it under the original dispatcher lock, preserving the single owner, normal queue and duplicate-key handling. The 8 ms threshold only applies to transferring ownership to a different worker. Idle timing stays at 500 ms.

The receiver uses VIper's original in-game image upload, double buffering and native binding. The 0.2.7 Windows panel rectangle is always cleared. The receiver also requests quick polling while using the TV remote or camera, including paused frames. See src/replay.rs for the worker replay. The video-replay SDK feature is for tests only.

## Windows build and tests

Use PowerShell in this directory with the stable x64 MSVC Rust toolchain and Visual
Studio C++ Build Tools available. The first fetch needs access to crates.io.
The lockfile pins the original dependencies. The release uses Rust path remapping to keep
the build machine's profile and checkout paths out of the DLL. These flags repeat the three
linker arguments in `.cargo/config.toml` because encoded flags replace Cargo's defaults.

```powershell
cargo fetch --locked
$cache = if ($env:CARGO_HOME) { $env:CARGO_HOME } else { Join-Path $env:USERPROFILE '.cargo' }
$target = if ($env:CARGO_TARGET_DIR) { $env:CARGO_TARGET_DIR } else { Join-Path $PWD 'target' }
$flags = @('-C','link-arg=/NOENTRY','-C','link-arg=/NODEFAULTLIB','-C','link-arg=/DYNAMICBASE')
$flags += "--remap-path-prefix=$env:USERPROFILE=/home/build"
$flags += "--remap-path-prefix=$($PWD.Path)=/src"
$flags += "--remap-path-prefix=$cache=/cargo"
$flags += "--remap-path-prefix=$target=/target"
$env:CARGO_ENCODED_RUSTFLAGS = $flags -join [char]31
cargo build --release --locked --offline
Get-FileHash (Join-Path $target 'x86_64-pc-windows-msvc\release\viper_in_game_tv.dll') -Algorithm SHA256
```

In a **separate PowerShell** in the same directory, use the normal Windows executable
linker for the test runner. Its environment overrides the DLL-only linker settings from
`.cargo/config.toml`. Close the test shell before building a release.

```powershell
$env:RUSTFLAGS = '-A dead_code'
$env:CARGO_TARGET_X86_64_PC_WINDOWS_MSVC_LINKER = 'link.exe'
cargo test --lib --locked --offline
cargo test --release --lib --locked --offline -- --nocapture
```

