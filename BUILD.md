# Build Plex6 on Windows x64

Plex6 0.2.19 and Digamma TV 0.1.6 share a single receiver DLL. The player and prompt helpers have their own versions. Use a short working path and separate build shells for Rust and MSVC. All paths below are relative to this repository.

| Component | Build | Output |
| --- | --- | --- |
| Shared TV receiver | Follow [the locked Rust/MSVC build and test procedure](source/receiver/NETSIX.md#windows-build-and-tests) in `source/receiver`. | `target/x86_64-pc-windows-msvc/release/viper_in_game_tv.dll` under the receiver directory by default |
| Player 0.2.19 | Follow [the LLVM-MinGW build](source/player/README.md) in `source/player` with Python 3 and windres. Playback tests use FFmpeg and VLC 3 x64. | `source/player/build/Plex6.exe` |
| VISE prompt 0.2.10 | Run `build.cmd` in `source/prompt` from an x64 MSVC developer prompt. Run `build.cmd test` to also build the mock host DLL. | `source/prompt/build/Plex6TV.asi` |
| Windows prompt reader 0.2.7 | In `source/remote` run `.\build.ps1 -Test` with the Windows 10.0.26100.0 SDK and x64 MSVC. Set `-VcVars` to your `vcvars64.bat` if needed. | `source/remote/Plex6Prompt.exe` |

The receiver's upstream package version and mod ID stay unchanged so VIper can find the TV. The upstream README, changelog and web menu in that directory describe the original project. Use the [Plex6 guide](README.md) for installation and controls.

The five registry packages in `Cargo.lock` are also shipped as original `.crate` archives in the Windows ZIP under `source/dependencies`. Cargo can fetch them normally during a source build.

## Packaging a local build

Place both executables under `player/`, the ASI under `plugins/` and the DLL beside `receiver/viper_in_game_tv.toml`. Keep the launchers and `TV-Setup.ps1` in the root. Only these four built files belong in the installer. Keep mock hosts, test executables, tokens and personal settings out of the package.

The installer verifies the release binaries and fresh configuration by SHA-256. For a new build, calculate the hashes with `Get-FileHash` and update `$digests` in `TV-Setup.ps1` in the same order as `$names`. Preserve the separate checks for previous Plex6 and Digamma TV releases, the original TV, VISE and VIper. To package both apps, build the receiver once and use the identical DLL and checksum in each installer.

Test a clean install, upgrades from 0.2.15 and 0.2.16 and the [combined upgrade](README.md#install-or-upgrade) in disposable profiles. Restore each in reverse order and compare the resulting files to the originals. Include the corresponding source and license notices.

See the [receiver test notes](docs/receiver-tests.txt) for the scope of offline tests.
