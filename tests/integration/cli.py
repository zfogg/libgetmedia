#!/usr/bin/env python3
"""Exercise media CLI behavior against a deterministic local server."""

import faulthandler
import http.server

from local_http import LocalHTTPServer
import json
import copy
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
from unittest import mock

faulthandler.dump_traceback_later(20, repeat=True)

cli = sys.argv[1]


def run(*args):
    return subprocess.run(
        [cli, *map(str, args)], capture_output=True, text=True, timeout=15
    )


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path.startswith("/api/v1/videos/"):
            body = json.dumps(
                {
                    "uuid": "12345678-1234-1234-1234-123456789abc",
                    "name": "PeerTube clip",
                    "files": [{"fileUrl": "/video.mp4"}],
                }
            ).encode()
        elif self.path == "/page":
            body = b'<html><head><title>Test clip</title><meta property="og:video" content="/video.mp4"></head></html>'
        elif self.path == "/escaped-page":
            body = b'<html><head><meta property="og:title" content="Quote &quot; and backslash \\"></head><body><video src="/video.mp4"></video></body></html>'
        elif self.path == "/extensionless-page":
            body = b'<html><head><meta property="og:video" content="/extensionless"></head></html>'
        elif self.path == "/extensionless":
            body = b"\x00\x00\x00\x18ftypisom" + bytes(80)
        elif self.path in ("/mp4.m3u8", "/ts.m3u8", "/unknown.m3u8"):
            segment = self.path.removesuffix(".m3u8")[1:]
            body = f"#EXTM3U\n#EXT-X-TARGETDURATION:1\n#EXTINF:1,\n/{segment}.segment\n#EXT-X-ENDLIST\n".encode()
        elif self.path == "/mp4.segment":
            body = b"\x00\x00\x00\x18ftypisom" + bytes(80)
        elif self.path == "/ts.segment":
            body = (b"\x47" + bytes(187)) * 3
        elif self.path == "/unknown.segment":
            body = b"unknown media container"
        else:
            body = b"hello media"
        self.send_response(200)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *_args):
        pass


assert "Usage:" in run("--help").stdout
assert run("--version").returncode == 0
assert "--json" in run("--help").stdout
assert "--json-schema" in run("--help").stdout
assert run("--dump-single-json", "https://example.com/a.mp4").returncode != 0
assert run("--dump-json-schema").returncode != 0
assert run("--oauth-client").returncode != 0
assert run("--oauth-forget").returncode != 0
assert (
    run(
        "--oauth-client",
        "missing.json",
        "-F",
        "https://youtube.com/watch?v=abcdefghijk",
    ).returncode
    != 0
)
assert run("--nth", "10").returncode != 0
assert run("-f", "", "https://example.com/a.mp4").returncode != 0
assert run("-j", "-g", "https://example.com/a.mp4").returncode != 0
assert run("-j", "-F", "https://example.com/a.mp4").returncode != 0
schema_result = run("--json-schema")
assert schema_result.returncode == 0, schema_result.stderr
assert run("-J").stdout == schema_result.stdout
schema = json.loads(schema_result.stdout)
assert schema["$schema"] == "https://json-schema.org/draft/2020-12/schema"
assert schema_result.stdout == json.dumps(schema, indent=2, ensure_ascii=False) + "\n"


def conforms(value, spec):
    if "$ref" in spec:
        return conforms(value, schema["$defs"][spec["$ref"].split("/")[-1]])
    if "enum" in spec and value not in spec["enum"]:
        return False
    kind = spec.get("type")
    if kind == "object":
        if not isinstance(value, dict):
            return False
        properties = spec.get("properties", {})
        return (
            all(key in value for key in spec.get("required", []))
            and (
                spec.get("additionalProperties", True)
                or all(key in properties for key in value)
            )
            and all(
                key not in properties or conforms(item, properties[key])
                for key, item in value.items()
            )
        )
    if kind == "array":
        return (
            isinstance(value, list)
            and len(value) >= spec.get("minItems", 0)
            and len(value) <= spec.get("maxItems", len(value))
            and all(conforms(item, spec["items"]) for item in value)
        )
    if kind == "string":
        return isinstance(value, str) and len(value) >= spec.get("minLength", 0)
    if kind == "integer":
        return (
            isinstance(value, int)
            and not isinstance(value, bool)
            and value >= spec.get("minimum", value)
            and value <= spec.get("maximum", value)
        )
    return True


