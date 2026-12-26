# Plex6

Watch your Plex library on compatible TVs in **Vodka Continued 1.1.1**. Start a show from the couch, click **L3** to step back into the room, and keep watching while you walk around or use your phone. Press **Y** to adjust volume, change the theme or fine-tune the picture on the TV itself.

**[Download Plex6 0.2.19 for Windows x64](https://github.com/Bentley734/Plex6/releases/download/v0.2.19/Plex6-v0.2.19-win64.zip)** · [Release notes](https://github.com/Bentley734/Plex6/releases/tag/v0.2.19) · [Build from source](BUILD.md)

![Plex6 library with the remote controls visible](docs/library.png)

## What you need

- A working Windows x64 single-player installation of Vodka Continued 1.1.1 in `%LOCALAPPDATA%\vodka-continued`, with native mods enabled. This release targets game build 1.0.2.1.
- [VISE 0.9.8](https://github.com/letilav0/VISE/releases/tag/v0.9.8) with the matching `vise_core.dll` beside the runner. Setup checks this exact version.
- [VIper](https://github.com/viper-community/viper/releases/tag/v0.3.12) ABI 2. The tested build is 0.3.12. Install the native loader at `mods\viper_asi.dll` and the core under `mods\viper\core` or `%LOCALAPPDATA%\VIper\core`. Custom overrides are unsupported.
- [VLC 3 for Windows, 64-bit](https://www.videolan.org/vlc/download-windows.html), including its plugins in `%ProgramFiles%\VideoLAN\VLC`. Plex6 uses libVLC directly.
- An XInput-compatible controller, a Plex account and a Plex Media Server you can access over HTTPS. The server must be online. You can leave the Plex desktop app and VLC closed.

## Install or upgrade

Close the game, Plex6 and Digamma TV before making changes. Plex6 works on its own. The optional Digamma TV 0.1.6 package uses the same receiver and requires the portable VIper layout under `mods\viper`.

| Current setup | Installation order |
| --- | --- |
| New setup or Plex6 0.2.15 or 0.2.16 alone | Install Plex6 0.2.19 first. Add [Digamma TV 0.1.6](https://github.com/Bentley734/Digamma-TV/releases/tag/v0.1.6) afterward if desired. |
| Already using both apps | **Upgrade Digamma TV to 0.1.6 first**, then install Plex6 0.2.19. Setup keeps the matching receiver in place. |

1. Download **Plex6-v0.2.19-win64.zip** from the release and extract the entire folder to a short local path. GitHub’s automatic source archives omit the compiled mod.
2. Run **Check installation.cmd**. Read the file plan and resolve any reported missing requirements. Then run **Install Plex6.cmd**. Keep the extracted folder for restore.
3. In game, face a compatible TV while standing nearby or sitting in front of it. Release the sticks and triggers, then press **X** for **Watch Plex6**. The player opens automatically in TV view.
4. On your phone or computer, sign in at [plex.tv/link](https://plex.tv/link) and enter the four characters shown on the TV. Keep the code private. Pick your server, browse your libraries or choose **Continue Watching**.

Setup installs a modified VIper In-Game TV receiver or backs up and replaces a recognized stock 0.1.17, Plex6 0.2.15 or Plex6 0.2.16 receiver. Keep only one active copy. Setup preserves existing settings and stops if it finds an unrecognized build of a file it would replace.

With both apps installed, the game may show a single **[X] Watch Plex6 / Play Digamma** action, especially from a seat. **X** opens Plex6 and **A** plays Digamma, even when there is only one prompt.

## Use the remote

| When | Control | Action |
| --- | --- | --- |
| Near the TV | **X** | Start Plex6 or return to the current show |
| Remote active | **L3** | Click and release the left stick alone to switch camera views |
| Browsing | **D-pad**, **A**, **B** | Move, select and go back |
| Library | **LB**, **X**, **RB** | Switch server, change playback quality and refresh |
| Browsing or playing | **Y** | Open settings inside Plex6 |
| Playing | **D-pad left/right**, **A** | Highlight and activate an on-screen control |
| Playing | **D-pad up/down** | Adjust volume in 5% steps, even with the controls hidden |

![Playback controls, chapter markers and episode details](docs/transport.png)

The playback bar hides after three seconds while video is running. Press a direction to bring it back. Use the on-screen controls to pause, skip, choose audio or subtitles, and change speed when available.

In room view, move the left stick to walk away. Playback continues while the game takes back input. The remote also releases after about four seconds of inactivity during playback or 30 seconds while paused or browsing. Choose **Watch Plex6** again to regain control. The phone and GameDeVIce take priority when open.

## Volume and themes

Press **Y** to open Settings, then **RB** for **Audio**. The slider goes from 0% to 200%. The center mark is normal volume. Boost quieter titles above 100% and lower the level if loud scenes distort. Press **A** to mute or unmute. During playback you can also select the speaker icon. Plex6 remembers the level and mute state. Windows, the game and Digamma keep their own volumes.

![Plex6 volume at 200%](docs/audio-night.png)

Press **Y** then **LB** for **Themes**. Preview a look with the D-pad, press **A** to keep it or **B** to cancel. Choose the original **Sunset**, charcoal and gold [Plex](docs/library-plex.png), white-on-black [Minimal](docs/library-minimal.png) or moonlit **Vice Nights**. Themes leave video colors and picture preferences unchanged.

![Previewing Vice Nights](docs/themes-night.png)

## Adjust the picture

![Picture settings with a preview](docs/picture.png)

[See the Shared TV controls](docs/tv-settings.png)

Press **Y** or select **Settings** in the library. Use **LB/RB** to switch tabs, **D-pad up/down** to select a row and **left/right** to change its value. Press **B** or **Y** to go back.

- **Picture** changes Plex6 video only. Adjust scaling, scanlines, brightness, contrast, saturation, gamma and temperature. Check the live or paused preview, or use the sample picture while browsing. Choose **Reset picture** and press **A** twice to reset just these seven settings. Preferences are saved in `%LOCALAPPDATA%\Plex6\tv-picture.bin`.
- **Shared TV** changes the receiver for all TV apps, including Digamma TV. Set exposure, glow, TV brightness, texture resolution, target FPS, picture-in-picture, screen visibility, TV locking, power-on behavior, aspect ratio and CRT scanlines. This tab requires a connection to the matching in-game receiver.

## If something looks wrong

- **No prompt** — Check native mods, VISE and VIper. Close the phone and menus. Face the TV with a clear view of the screen on the same floor. Try standing within 3.4 m or sitting near the centerline within 5.75 m. The receiver needs a compatible screen material. Some decorative TVs cannot display a feed.
- **Two audio tracks** — Turn off the regular broadcast before choosing Plex6. Automatic shutoff works only at close range with a recognized English power prompt and the default F binding. The helper briefly reads the foreground game image in memory using Windows OCR and can press F once when it confirms the prompt.
- **Too bright or too dark** — For Plex6 alone, adjust **Picture → Brightness** or **Gamma**. For the whole TV, use **Shared TV → TV brightness**. Turn on **Glow** to use **Exposure** (EV).
- **Trouble linking** — Run `%LOCALAPPDATA%\Plex6\Plex6.exe` once from Windows to link, close it, then choose **Watch Plex6** in game. Check secure server connections and your account’s access if your library is missing.
- **Playback stalls** — Try a lower stream quality or Direct Play for compatible files. The stream quality and the resolution of the in-game TV are separate settings.

## Restore and privacy

Close the game and both players. Run **Restore previous setup.cmd** from the extracted Plex6 package to reverse this installation. An upgrade restores your previous Plex6 version. Keep the earlier installer for any further rollback. Leave the active VIper layout and `%LOCALAPPDATA%\Plex6\backups` in place.

If rolling back both apps, **reverse the installation order**. For a fresh Plex6-first setup, run Digamma TV’s **Restore.cmd** first. If you upgraded an existing pair, restore Plex6 0.2.19 first. Undo any earlier Plex6 upgrades made after you added Digamma TV, then run Digamma TV’s **Restore.cmd**.

The player protects the saved link with Windows encryption for the current user. Restore leaves account and resume data in your profile. Keep your Plex6 profile, linking codes, tokens and server details private. The release contains sample UI previews and no library media.

## Project

This is an independent, unofficial single-player mod. The receiver builds on VIper Community In-Game TV. The player draws on Netsix PC. See [credits and third-party notices](NOTICE.txt), [testing notes](docs/receiver-tests.txt) and the [GPL-3.0-or-later license](LICENSE) for code. The previews show sample data. Artwork and trademarks belong to their respective owners.
