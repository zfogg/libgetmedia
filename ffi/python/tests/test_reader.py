import io
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import threading
import wave

import pytest

from getmedia import Client, ItemKind, ReaderMode, StreamError


def test_reader_decodes_silent_audio():
    output = io.BytesIO()
    with wave.open(output, "wb") as audio:
        audio.setnchannels(1)
        audio.setsampwidth(2)
        audio.setframerate(8000)
        audio.writeframes(b"\0" * 1600)
    body = output.getvalue()

    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):
            self.send_response(200)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def log_message(self, *_args):
            pass

    with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            with Client(allow_private_network=True) as client:
                try:
                    reader = client.open_reader(
                        f"http://127.0.0.1:{server.server_port}/audio.wav",
                        video=ReaderMode.DISABLED,
                        audio=ReaderMode.DECODED,
                    )
                except StreamError as error:
                    if error.status == 7:
                        pytest.skip("FFmpeg reader is unavailable")
                    raise
                with reader:
                    items = list(reader)
                formats = [item for item in items if item.kind == ItemKind.FORMAT]
                frames = [item for item in items if item.kind == ItemKind.AUDIO_FRAME]
                assert len(formats) == 1
                assert formats[0].sample_rate == 8000
                assert formats[0].channels == 1
                assert sum(frame.samples for frame in frames) == 800
                assert all(frame.planes and frame.planes[0].data for frame in frames)
                assert all(not any(frame.planes[0].data) for frame in frames)
        finally:
            server.shutdown()
            thread.join()
