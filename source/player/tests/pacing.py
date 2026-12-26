"""Offline delivery benchmark. Requires x64 VLC 3, FFmpeg with libx264 and LLVM-MinGW.

Example: python tests/pacing.py --ffmpeg /path/to/ffmpeg.exe
Optional --baseline and --phone take older TV and Netsix PC *source* directories.
The TV test ends after publication to an isolated VSRF mapping. The phone test
ends at the returned framebuffer, with a simulated 120 Hz host. No game needed.
"""
# SPDX-License-Identifier: GPL-3.0-or-later
import argparse
import os
from pathlib import Path
import shutil
import subprocess
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default="x86_64-w64-mingw32-clang.exe")
    parser.add_argument("--ffmpeg", required=True)
    parser.add_argument("--baseline", type=Path)
    parser.add_argument("--phone", type=Path)
    parser.add_argument("--scratch", type=Path, default=ROOT / "build")
    parser.add_argument("--panel",action="store_true",help="Exercise the Windows layer with 4 Hz receiver ticks")
    args = parser.parse_args()
    cc = Path(shutil.which(args.cc) or args.cc).resolve(strict=True)
    windres = cc.with_name("x86_64-w64-mingw32-windres.exe")
    ffmpeg = Path(shutil.which(args.ffmpeg) or args.ffmpeg).resolve(strict=True)
    args.scratch.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=args.scratch.resolve()) as path:
        tmp = Path(path)

        def run(*cmd, cwd=tmp):
            subprocess.run(cmd, cwd=cwd, check=True, timeout=75,
                           env=dict(os.environ, TMP=path, TEMP=path))

        builds = {}
        for name, source in (("baseline", args.baseline), ("TV", ROOT), ("Netsix", args.phone)):
            if source is None:
                continue
            src = source.resolve(strict=True)
            res = tmp / (name + ".o")
            files = [src / "video_player.c", src / "view.c"]
            if name == "Netsix":
                # Eight placeholders for the phone view's required app icons.
                (tmp / "icon.raw").write_bytes(b"\0" * (256 * 256 * 4))
                (tmp / "phone.rc").write_text("".join(f'{101+i} RCDATA "icon.raw"\n'
                                                       for i in range(8)), encoding="ascii")
                run(windres, "-i", "phone.rc", "-O", "coff", "-o", res)
            else:
                run(windres, "-i", "skin.rc", "-O", "coff", "-o", res, cwd=src)
                files.extend([src / "skin.c", src / "vsrf.c"])
            binary = builds[name] = tmp / (name + ".exe")
            extra = ["-DPANEL_PACING"] if args.panel and name=="TV" else []
            run(cc, "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror", "-I", src,
                *extra, "-D" + name.upper() + "=1", ROOT / "tests/pacing.c", *files,
                res, "-lgdi32", "-lole32", "-lwindowscodecs", "-o", binary)

        for fps in (30, 60):
            # Encode the frame index as nine black/white squares, readable after
            # lossy compression and either decoder's downscale. 7 * 60 < 512.
            bars = ["drawbox=128:32:576:64:black:fill"]
            bars += [f"drawbox={128+64*i}:32:64:64:white:fill:enable='bitand(n,{1<<i})'"
                     for i in range(9)]
            run(ffmpeg, "-nostdin", "-v", "error", "-f", "lavfi", "-i",
                f"testsrc2=size=1280x720:rate={fps}:duration=7", "-vf", ",".join(bars),
                "-an", "-c:v", "libx264",
                "-threads", "2", "-preset", "ultrafast", "-pix_fmt", "yuv420p",
                "-movflags", "+faststart", "-y", "clip.mp4")
            for name, binary in builds.items():
                print(f"{fps} fps {name}", end="  ", flush=True)
                run(binary, str(fps))


if __name__ == "__main__":
    main()
