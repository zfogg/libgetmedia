#!/usr/bin/env python3
"""Exercise curl's socket/timer integration against a local HTTP server."""

import faulthandler
import http.server

from local_http import LocalHTTPServer
import os
import subprocess
import sys
import threading
import time


faulthandler.dump_traceback_later(20, repeat=True)

second_started = threading.Event()
live_lock = threading.Lock()
live_requests = 0
gap_requests = 0
stale_requests = 0


class Handler(http.server.BaseHTTPRequestHandler):
    def do_POST(self):
        length = int(self.headers.get("Content-Length", "0"))
        body = self.rfile.read(length)
        if (
            self.path != "/player"
            or body != b'{"videoId":"fixture"}'
            or self.headers.get("X-Goog-Visitor-Id") != "visitor-123"
            or self.headers.get("Content-Type") != "application/json"
        ):
            self.send_error(400)
            return
        body = b"player response"
        self.send_response(200)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        global live_requests, gap_requests, stale_requests
        if self.path.startswith("/validated-"):
            assert self.headers.get("Range") == "bytes=6-10"
            assert self.headers.get("If-Range") == '"version1"'
            self.send_response(200 if self.path == "/validated-ignore" else 206)
            self.send_header("Content-Length", "5")
            if self.path != "/validated-noetag":
                self.send_header(
                    "ETag",
                    '"other"' if self.path == "/validated-changed" else '"version1"',
                )
            self.send_header(
                "Content-Range",
                "bytes 6-10/12" if self.path == "/validated-total" else "bytes 6-10/11",
            )
            self.end_headers()
            try:
                self.wfile.write(b"media")
            except (BrokenPipeError, ConnectionResetError):
                pass
            return
        if self.path.startswith("/range-"):
            if self.path == "/range-ignore":
                self.send_response(200)
                self.send_header("Content-Length", "11")
                self.end_headers()
                self.wfile.write(b"hello media")
                return
            assert self.headers.get("Range") == "bytes=6-10"
            self.send_response(206)
            if self.path != "/range-missing":
                self.send_header(
                    "Content-Range",
                    "bytes 5-9/11" if self.path == "/range-wrong" else "bytes 6-10/11",
                )
            if self.path == "/range-encoded":
                self.send_header("Content-Encoding", "gzip")
            body = b"med" if self.path == "/range-short" else b"media"
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            try:
                self.wfile.write(body)
            except (BrokenPipeError, ConnectionResetError):
                pass
            return
        if self.path == "/redirect":
            self.send_response(302)
            self.send_header("Location", "/")
            self.end_headers()
            self.wfile.write(b"not media")
            return
        if self.path == "/hls/template.mpd":
            body = (
                b"<MPD xmlns='urn:mpeg:dash:schema:mpd:2011'><Period><AdaptationSet>"
                b"<SegmentTemplate initialization='$RepresentationID$/init' media='$RepresentationID$/$Number%02d$'>"
                b"<SegmentTimeline><S t='0' d='1' r='1'/></SegmentTimeline></SegmentTemplate>"
                b"<Representation id='video'/></AdaptationSet></Period></MPD>"
            )
        elif self.path == "/hls/video/init":
            body = b"first-"
        elif self.path == "/hls/video/01":
            body = b"second-"
        elif self.path == "/hls/video/02":
            body = b"third"
        elif self.path in (
            "/api/v1/videos/12345678-1234-1234-1234-123456789abc",
            "/api/v1/videos/23456789ABCDEFGHJKLMNP",
        ):
            body = (
                b'{"uuid":"12345678-1234-1234-1234-123456789abc",'
                b'"name":"PeerTube \\u2603", "description":"A video",'
                b'"files":[{"fileUrl":"/movie.mp4"},{"fileUrl":"/movie.mp4"},'
                b'{"fileUrl":"file:///secret"}],'
                b'"streamingPlaylists":[{"type":1,"playlistUrl":"/hls/list"},'
                b'{"type":2,"playlistUrl":"/unknown"}]}'
            )
        elif self.path == "/api/v1/videos/aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa":
            self.send_error(404)
            return
        elif self.path == "/api/v1/videos/bbbbbbbb-bbbb-bbbb-bbbb-bbbbbbbbbbbb":
            body = b'{"uuid":"not-a-uuid","name":"Not PeerTube","files":[]}'
        elif self.path == "/w/bbbbbbbb-bbbb-bbbb-bbbb-bbbbbbbbbbbb":
            body = b"<html><title>Malformed API fallback</title><video src='/movie.mp4'></video></html>"
        elif self.path == "/w/gggggggg-gggg-gggg-gggg-gggggggggggg":
            body = b"<html><title>Non-PeerTube path</title><video src='/movie.mp4'></video></html>"
        elif self.path == "/w/aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa":
            body = b"<html><title>Fallback page</title><video src='/movie.mp4'></video></html>"
        elif self.path == "/page":
            body = (
                b"<!doctype html><html><head><title>Fallback</title>"
                b"<meta property='og:title' content='Sample &amp; more'>"
                b"<meta name='description' content='A description'>"
                b"<meta property='og:video' content='/hls/list.m3u8'>"
                b"</head><body><video src='/movie.mp4'><source src='/movie.mp4'>"
                b"<source src='file:///etc/passwd'></video></body></html>"
            )
        elif self.path == "/nomedia":
            body = b"<html><title>No media</title></html>"
        elif self.path == "/hls/master.m3u8":
            body = (
                b"#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=100\nlow.m3u8\n"
                b'#EXT-X-STREAM-INF:BANDWIDTH=900,AUDIO="external"\nother.m3u8\n'
                b'#EXT-X-STREAM-INF:BANDWIDTH=300,CODECS="avc1,mp4a"\nlist.m3u8\n'
            )
        elif self.path == "/hls/separate.m3u8":
            body = b'#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=900,AUDIO="external"\nother.m3u8\n'
        elif self.path == "/hls/manifest.mpd":
            body = (
                b"<MPD xmlns='urn:mpeg:dash:schema:mpd:2011'>"
                b"<Period><AdaptationSet><Representation id='video'>"
                b"<SegmentList><Initialization sourceURL='first'/>"
                b"<SegmentURL media='second'/><SegmentURL media='third'/>"
                b"</SegmentList></Representation></AdaptationSet></Period></MPD>"
            )
        elif self.path == "/hls/list.m3u8":
            body = (
                b"#EXTM3U\n#EXT-X-TARGETDURATION:2\n"
                b"#EXTINF:1,\nfirst\n#EXTINF:1,\nsecond\n"
                b"#EXTINF:1,\nthird\n#EXT-X-ENDLIST\n"
            )
        elif self.path == "/hls/live.m3u8":
            with live_lock:
                live_requests += 1
                refresh = live_requests > 1
            body = (
                b"#EXTM3U\n#EXT-X-TARGETDURATION:1\n#EXT-X-MEDIA-SEQUENCE:8\n"
                b"#EXTINF:1,\nlive-two\n#EXT-X-ENDLIST\n"
                if refresh
                else b"#EXTM3U\n#EXT-X-TARGETDURATION:1\n#EXT-X-MEDIA-SEQUENCE:7\n"
                b"#EXTINF:1,\nlive-one\n"
            )
        elif self.path == "/hls/live-one":
            body = b"first-"
        elif self.path == "/hls/live-two":
            body = b"second"
        elif self.path == "/hls/no-seq-live.m3u8":
            body = b"#EXTM3U\n#EXT-X-TARGETDURATION:1\n#EXTINF:1,\nlive-one\n"
        elif self.path == "/hls/gap.m3u8":
            with live_lock:
                gap_requests += 1
                refresh = gap_requests > 1
            body = (
                b"#EXTM3U\n#EXT-X-TARGETDURATION:1\n#EXT-X-MEDIA-SEQUENCE:3\n"
                b"#EXTINF:1,\nlive-two\n#EXT-X-ENDLIST\n"
                if refresh
                else b"#EXTM3U\n#EXT-X-TARGETDURATION:1\n#EXT-X-MEDIA-SEQUENCE:1\n"
                b"#EXTINF:1,\nlive-one\n"
            )
        elif self.path == "/hls/stale.m3u8":
            with live_lock:
                stale_requests += 1
                generation = stale_requests
            if generation == 1:
                body = (
                    b"#EXTM3U\n#EXT-X-TARGETDURATION:1\n"
                    b"#EXT-X-MEDIA-SEQUENCE:4294967295\n#EXTINF:1,\nlive-one\n"
                )
            elif generation == 2:
                body = (
                    b"#EXTM3U\n#EXT-X-TARGETDURATION:1\n"
                    b"#EXT-X-MEDIA-SEQUENCE:0\n#EXTINF:1,\nlive-two\n"
                )
            else:
                body = (
                    b"#EXTM3U\n#EXT-X-TARGETDURATION:1\n"
                    b"#EXT-X-MEDIA-SEQUENCE:4294967296\n"
                    b"#EXTINF:1,\nlive-two\n#EXT-X-ENDLIST\n"
                )
        elif self.path == "/hls/first":
            if not second_started.wait(3):
                self.send_error(500, "second request did not run concurrently")
                return
            body = b"first-"
        elif self.path == "/hls/second":
            second_started.set()
            body = b"second-"
        elif self.path == "/hls/third":
            body = b"third"
        elif self.path == "/hls/large":
            body = b"x" * 2048
        elif self.path == "/hls/wait":
            time.sleep(0.5)
            body = b"late"
        else:
            body = None
        if self.path in ("/missing", "/hls/missing"):
            self.send_error(404)
            return
        if self.path == "/slow":
            time.sleep(0.3)
        if self.path == "/blocked":
            time.sleep(10)
        if body is None:
            body = (
                (bytes(range(251)) * 9000) if self.path == "/large" else b"hello media"
            )
        try:
            self.send_response(200)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        except ConnectionError:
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
            timeout=15,
            env={
                **os.environ,
                "http_proxy": "http://127.0.0.1:1",
                "no_proxy": "",
                "GETMEDIA_TEST_ARGUMENT_1": f"http://127.0.0.1:{server.server_port}/",
                "GETMEDIA_TEST_ARGUMENT_2": f"http://localhost:{server.server_port}/",
            },
        )
    finally:
        server.shutdown()
        thread.join()
