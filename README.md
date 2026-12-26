# Plex6

Watch your Plex library on Jason’s living room TV in **Vodka Continued 1.1.1**. Start a show from the couch, click **L3** to step back into the room, and keep watching while you walk around or use your phone.

**[Download Plex6 0.2.15 for Windows x64](https://github.com/Bentley734/Plex6/releases/download/v0.2.15/Plex6-v0.2.15-win64.zip)** · [Release notes](https://github.com/Bentley734/Plex6/releases/tag/v0.2.15) · [Build from source](BUILD.md)

![Plex6 library with the remote controls visible](docs/library.png)

## What you need

- A working Windows x64 single-player installation of Vodka Continued 1.1.1 in `%LOCALAPPDATA%\vodka-continued`, with native mods enabled. This release targets game build 1.0.2.1.
- [VISE 0.9.8](https://github.com/letilav0/VISE/releases/tag/v0.9.8) with the matching `vise_core.dll` beside the runner. Setup checks this exact version.
- [VIper](https://github.com/viper-community/viper/releases/tag/v0.3.12) ABI 2. The tested build is 0.3.12. Install the native loader at `mods\viper_asi.dll` and the core under `mods\viper\core` or `%LOCALAPPDATA%\VIper\core`. Custom overrides are unsupported.
- [VLC 3 for Windows, 64-bit](https://www.videolan.org/vlc/download-windows.html), including its plugins in `%ProgramFiles%\VideoLAN\VLC`. Plex6 uses libVLC directly.
- An XInput-compatible controller, a Plex account and a Plex Media Server you can access over HTTPS. The server must be online. You can leave the Plex desktop app and VLC closed.

## Install and link

1. Close the game and Plex6. Download **Plex6-v0.2.15-win64.zip** from the release and extract the entire folder to a short local path. GitHub’s automatic source archives omit the compiled mod.
2. Run **Check installation.cmd**. Read the file plan and resolve any reported missing requirements. Then run **Install Plex6.cmd**. Keep the extracted folder for restore.
3. In game, face Jason’s TV from nearby or from the seating area. Choose **Watch Plex6** with **X** when the prompt appears. The player opens automatically in TV view.
4. On your phone or computer, sign in at [plex.tv/link](https://plex.tv/link) and enter the four characters shown on the TV. Keep the code private. Pick your server, browse your libraries or choose **Continue Watching**.

The package includes a modified VIper In-Game TV receiver. Setup can install it from scratch or back up and replace the recognized stock 0.1.17 receiver. Keep only one active copy. Existing settings are preserved. Setup stops if it finds a different build of a file it would replace.

## Use the remote

| When | Control | Action |
| --- | --- | --- |
| Near the TV | **Watch Plex6** | Start the player or return to the current show |
| Remote active | **L3** | Click and release the left stick alone to switch camera views |
| Browsing | **D-pad**, **A**, **B** | Move, select and go back |
| Library | **LB**, **X**, **RB** | Switch server, change playback quality and refresh |
| Browsing or playing | **Y** | Open TV Settings in room view |
| Playing | **D-pad left/right**, **A** | Highlight and activate an on-screen control |
| Playing | **D-pad up/down** | Adjust volume |

![Playback controls, chapter markers and episode details](docs/transport.png)

The playback bar hides after three seconds while video is running. Press a direction to bring it back. Use the on-screen controls to pause, skip, choose audio or subtitles, and change speed when available.

In room view, move the left stick to walk away. Playback continues while the game takes back input. The remote also releases after about four seconds of inactivity during playback or 30 seconds while paused or browsing. Choose **Watch Plex6** again to regain control. The phone and GameDeVIce take priority when open.

## If something looks wrong

- **No prompt** — Check native mods, VISE and VIper. Close any phone or menu, face the TV on the same floor and get a clear view of the screen. Try standing closer first.
- **Two audio tracks** — Turn off the regular broadcast before choosing Plex6. Automatic shutoff works only at close range with a recognized English power prompt and the default F binding. The helper briefly reads the foreground game image in memory using Windows OCR and can press F once when it confirms the prompt.
- **Room picture too bright or too dark** — Press **Y**, open **Picture, PiP & Performance** and adjust **Plex6 Room Brightness**. Enable emissive glow for the EV setting. TV view uses a separate picture path.
- **Trouble linking** — Run `%LOCALAPPDATA%\Plex6\Plex6.exe` once from Windows to link, close it, then choose **Watch Plex6** in game. Check secure server connections and your account’s access if your library is missing.
- **Playback stalls** — Try a lower stream quality or Direct Play for compatible files. The stream quality and the resolution of the in-game TV are separate settings.

## Restore and privacy

Close the game and player, then run **Restore previous setup.cmd** from the extracted package. The installer keeps backups and restore archives under `%LOCALAPPDATA%\Plex6\backups`. Restore reverses this installer’s changes and keeps existing or customized settings. Leave the active VIper layout in place until restore finishes.

The player protects the saved link with Windows encryption for the current user. Restore leaves account and resume data in your profile. Keep your Plex6 profile, linking codes, tokens and server details private. The release contains sample UI previews and no library media.

## Project

This is an independent, unofficial single-player mod. The receiver builds on VIper Community In-Game TV. The player draws on Netsix PC. See [credits and third-party notices](NOTICE.txt), [testing notes](docs/receiver-tests.txt) and the [GPL-3.0-or-later license](LICENSE) for code. The previews show sample data. Artwork and trademarks belong to their respective owners.
