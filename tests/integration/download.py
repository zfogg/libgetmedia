#!/usr/bin/env python3
"""Exercise atomic file downloads against a deterministic local server."""

import http.server
from pathlib import Path
import subprocess
import sys
import tempfile
import threading


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path.startswith("/probe-"):
            assert self.headers.get("Range") == "bytes=0-0"
            self.send_response(200 if self.path == "/probe-ignore" else 206)
            if self.path != "/probe-missing":
                self.send_header(
                    "ETag", 'W/"weak"' if self.path == "/probe-weak" else '"version1"'
                )
            self.send_header(
                "Content-Range",
                "bytes 0-0/*" if self.path == "/probe-unknown" else "bytes 0-0/20",
            )
            self.send_header("Content-Length", "1")
            self.end_headers()
            try:
                self.wfile.write(b"d")
            except (BrokenPipeError, ConnectionResetError):
                pass
            return
        if self.path.startswith("/resume-"):
            assert self.headers.get("Range") == "bytes=6-19"
            assert self.headers.get("If-Range") == '"version1"'
            self.send_response(200 if self.path == "/resume-ignore" else 206)
            self.send_header(
                "ETag", '"changed"' if self.path == "/resume-changed" else '"version1"'
            )
            self.send_header("Content-Range", "bytes 6-19/20")
            body = b" media" if self.path == "/resume-short" else b" media payload"
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            try:
                self.wfile.write(body)
            except (BrokenPipeError, ConnectionResetError):
                pass
            return
        if self.path == "/blob":
            payload = b"first-second-third"
            try:
                start, end = self.headers["Range"].removeprefix("bytes=").split("-")
                start, end = int(start), int(end)
                body = payload[start : end + 1]
                self.send_response(206)
                self.send_header("Content-Range", f"bytes {start}-{end}/{len(payload)}")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)
            except (BrokenPipeError, ConnectionResetError):
                pass
            return
        contents = {
            "/direct": b"direct media payload",
            "/list.m3u8": b"#EXTM3U\n#EXT-X-TARGETDURATION:2\n#EXTINF:1,\nfirst\n#EXTINF:1,\nsecond\n#EXTINF:1,\nthird\n#EXT-X-ENDLIST\n",
            "/cmaf.m3u8": b'#EXTM3U\n#EXT-X-TARGETDURATION:2\n#EXT-X-MAP:URI="first"\n#EXTINF:1,\nsecond\n#EXTINF:1,\nthird\n#EXT-X-ENDLIST\n',
            "/ranges.m3u8": b'#EXTM3U\n#EXT-X-TARGETDURATION:2\n#EXT-X-MAP:URI="blob",BYTERANGE="6@0"\n#EXTINF:1,\n#EXT-X-BYTERANGE:7@6\nblob\n#EXTINF:1,\n#EXT-X-BYTERANGE:5\nblob\n#EXT-X-ENDLIST\n',
            "/bad-range.m3u8": b"#EXTM3U\n#EXT-X-TARGETDURATION:2\n#EXTINF:1,\n#EXT-X-BYTERANGE:6@0\nfirst\n#EXT-X-ENDLIST\n",
            "/manifest.mpd": b"<MPD xmlns='urn:mpeg:dash:schema:mpd:2011'><Period><AdaptationSet><Representation id='video'><SegmentList><Initialization sourceURL='first'/><SegmentURL media='second'/><SegmentURL media='third'/></SegmentList></Representation></AdaptationSet></Period></MPD>",
            "/first": b"first-",
            "/second": b"second-",
            "/third": b"third",
        }
        body = contents.get(self.path)
        if body is None:
            self.send_error(404)
            return
        try:
            self.send_response(200)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        except (BrokenPipeError, ConnectionResetError):
            pass

    def log_message(self, *_args):
        pass


with tempfile.TemporaryDirectory(prefix="getmedia-download-") as directory:
    with http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            subprocess.run(
                [
                    sys.argv[1],
                    f"http://127.0.0.1:{server.server_port}/",
                    str(Path(directory) / "output.bin"),
                ],
                check=True,
                timeout=20,
            )
        finally:
            server.shutdown()
            thread.join()
    assert sorted(path.name for path in Path(directory).iterdir()) == ["output.bin"]
