"""Serve a deterministic silent audio/video file to reader integration tests."""

import http.server
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
from local_http import LocalHTTPServer

with tempfile.TemporaryDirectory(prefix="getmedia-reader-") as directory:
    fixture = Path(directory) / "sample.mp4"
    subprocess.run(
        [
            sys.argv[2],
            "-nostdin",
            "-hide_banner",
            "-loglevel",
            "error",
            "-f",
            "lavfi",
            "-i",
            "testsrc=size=32x32:rate=5",
            "-f",
            "lavfi",
            "-i",
            "anullsrc=r=8000:cl=mono",
            "-t",
            "1",
            "-c:v",
            "mpeg4",
            "-c:a",
            "aac",
            "-shortest",
            "-movflags",
            "+faststart",
            str(fixture),
        ],
        check=True,
        timeout=20,
    )
    media = {"/sample.mp4": fixture.read_bytes(), "/bad.mp4": b"not a media file"}
    for stream, name in (("0:v:0", "video.mp4"), ("0:a:0", "audio.mp4")):
        target = Path(directory) / name
        subprocess.run(
            [
                sys.argv[2],
                "-nostdin",
                "-hide_banner",
                "-loglevel",
                "error",
                "-i",
                str(fixture),
                "-map",
                stream,
                "-c",
                "copy",
                "-movflags",
                "+faststart",
                str(target),
            ],
            check=True,
            timeout=20,
        )
        media["/" + name] = target.read_bytes()
    seek_fixture = Path(directory) / "seek.mp4"
    subprocess.run(
        [
            sys.argv[2],
            "-nostdin",
            "-hide_banner",
            "-loglevel",
            "error",
            "-f",
            "lavfi",
            "-i",
            "testsrc2=size=320x240:rate=10",
            "-t",
            "2",
            "-c:v",
            "mpeg4",
            "-b:v",
            "1000k",
            "-threads",
            "1",
            str(seek_fixture),
        ],
        check=True,
        timeout=20,
    )
    media["/seek.mp4"] = seek_fixture.read_bytes()
    assert len(media["/seek.mp4"]) > 65536
    range_starts = []
    changes = []
    for width in (32, 64):
        target = Path(directory) / f"change-{width}.ts"
        subprocess.run(
            [
                sys.argv[2],
                "-nostdin",
                "-hide_banner",
                "-loglevel",
                "error",
                "-f",
                "lavfi",
                "-i",
                f"testsrc=size={width}x{width}:rate=5",
                "-t",
                "0.6",
                "-c:v",
                "mpeg2video",
                "-f",
                "mpegts",
                str(target),
            ],
            check=True,
            timeout=20,
        )
        changes.append(target.read_bytes())
    media["/changes.ts"] = b"".join(changes)
    media["/list.m3u8"] = (
        b"#EXTM3U\n#EXT-X-TARGETDURATION:1\n#EXTINF:1,\nsample.mp4\n#EXT-X-ENDLIST\n"
    )
    media["/manifest.mpd"] = (
        b"<MPD xmlns='urn:mpeg:dash:schema:mpd:2011'><Period>"
        b"<AdaptationSet><Representation id='sample'><SegmentList>"
        b"<SegmentURL media='sample.mp4'/></SegmentList>"
        b"</Representation></AdaptationSet></Period></MPD>"
    )

    class Handler(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            data = media.get(self.path)
            if data is None:
                self.send_error(404)
                return
            if self.path == "/seek.mp4" and self.headers.get("Range"):
                start, end = (
                    int(value) for value in self.headers["Range"][6:].split("-")
                )
                range_starts.append(start)
                chunk = data[start : end + 1]
                self.send_response(206)
                self.send_header("Content-Range", f"bytes {start}-{end}/{len(data)}")
                self.send_header("ETag", '"reader-v1"')
                self.send_header("Content-Length", str(len(chunk)))
                self.end_headers()
                try:
                    self.wfile.write(chunk)
                except (ConnectionError, BrokenPipeError):
                    pass
                return
            self.send_response(200)
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            try:
                self.wfile.write(data)
            except (ConnectionError, BrokenPipeError):
                pass

        def log_message(self, *_args):
            pass

    with LocalHTTPServer(("127.0.0.1", 0), Handler) as server:
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            subprocess.run(
                [sys.argv[1]],
                check=True,
                timeout=30,
                env={
                    **os.environ,
                    "GETMEDIA_TEST_ARGUMENT_1": f"http://127.0.0.1:{server.server_port}/sample.mp4",
                },
            )
            assert any(start > 0 for start in range_starts), (
                "reader never sought via a range request"
            )
        finally:
            server.shutdown()
            thread.join()