assert conforms(
    {"url": "https://www.youtube.com/watch?v=abcdefghijk", "title": "Private"}, schema
)

with mock.patch("socket.getfqdn", side_effect=AssertionError("reverse DNS lookup")):
    server = LocalHTTPServer(("127.0.0.1", 0), Handler)

with server:
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    try:
        base = f"http://127.0.0.1:{server.server_port}"
        page = base + "/page"
        assert run("-j", page).returncode != 0
        result = run("--allow-private-network", "--json", page)
        assert result.returncode == 0, result.stderr
        assert run("--allow-private-network", "-j", page).stdout == result.stdout
        data = json.loads(result.stdout)
        assert result.stdout == json.dumps(data, indent=2, ensure_ascii=False) + "\n"
        assert conforms(data, schema)
        assert data["formats"][0]["kind"] == "unknown"
        assert data["formats"][0]["protocol"] == "direct"
        assert "mime_type" not in data["formats"][0]
        bad = copy.deepcopy(data)
        bad["formats"][0]["kind"] = "unsupported"
        assert not conforms(bad, schema)
        bad = copy.deepcopy(data)
        bad["formats"][0]["width"] = 0
        assert not conforms(bad, schema)
        escaped = run("--allow-private-network", "-j", base + "/escaped-page")
        assert escaped.returncode == 0, escaped.stderr
        escaped_data = json.loads(escaped.stdout)
        assert escaped_data["title"] == 'Quote " and backslash \\'
        assert conforms(escaped_data, schema)
        multiple = run("--allow-private-network", "-j", page, base + "/escaped-page")
        assert multiple.returncode == 0, multiple.stderr
        objects = []
        remaining = multiple.stdout
        while remaining.strip():
            remaining = remaining.lstrip()
            item, end = json.JSONDecoder().raw_decode(remaining)
            objects.append(item)
            remaining = remaining[end:]
        assert len(objects) == 2 and all(conforms(item, schema) for item in objects)
        assert (
            data["title"] == "Test clip"
            and data["formats"][0]["url"] == base + "/video.mp4"
        )
        assert "direct" in run("--allow-private-network", "-F", page).stdout
        assert (
            run("--allow-private-network", "-g", "-f", "1", page).stdout.strip()
            == base + "/video.mp4"
        )
        assert run("--allow-private-network", "-f", "2", page).returncode != 0
        peer = base + "/videos/watch/12345678-1234-1234-1234-123456789abc"
        result = run("--allow-private-network", "-j", peer)
        assert result.returncode == 0, result.stderr
        assert json.loads(result.stdout)["title"] == "PeerTube clip"
        with tempfile.TemporaryDirectory() as tmp:
            for name, ext in (("mp4", "mp4"), ("ts", "ts"), ("unknown", "bin")):
                template = Path(tmp) / f"{name}.%(ext)s"
                result = run(
                    "--allow-private-network", "-o", template, base + f"/{name}.m3u8"
                )
                assert result.returncode == 0, result.stderr
                assert (Path(tmp) / f"{name}.{ext}").exists(), result.stderr
                assert (
                    run(
                        "--allow-private-network",
                        "-o",
                        template,
                        base + f"/{name}.m3u8",
                    ).returncode
                    != 0
                )
                assert not list(Path(tmp).glob("*.getmedia-*"))
            assert (
                run(
                    "--allow-private-network",
                    "--force-overwrites",
                    "-o",
                    Path(tmp) / "mp4.%(ext)s",
                    base + "/mp4.m3u8",
                ).returncode
                == 0
            )
            explicit = Path(tmp) / "custom-name.media"
            assert (
                run(
                    "--allow-private-network", "-o", explicit, base + "/mp4.m3u8"
                ).returncode
                == 0
            )
            assert explicit.exists()
            direct_template = Path(tmp) / "direct.%(ext)s"
            assert (
                run(
                    "--allow-private-network",
                    "-o",
                    direct_template,
                    base + "/extensionless-page",
                ).returncode
                == 0
            )
            assert (Path(tmp) / "direct.mp4").exists()
            path = Path(tmp) / "clip.mp4"
            result = run("--allow-private-network", "-o", path, page)
            assert result.returncode == 0, result.stderr
            assert path.read_bytes() == b"hello media"
            assert run("--allow-private-network", "-o", path, page).returncode != 0
            assert (
                run(
                    "--allow-private-network", "--force-overwrites", "-o", path, page
                ).returncode
                == 0
            )
    finally:
        server.shutdown()
        thread.join()
