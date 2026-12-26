"""Run a receiver handoff with both Windows players in an isolated, empty profile.
Usage: python test_digamma.py RECEIVER_TEST_EXE DIGAMMATV_EXE PLEX6_EXE
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import ctypes
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import time


def require_closed():
    k32 = ctypes.WinDLL("kernel32", use_last_error=True)
    k32.OpenMutexW.argtypes = ctypes.c_uint32, ctypes.c_int, ctypes.c_wchar_p
    k32.OpenMutexW.restype = ctypes.c_void_p
    k32.CloseHandle.argtypes = ctypes.c_void_p,
    h = k32.OpenMutexW(0x100000, 0, r"Local\Plex6-Player-0.2")
    if h:
        k32.CloseHandle(h)
        raise RuntimeError("Close Plex6 before this test")
    if ctypes.get_last_error() != 2:
        raise RuntimeError("Could not check whether Plex6 is open")


def check(args):
    require_closed()
    with tempfile.TemporaryDirectory(dir=Path.cwd(),prefix="digamma-fixture-") as d:
        root = Path(d).resolve()
        runner = root / "vodka-continued"
        app = runner / "mods" / "Digamma-Desktop"
        plex = root / "Plex6"
        app.mkdir(parents=True)
        plex.mkdir()
        marker = plex / "link.v1"
        marker.write_bytes(b"isolated-test")
        host = runner / "vodka-continued.exe"
        shutil.copyfile(args.receiver,host)
        shutil.copyfile(args.digamma,app/"DigammaTV.exe")
        shutil.copyfile(args.plex,plex/"Plex6.exe")
        try:
            result = subprocess.run(
                [host,"--ignored","--exact","plex::tests::dual_app_handoff_in_scratch_profile"],
                cwd=root, env=dict(os.environ,LOCALAPPDATA=str(root)),
                text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                creationflags=subprocess.CREATE_NO_WINDOW, timeout=30)
            print(result.stdout)
            if result.returncode or "1 passed" not in result.stdout:
                raise RuntimeError("Dual-player test failed")
        finally:
            end = time.monotonic()+12
            while list(runner.glob("*.shm")) and time.monotonic() < end:
                time.sleep(.1)
            time.sleep(.15)
        assert not list(runner.glob("*.shm"))
        assert marker.read_bytes()==b"isolated-test"
        require_closed()
        print("PASS separate files, Plex6 to Digamma to Plex6, room handoff, no stale surfaces or player")


if __name__=="__main__":
    parser=argparse.ArgumentParser()
    for name in ("receiver","digamma","plex"):
        parser.add_argument(name,type=Path)
    check(parser.parse_args())
