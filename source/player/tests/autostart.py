"""Windows receiver/companion integration test in a temporary offline profile.
Run with the Rust test executable path and the release Plex6.exe as arguments.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
import argparse
import ctypes
import os
import shutil
import subprocess
import tempfile
import time

def run(receiver, app, prompt=None):
    kernel=ctypes.WinDLL("kernel32", use_last_error=True)
    open_mutex=kernel.OpenMutexW
    open_mutex.argtypes=(ctypes.c_ulong, ctypes.c_int, ctypes.c_wchar_p)
    open_mutex.restype=ctypes.c_void_p
    def active():
        h=open_mutex(0x00100000, False, r"Local\Plex6-Player-0.2")
        if not h:
            if ctypes.get_last_error()!=2:
                raise OSError("Cannot verify that Plex6 is closed")
            return False
        kernel.CloseHandle(ctypes.c_void_p(h))
        return True
    if active():
        raise RuntimeError("Close Plex6 before this test")
    with tempfile.TemporaryDirectory(dir=Path.cwd(),prefix="plex6-fixture-") as tmp:
        root=Path(tmp).resolve()
        host=root/'vodka-continued'
        player=root/'Plex6'
        host.mkdir()
        player.mkdir()
        # A deliberately invalid saved record puts the player on its static
        # recovery screen without contacting Plex or interacting with an account.
        (player/'link.v1').write_bytes(b'isolated-test')
        guest=root/'guest-game'
        guest.mkdir()
        sentinel=guest/'tv_surface.shm'
        sentinel.write_bytes(b'separate guest image folder')
        exe=host/'vodka-continued.exe'
        shutil.copyfile(receiver,exe)
        surface=host/'tv_surface.shm'
        def check(mode):
            env=dict(os.environ,LOCALAPPDATA=str(root),PLEX6_TEST_MODE=mode)
            result=subprocess.run([exe,"--ignored","--exact","plex::tests::launch_real_player_in_scratch_profile"],
                    cwd=guest,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,
                    text=True,timeout=25,creationflags=subprocess.CREATE_NO_WINDOW)
            if result.returncode or "1 passed" not in result.stdout:
                raise RuntimeError(f"Test {mode} exit {result.returncode}: {result.stdout}")
            print("PASS",mode)
        check("missing")
        shutil.copyfile(app,player/"Plex6.exe")
        if prompt:
            shutil.copyfile(prompt,player/"Plex6Prompt.exe")
        surface.write_bytes(b"unrelated producer")
        check("busy")
        if surface.read_bytes()!=b"unrelated producer":
            raise RuntimeError("Unrelated TV file changed")
        surface.unlink()
        try:
            check("launch")
        finally:
            until=time.monotonic()+12
            while (surface.exists() or active()) and time.monotonic()<until:
                time.sleep(.1)
        if surface.exists() or active():
            raise RuntimeError("Player failed to exit with its parent")
        if sentinel.read_bytes()!=b'separate guest image folder':
            raise RuntimeError("Guest file changed")
        if (player/'link.v1').read_bytes()!=b'isolated-test':
            raise RuntimeError("Test link changed")
        print("PASS first frame, reuse, reconnect, host-exit shutdown, no surviving player or TV file")
        if prompt:
            print("PASS prompt reader refused a non-game host")

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("test_exe",type=Path)
    p.add_argument("companion",type=Path)
    p.add_argument("--prompt",type=Path)
    args=p.parse_args()
    run(args.test_exe.resolve(strict=True), args.companion.resolve(strict=True), args.prompt)
