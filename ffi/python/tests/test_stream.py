import asyncio
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import threading
import time

import pytest

from getmedia import Client, FormatTransport, StreamError, _load_library


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path == "/checkpoint":
            body = b"complete"
            start, end = (int(v) for v in self.headers["Range"][6:].split("-"))
            data = body[start : end + 1]
            self.send_response(206)
            self.send_header("Content-Range", f"bytes {start}-{end}/{len(body)}")
            self.send_header("ETag", '"v1"')
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            try:
                self.wfile.write(data)
            except (BrokenPipeError, ConnectionResetError):
                pass
            return
        if self.path == "/probe":
            assert self.headers.get("Range") == "bytes=0-0"
            self.send_response(206)
            self.send_header("Content-Range", "bytes 0-0/8")
            self.send_header("ETag", '"\x80"')
            self.send_header("Content-Length", "1")
            self.end_headers()
            self.wfile.write(b"c")
            return
        if self.path == "/resume-opaque":
            assert self.headers.get("If-Range") == '"\x80"'
            self.send_response(206)
            self.send_header("Content-Range", "bytes 3-7/8")
            self.send_header("ETag", '"\x80"')
            self.send_header("Content-Length", "5")
            self.end_headers()
            self.wfile.write(b"plete")
            return
        if self.path in ("/resume", "/resume-changed"):
            assert self.headers.get("Range") == "bytes=3-7"
            assert self.headers.get("If-Range") == '"v1"'
            self.send_response(206)
            self.send_header("Content-Range", "bytes 3-7/8")
            self.send_header(
                "ETag", '"other"' if self.path.endswith("changed") else '"v1"'
            )
            self.send_header("Content-Length", "5")
            self.end_headers()
            try:
                self.wfile.write(b"plete")
            except (BrokenPipeError, ConnectionResetError):
                pass
            return
        if self.path == "/page":
            body = (
                b"<!doctype html><html><head><title>Fallback</title>"
                b"<meta property='og:title' content='Sample &amp; more'>"
                b"<meta property='og:video' content='/playlist'>"
                b"</head><body><video src='/movie.mp4'></video></body></html>"
            )
        elif self.path == "/master":
            body = (
                b"#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=1\nmissing\n"
                b"#EXT-X-STREAM-INF:BANDWIDTH=10\nplaylist\n"
            )
        elif self.path == "/manifest.mpd":
            body = (
                b"<MPD xmlns='urn:mpeg:dash:schema:mpd:2011'><Period>"
                b"<AdaptationSet><Representation id='video'><SegmentList>"
                b"<Initialization sourceURL='one'/><SegmentURL media='two'/>"
                b"</SegmentList></Representation></AdaptationSet></Period></MPD>"
            )
        elif self.path == "/playlist":
            body = b"#EXTM3U\n#EXT-X-TARGETDURATION:2\n#EXTINF:1,\none\n#EXTINF:1,\ntwo\n#EXT-X-ENDLIST\n"
        elif self.path == "/one":
            body = b"first-"
        elif self.path == "/two":
            body = b"second"
        else:
            body = bytes(range(251)) * 1000
        if self.path == "/slow":
            time.sleep(0.5)
        if self.path == "/missing":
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


@pytest.fixture
def server():
    if not hasattr(_load_library(), "getmedia_stream_open_url"):
        pytest.skip("native library was built without experimental HTTP support")
    with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as http:
        thread = threading.Thread(target=http.serve_forever, daemon=True)
        thread.start()
        try:
            yield f"http://127.0.0.1:{http.server_port}"
        finally:
            http.shutdown()
            thread.join()


def test_managed_checkpoint_survives_cancellation(server, tmp_path):
    path = tmp_path / "media"
    path.write_bytes(b"old")
    with Client(allow_private_network=True) as client:
        with pytest.raises(StreamError):
            client.download_checkpoint_file(
                server + "/checkpoint", path, progress=lambda _: False
            )
        assert path.read_bytes() == b"old"
        client.download_checkpoint_file(server + "/checkpoint", path)
        with client.open_seekable_stream(server + "/checkpoint") as stream:
            assert stream.read(3) == b"com"
            assert stream.seek(-3, 2) == 5
            assert stream.tell() == 5 and stream.read(3) == b"ete"
            assert stream.read(1) == b""
            with pytest.raises(ValueError):
                stream.seek(9)
    assert path.read_bytes() == b"complete"
    assert [p.name for p in tmp_path.iterdir()] == ["media"]


