"""Build and check Plex6 on Windows x64. No game or live Plex account needed.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from pathlib import Path
import subprocess
import shutil
from tempfile import TemporaryDirectory
import sys

ROOT = Path(__file__).resolve().parent
SOURCES = ["app.c", "view.c", "catalog.c", "history.c", "art.c", "plex_video.c",
           "resume_store.c", "plex_timeline.c", "video_player.c", "net.c", "vsrf.c", "link.c", "link_store.c","skin.c","panel.c"]
LIBS = ["-lgdi32", "-lxinput1_4", "-lwinhttp", "-lole32", "-lwindowscodecs", "-lcomdlg32", "-lshell32", "-lcrypt32"]
FLAGS = ["-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror", "-I.", "-Wl,--no-insert-timestamp"]
TESTS = {
    "audio": ["plex_video.c", "net.c", "tests/client_id.c", "-lwinhttp"],
    "pad_buttons": [],
    "search": ["plex_video.c", "tests/client_id.c"],
    "catalog": ["catalog.c", "resume_store.c"],
    "plex_video": ["plex_video.c", "tests/client_id.c"],
    "plex_timeline": ["plex_timeline.c", "plex_video.c", "tests/client_id.c"],
    "resume_store": ["resume_store.c"],
    "vsrf": ["vsrf.c"],
    "link_store": ["link_store.c", "-lcrypt32"],
    "link": ["link_store.c", "net.c", "tests/client_id.c", "-lwinhttp", "-lole32", "-lcrypt32"],
}

def run(*cmd, cwd=ROOT):
    subprocess.run(cmd, cwd=cwd, check=True)

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--cc", default="x86_64-w64-mingw32-clang.exe")
    p.add_argument("--windres", help="x86_64-w64-mingw32-windres.exe next to compiler by default")
    p.add_argument("--out", type=Path, default=ROOT / "build")
    p.add_argument("--test", action="store_true")
    p.add_argument("--ffmpeg", type=Path, help="Path to FFmpeg with libx264, for --test")
    args = p.parse_args()
    if args.test and not args.ffmpeg:
        p.error("supply --ffmpeg for the offline playback checks")
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    exe = out / "Plex6.exe"
    assets = out / "skin.res.o"
    windres = args.windres or Path(shutil.which(args.cc) or args.cc).with_name("x86_64-w64-mingw32-windres.exe")
    run(windres, "-i", "skin.rc", "-O", "coff", "-o", assets)
    run(args.cc, *FLAGS, "-municode", "-mwindows", *SOURCES, assets, *LIBS, "-o", exe)
    print("Built", exe, flush=True)
    if not args.test:
        return
    with TemporaryDirectory(dir=out) as tmp:
        folder = Path(tmp)
        for test, files in TESTS.items():
            binary = folder / (test + "_test.exe")
            run(args.cc, *FLAGS, "tests/" + test + "_test.c", *files, "-o", binary)
            run(binary, folder / "fixture.tmp", cwd=folder)
        settings = folder / "settings_test.exe"
        run(args.cc, *FLAGS, "tests/settings_test.c", *SOURCES[1:], assets, *LIBS, "-o", settings)
        run(settings, cwd=folder)
        preview = folder / "preview.exe"
        run(args.cc, *FLAGS, "tests/preview.c", "view.c", "skin.c", assets, "-lgdi32", "-lole32", "-lwindowscodecs", "-o", preview)
        run(preview, cwd=folder)
        ffmpeg = args.ffmpeg.resolve(strict=True)
        screens = ["home", "library", "signal", "titles", "transport", "more", "hidden", "link",
                   "servers", "search", "desktop", "picture", "picture-video", "tv-settings", "themes-sunset",
                   "audio-sunset", "muted"]
        screens.extend(f"{page}-{theme}" for theme in ("plex", "minimal", "night")
                       for page in ("library", "themes", "picture", "transport", "audio"))
        for stem in screens:
            run(ffmpeg, "-nostdin", "-v", "error", "-f", "rawvideo", "-pix_fmt", "bgra",
                "-video_size", "960x540", "-i", folder / (stem + ".bgra"), "-frames:v", "1",
                "-y", out / (stem + ".png"))
        local = folder / "mock-only.exe"
        run(args.cc, *FLAGS, "-DTV_LINK_TEST", "-municode", "-mwindows", *SOURCES, assets, *LIBS, "-o", local)
        run(sys.executable, "-B", "tests/e2e.py", exe, ffmpeg, "--linked-exe", local)
    print("Offline checks passed.")

if __name__ == "__main__":
    main()
