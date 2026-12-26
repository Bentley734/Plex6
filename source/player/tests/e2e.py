"""Offline Windows smoke test: python e2e.py path/to/Plex6.exe path/to/ffmpeg.exe

Runs the headless probe in a private folder. No game, live Plex server or
existing configuration is needed. Uses Python's standard library only.
Pass --linked-exe path/to/test.exe to also exercise the TV_LINK_TEST build.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import ctypes
from ctypes import wintypes
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import mmap
import msvcrt
import os
from pathlib import Path
import re
import struct
import subprocess
import tempfile
import threading
import time
from urllib.parse import parse_qs, unquote, urlsplit


SECTIONS = "/library/sections"
LIBRARY = SECTIONS + "/1/all"
TITLE = "/library/metadata/42"
POSTER = TITLE + "/thumb/1"
PART = "/library/parts/42/123456/file.mp4"
VIDEO = "/video/:/transcode/universal/"
MOVIE = {"type": "movie", "title": "Silent patterns", "ratingKey": "42",
         "duration": 12000, "thumb": POSTER, "key": TITLE}
WIDTH, HEIGHT = 960, 540
PINS = "/api/v2/pins"
PIN_ID = 5678123456  # A 32-bit ID would hide accidental truncation.
POLL = f"{PINS}/{PIN_ID}"
RESOURCES = "/api/v2/resources"
ACCOUNT, SERVER, DECOY = "account-only-fake", "synthetic-only", "player-only-fake"
SECRETS = (ACCOUNT, SERVER, DECOY)


def make_media(ffmpeg, folder, server):
    # A moving strip at the top, green through the center and alternating
    # red/blue on the right. Check the picture itself, away from transport UI.
    source = ("testsrc2=size=1280x720:rate=24:duration=12,"
              "drawbox=0:40:850:680:lime:fill,drawbox=850:40:430:680:red:fill,"
              "drawbox=850:40:430:680:blue:fill:enable='gte(mod(t,1),0.5)'")
    cmd = [ffmpeg, "-nostdin", "-v", "error"]
    server.stream = subprocess.check_output([
        *cmd, "-f", "lavfi", "-i", source, "-f", "lavfi", "-i",
        "anullsrc=r=48000:cl=stereo:d=12", "-c:v", "libx264", "-preset", "ultrafast",
        "-c:a", "aac", "-f", "matroska", "-live", "1", "pipe:1"], timeout=30)
    mp4 = folder / "clip.mp4"
    caption = folder / "sample.srt"
    caption.write_text("1\n00:00:00,150 --> 00:00:11,600\nTest caption\n", encoding="ascii")
    subprocess.run([*cmd, "-i", "pipe:0", "-i", caption, "-map", "0:v:0", "-map", "0:a:0",
                    "-map", "0:a:0", "-map", "1:s:0", "-c", "copy", "-c:s", "mov_text",
                    "-movflags", "+faststart", mp4],
                   input=server.stream, check=True, timeout=30)
    server.movie = mp4.read_bytes()
    server.poster = subprocess.check_output([
        *cmd, "-f", "lavfi", "-i", "testsrc2=size=96x144",
        "-frames:v", "1", "-c:v", "png", "-f", "image2pipe", "pipe:1"], timeout=15)


class Plex(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *args):
        pass

    def handle(self):
        try:
            super().handle()
        except (BrokenPipeError, ConnectionAbortedError, ConnectionResetError):
            pass  # The player can close a stream before the end.

    def send_bytes(self, body, kind="application/json", byte_range=None, status=200):
        self.send_response(206 if byte_range else status)
        if byte_range:
            self.send_header("Content-Range", byte_range)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def reject(self, code, reason):
        self.server.errors.append(reason)
        self.send_error(code)

    def do_GET(self):
        url = urlsplit(self.path)
        path, args, server = url.path, parse_qs(url.query), self.server
        if self.headers.get("X-Plex-Token") != "synthetic-only" or "synthetic-only" in self.path:
            return self.reject(403, "Expected the test token only in a request header")
        server.paths.append(path)
        if path == SECTIONS:
            data = {"Directory": [{"type": "movie", "title": "Fixture movies", "key": "1"}]}
        elif path == LIBRARY:
            data = {"size": 1, "totalSize": 1, "offset": 0, "Metadata": [MOVIE]}
        elif path in ("/hubs/continueWatching/items", "/hubs/continueWatching"):
            data = {"size": 0, "Metadata": [], "Hub": []}
        elif path == POSTER:
            return self.send_bytes(server.poster, "image/png")
        elif path == TITLE:
            media = {"width": 1280, "height": 720, "videoCodec": "h264",
                     "audioCodec": "aac", "container": "mp4", "Part": [{"key": PART}]}
            chapters = [{"startTimeOffset": t} for t in (0, 3000, 9000)]
            data = {"Metadata": [dict(MOVIE, Media=[media], Chapter=chapters)]}
        elif path == PART:
            buf = server.movie
            if "Range" in self.headers:
                match = re.fullmatch(r"bytes=(\d+)-(\d*)", self.headers["Range"])
                if not match or int(match[1]) >= len(buf):
                    return self.reject(416, "Invalid Direct Play range")
                start = int(match[1])
                end = min(int(match[2] or len(buf) - 1), len(buf) - 1)
                return self.send_bytes(buf[start:end + 1], "video/mp4",
                                       f"bytes {start}-{end}/{len(buf)}")
            return self.send_bytes(buf, "video/mp4")
        elif path == VIDEO + "decision":
            server.opened.add(args.get("session", [""])[0])
            data = {"transcodeDecisionCode": 1001}
        elif path == VIDEO + "start.mkv":
            if args.get("path") != [TITLE] or args.get("session", [None])[0] not in server.opened:
                return self.reject(400, "Unexpected movie or transcode session")
            self.send_response(200)
            self.send_header("Content-Type", "video/x-matroska")
            self.send_header("Transfer-Encoding", "chunked")
            self.end_headers()
            for i in range(0, len(server.stream), 11759):
                block = server.stream[i:i + 11759]
                self.wfile.write(b"%x\r\n" % len(block) + block + b"\r\n")
            return self.wfile.write(b"0\r\n\r\n")
        elif path == VIDEO + "stop":
            server.stopped.add(args.get("session", [""])[0])
            return self.send_bytes(b"", "text/plain")
        elif path == "/:/timeline":
            if args.get("ratingKey") != ["42"]:
                return self.reject(400, "Unexpected timeline item")
            return self.send_bytes(b"", "text/plain")
        else:
            return self.reject(404, f"Unexpected request for {path}")
        self.send_bytes(json.dumps({"MediaContainer": data}).encode())

    do_POST = do_GET


class LinkedPlex(Plex):
    """Use one loopback origin for two services with disjoint credentials."""

    def do_GET(self):
        server = self.server
        url = urlsplit(self.path)
        path = url.path
        args = parse_qs(url.query, keep_blank_values=True)
        tokens = self.headers.get_all("X-Plex-Token", [])
        other = unquote(self.path) + "\n".join(v for k, v in self.headers.items()
                                              if k.lower() != "x-plex-token")
        if any(secret in other for secret in SECRETS) or any(k.lower() == "x-plex-token" for k in args):
            return self.reject(403, "A credential escaped its token header")
        if path != "/identity" or tokens:
            client = self.headers.get("X-Plex-Client-Identifier", "").strip()
            if not client or self.headers.get("X-Plex-Product") != "Plex6":
                return self.reject(400, "Expected a client ID and Plex6 product header")
            if server.client_id is None:
                server.client_id = client
            if server.client_id != client:
                return self.reject(403, "The client ID changed during pairing or restart")
        if path not in (PINS, POLL, RESOURCES, "/identity"):
            if tokens != [SERVER] or "/identity" not in server.paths:
                return self.reject(403, "Media request before discovery or with wrong server token")
            return super().do_GET()
        if "application/json" not in self.headers.get("Accept", ""):
            return self.reject(400, "Expected JSON for pairing and discovery")
        if self.command != ("POST" if path == PINS else "GET"):
            return self.reject(405, "Incorrect HTTP method for pairing or discovery")
        if path in (PINS, POLL):
            if server.restart:
                return self.reject(403, "The saved account should not prompt for a second PIN")
            if tokens or args or int(self.headers.get("Content-Length", 0)):
                return self.reject(400, "Expected an empty, unauthenticated short PIN request")
            if (path == PINS and server.paths) or (path == POLL and PINS not in server.paths):
                return self.reject(400, "Unexpected PIN request order")
            server.paths.append(path)
            # Deliberately keep authToken null for at least one poll.
            authorized = server.paths.count(POLL) >= 2
            data = {"id": PIN_ID, "code": "K7MX", "expiresIn": 120,
                    "clientIdentifier": server.client_id, "authToken": ACCOUNT if authorized else None}
            return self.send_bytes(json.dumps(data).encode(), status=201 if path == PINS else 200)
        if path == RESOURCES:
            if tokens != [ACCOUNT] or (not server.restart and server.paths.count(POLL) < 2):
                return self.reject(403, "Expected a linked account for resources")
            if args != {key: ["1"] for key in ("includeHttps", "includeRelay", "includeIPv6")}:
                return self.reject(400, "Incomplete discovery query")
            conn = {"protocol": "http", "address": "127.0.0.1", "port": server.server_port,
                    "uri": f"http://127.0.0.1:{server.server_port}", "local": True, "relay": False}
            data = [{"name": "Fixture player", "product": "Plex Web", "provides": "player",
                     "clientIdentifier": "fixture-player", "accessToken": DECOY, "connections": [conn]},
                    {"name": "Fixture library", "product": "Plex Media Server", "provides": "server",
                     "clientIdentifier": "fixture-server", "accessToken": SERVER, "connections": [conn],
                     "owned": True, "presence": True, "httpsRequired": False}]
        else:
            if RESOURCES not in server.paths or tokens not in ([], [SERVER]):
                return self.reject(403, "Unexpected identity check or account token sent to PMS")
            data = {"MediaContainer": {"size": 0, "machineIdentifier": "fixture-server"}}
        server.paths.append(path)
        self.send_bytes(json.dumps(data).encode())

    do_POST = do_GET


# Python open() would deny the producer's FILE_FLAG_DELETE_ON_CLOSE.
kernel = ctypes.WinDLL("kernel32", use_last_error=True)
open_shared = kernel.CreateFileW
open_shared.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, wintypes.LPVOID,
                        wintypes.DWORD, wintypes.DWORD, wintypes.HANDLE]
open_shared.restype = wintypes.HANDLE


def map_surface(path):
    handle = open_shared(str(path), 0x80000000, 7, None, 3, 0, None)
    if handle == wintypes.HANDLE(-1).value:
        raise ctypes.WinError(ctypes.get_last_error())
    with os.fdopen(msvcrt.open_osfhandle(handle, os.O_RDONLY | os.O_BINARY), "rb") as f:
        if os.fstat(f.fileno()).st_size >= 4096:
            return mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)


def sample(surface):
    # Observe a stable publication without competing with a test consumer.
    magic, version, size, width, height, base = struct.unpack_from("<4sIQIIQ", surface)
    if magic == bytes(4) or struct.unpack_from("<I", surface, 140)[0] != 1:
        return None
    stride = (width * height * 4 + 4095) & ~4095
    if ((magic, version, width, height) != (b"VSRF", 1, WIDTH, HEIGHT)
            or base < 4096 or not base + 3 * stride <= size <= len(surface)):
        raise AssertionError(f"Invalid VSRF region: {magic!r} v{version} {width}x{height} {size=}")
    middle, front = struct.unpack_from("<I4xI", surface, 128)
    slot = (middle if middle & 4 else front) & 3
    if slot >= 3:
        raise AssertionError(f"Invalid VSRF slot {slot}")
    header = 32 + 32 * slot
    w, h, seq = struct.unpack_from("<II16xQ", surface, header)
    published = struct.unpack_from("<Q", surface, 184)[0]
    if not seq or seq != published or (w, h) != (WIDTH, HEIGHT):
        return None
    row = base + stride * slot + (h // 2) * width * 4
    left, right = [struct.unpack_from("BBB", surface, row + x * 4) for x in (w // 4, 3 * w // 4)]
    if seq != struct.unpack_from("<Q", surface, 184)[0]:
        return None
    if left[0] <= 60 and left[2] <= 60 and left[1] >= 175 and right[1] <= 60:
        if right[2] >= 175 and right[0] <= 60:
            return seq, "red"
        if right[0] >= 175 and right[2] <= 60:
            return seq, "blue"
    return None


def probe(exe, folder, link_port=None):
    frames, surface = {}, None
    deadline = time.monotonic() + 45
    cmd = [exe, "--link-probe", folder, str(link_port)] if link_port else [exe, "--probe", folder]
    env = dict(os.environ, LOCALAPPDATA=str(folder)) if link_port else None
    with subprocess.Popen(cmd, cwd=folder, env=env, stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE, text=True, errors="replace") as child:
        try:
            while child.poll() is None:
                if time.monotonic() > deadline:
                    raise TimeoutError(f"Plex6 {cmd[1]} exceeded 45 seconds")
                if surface is None:
                    try:
                        surface = map_surface(folder / "tv_surface.shm")
                    except FileNotFoundError:
                        pass
                if surface is not None:
                    pixel = sample(surface)
                    if pixel:
                        frames[pixel[0]] = pixel[1]
                        if len(frames) >= 4 and len(set(frames.values())) == 2:
                            break
                time.sleep(0.02)
            if surface is not None and not surface.closed:
                surface.close()
            out, err = child.communicate(timeout=max(1, deadline - time.monotonic()))
        finally:
            if surface is not None and not surface.closed:
                surface.close()
            if child.poll() is None:
                child.kill()
                child.communicate()
    if link_port and any(token in out + err for token in SECRETS):
        raise AssertionError("Probe printed a credential")
    if child.returncode or "PROBE OK" not in out:
        raise AssertionError(f"Probe exited {child.returncode}: {out}\n{err}")
    if len(frames) < 4 or set(frames.values()) != {"red", "blue"}:
        raise AssertionError(f"No moving test pattern in VSRF ({len(frames)} matching frames). {out}")
    print(out.strip())


def linked_probes(exe, media):
    with tempfile.TemporaryDirectory() as temp, ThreadingHTTPServer(("127.0.0.1", 0), LinkedPlex) as server:
        folder = Path(temp)
        server.stream, server.movie, server.poster = media.stream, media.movie, media.poster
        server.client_id = None
        threading.Thread(target=server.serve_forever, daemon=True).start()
        try:
            for restart in (False, True):
                server.restart = restart
                server.paths, server.errors = [], []
                server.opened, server.stopped = set(), set()
                if restart:
                    checkpoint.unlink()
                print("Testing", "saved sign-in" if restart else "four-character PIN", flush=True)
                try:
                    probe(exe, folder, server.server_port)
                finally:
                    print("Loopback requests:", ", ".join(server.paths) or "none")
                    for problem in server.errors:
                        print(problem)
                paths = set(server.paths)
                required = {RESOURCES, "/identity", SECTIONS, LIBRARY, POSTER, "/:/timeline"}
                if server.errors or not required <= paths or not {PART, VIDEO + "start.mkv"} & paths:
                    raise AssertionError("Missing authorized discovery, library or playback requests")
                if not restart and (server.paths.count(PINS) != 1 or server.paths.count(POLL) < 2):
                    raise AssertionError("Expected one PIN and at least two polls")
                if server.opened != server.stopped or "" in server.opened:
                    raise AssertionError("Linked session left an open transcode")
                if not restart:
                    checkpoint, = folder.glob("watch-*.txt")
                if not checkpoint.is_file() or (folder / "tv_surface.shm").exists():
                    raise AssertionError("Expected a local checkpoint and a closed TV mapping")
                sealed = (folder / "link.v1").read_bytes()
                if len(sealed) <= 4 or int.from_bytes(sealed[:4], "little") != len(sealed) - 4:
                    raise AssertionError("Expected a length-prefixed saved account record")
                for file in folder.rglob("*"):
                    if file.is_file():
                        data = file.read_bytes()
                        if any(t.encode(enc) in data for t in SECRETS for enc in ("ascii", "utf-16le")):
                            raise AssertionError("Found a plaintext token in the private fixture folder")
        finally:
            server.shutdown()
    print("Verified PIN linking, token isolation, saved account reuse and playback on both runs.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("ffmpeg", type=Path)
    parser.add_argument("--linked-exe", type=Path, help="Separate test binary built with -DTV_LINK_TEST")
    args = parser.parse_args()
    if args.linked_exe and args.linked_exe.samefile(args.exe):
        parser.error("--linked-exe must be the separate test build")
    with tempfile.TemporaryDirectory() as temp, ThreadingHTTPServer(("127.0.0.1", 0), Plex) as server:
        folder = Path(temp)
        make_media(args.ffmpeg.resolve(strict=True), folder, server)
        (folder / "plex.txt").write_text(
            f"url=http://127.0.0.1:{server.server_port}\ntoken=synthetic-only\n", encoding="ascii")
        threading.Thread(target=server.serve_forever, daemon=True).start()
        try:
            for quality, expected in [(1, VIDEO + "start.mkv"), (2, PART)]:
                server.paths, server.errors = [], []
                server.opened, server.stopped = set(), set()
                print("Testing", "720p" if quality == 1 else "Direct Play", flush=True)
                (folder / "tv-prefs.bin").write_bytes(bytes([quality, 0]))
                (folder / "tv-resume.txt").unlink(missing_ok=True)
                probe(args.exe.resolve(strict=True), folder)
                print("Loopback requests:", ", ".join(server.paths) or "none")
                if server.errors or not {SECTIONS, LIBRARY, POSTER, expected, "/:/timeline"} <= set(server.paths):
                    raise AssertionError("Expected authorized library, movie, poster, playback and timeline requests")
                if server.opened != server.stopped or "" in server.opened:
                    raise AssertionError("Transcode sessions were missing or not closed")
                if not (folder / "tv-resume.txt").is_file() or (folder / "tv_surface.shm").exists():
                    raise AssertionError("Expected a local checkpoint and a closed TV mapping")
        finally:
            server.shutdown()
            for problem in server.errors:
                print(problem)
        print(f"Verified mock Plex playback and changing pixels on the {WIDTH}x{HEIGHT} VSRF surface.")
        if args.linked_exe:
            linked_probes(args.linked_exe.resolve(strict=True), server)


if __name__ == "__main__":
    main()