def test_resume_checks_etag_and_preserves_partial(server, tmp_path):
    path = tmp_path / "media"
    path.write_bytes(b"com")
    with Client(allow_private_network=True) as client:
        metadata = client.probe_download(server + "/probe")
        assert metadata.total_bytes == 8 and metadata.strong_etag == b'"\x80"'
        client.resume_file(
            server + "/resume-opaque",
            path,
            path,
            total_bytes=metadata.total_bytes,
            strong_etag=metadata.strong_etag,
        )
        assert path.read_bytes() == b"complete"
        path.write_bytes(b"com")
        with pytest.raises(StreamError):
            client.resume_file(
                server + "/resume-changed",
                path,
                path,
                total_bytes=8,
                strong_etag='"v1"',
            )
        assert path.read_bytes() == b"com"
        progress = []
        client.resume_file(
            server + "/resume",
            path,
            path,
            total_bytes=8,
            strong_etag='"v1"',
            progress=lambda n: progress.append(n) or True,
        )
        assert path.read_bytes() == b"complete" and progress[-1] == 8
        path.write_bytes(b"com")
        with pytest.raises(StreamError):
            client.resume_file(
                server + "/resume",
                path,
                path,
                total_bytes=8,
                strong_etag='"v1"',
                progress=lambda _n: False,
            )
        assert path.read_bytes() == b"com"
        with pytest.raises(ValueError):
            client.resume_file(
                server + "/resume", path, path, total_bytes=-1, strong_etag='"v1"'
            )
    assert [p.name for p in tmp_path.iterdir()] == ["media"]


def test_stream_lifecycle_and_network_policy(server):
    with Client() as client:
        with client.open_stream(server) as stream:
            with pytest.raises(StreamError) as error:
                stream.read()
            assert error.value.status == 5
    with Client(allow_private_network=True) as client:
        media = client.extract(server + "/page")
        assert media.title == "Sample & more" and media.description is None
        assert [f.url for f in media.formats] == [
            server + "/playlist",
            server + "/movie.mp4",
        ]
        assert all(f.transport == FormatTransport.DIRECT for f in media.formats)
        direct = client.extract(server + "/video.m3u8?token=x")
        assert (
            direct.title is None and direct.formats[0].transport == FormatTransport.HLS
        )
        with client.open_stream(server, buffer_size=16384) as stream:
            chunks = []
            while chunk := stream.read(777):
                chunks.append(chunk)
            assert b"".join(chunks) == bytes(range(251)) * 1000
        with client.open_stream(server + "/missing") as stream:
            with pytest.raises(StreamError) as error:
                stream.read()
            assert error.value.status == 5
        with client.open_hls_stream(server + "/playlist", parallelism=2) as stream:
            chunks = []
            while chunk := stream.read(3):
                chunks.append(chunk)
            assert b"".join(chunks) == b"first-second"
        with client.open_hls_stream(server + "/master", parallelism=2) as stream:
            chunks = []
            while chunk := stream.read(3):
                chunks.append(chunk)
            assert b"".join(chunks) == b"first-second"
        with client.open_dash_stream(
            server + "/manifest.mpd", representation_id="video"
        ) as stream:
            chunks = []
            while chunk := stream.read(3):
                chunks.append(chunk)
            assert b"".join(chunks) == b"first-second"
        stream = client.open_stream(server + "/slow")
        client.close()
        with pytest.raises(StreamError) as error:
            stream.read()
        assert error.value.status == 3
        stream.close()
    with pytest.raises(ValueError, match="closed"):
        client.open_stream(server)
    assert media.title == "Sample & more"


def test_async_iteration_and_cancel(server):
    async def run():
        async with Client(allow_private_network=True) as client:
            async with client.open_stream(server, buffer_size=16384) as stream:
                chunks = [chunk async for chunk in stream]
                assert b"".join(chunks) == bytes(range(251)) * 1000
            stream = client.open_stream(server + "/slow")
            task = asyncio.create_task(stream.aread())
            await asyncio.sleep(0.05)
            task.cancel()
            with pytest.raises(asyncio.CancelledError):
                await task
            with pytest.raises(ValueError, match="closed"):
                stream.read()
            stream.close()

    asyncio.run(run())


def test_download_atomic_progress_and_callback_errors(server, tmp_path):
    path = tmp_path / "media.bin"
    counts = []
    with Client(allow_private_network=True) as client:
        client.download(
            server + "/raw", path, progress=lambda n: counts.append(n) or True
        )
        assert path.read_bytes() == bytes(range(251)) * 1000
        assert counts and counts[-1] == path.stat().st_size
        path.write_bytes(b"keep")
        with pytest.raises(StreamError) as error:
            client.download(server + "/raw", path, progress=lambda _n: False)
        assert error.value.status == 3 and path.read_bytes() == b"keep"

        def fail(_n):
            raise RuntimeError("progress failed")

        with pytest.raises(RuntimeError, match="progress failed"):
            client.download(server + "/raw", path, progress=fail)
        assert path.read_bytes() == b"keep"
        client.download(server + "/playlist", path, transport=FormatTransport.HLS)
        assert path.read_bytes() == b"first-second"
        client.download(
            server + "/manifest.mpd",
            path,
            transport=FormatTransport.DASH,
            representation_id="video",
        )
        assert path.read_bytes() == b"first-second"
    assert sorted(p.name for p in tmp_path.iterdir()) == ["media.bin"]
