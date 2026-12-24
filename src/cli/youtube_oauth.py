#!/usr/bin/env python3
"""Read YouTube video metadata using the user's own Google OAuth client.

This optional command uses only Python's standard library. It does not provide
media download URLs or save tokens.
"""

import argparse
import base64
import hashlib
import http.server
import json
import secrets
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
import webbrowser
from pathlib import Path

AUTH_URL = "https://accounts.google.com/o/oauth2/v2/auth"
TOKEN_URL = "https://oauth2.googleapis.com/token"
VIDEOS_URL = "https://www.googleapis.com/youtube/v3/videos"
SCOPE = "https://www.googleapis.com/auth/youtube.readonly"


def load_client(path):
    raw = Path(path).read_text(encoding="utf-8-sig")
    try:
        data = json.loads(raw)
    except json.JSONDecodeError:
        # Also accept a local notes file containing the downloaded JSON on a
        # single line, without printing any of the surrounding credentials.
        line = next(
            (x[5:].strip() for x in raw.splitlines() if x.lower().startswith("json:")),
            "",
        )
        data = json.loads(line)
    kind = "installed" if "installed" in data else "web" if "web" in data else None
    if kind is None or not isinstance(data[kind], dict):
        raise ValueError("expected a Google desktop or web OAuth client JSON")
    client = data[kind]
    if not isinstance(client.get("client_id"), str) or not client["client_id"]:
        raise ValueError("OAuth client_id is missing")
    if not isinstance(client.get("client_secret", ""), str):
        raise ValueError("invalid OAuth client_secret")
    return kind, client


def video_id(url):
    p = urllib.parse.urlsplit(url)
    if p.scheme != "https" or p.username or p.password or p.port not in (None, 443):
        raise ValueError("expected an HTTPS YouTube URL")
    host = (p.hostname or "").lower()
    if host == "youtu.be":
        value = p.path.strip("/")
    elif host in ("youtube.com", "www.youtube.com", "m.youtube.com"):
        if p.path == "/watch":
            values = urllib.parse.parse_qs(p.query).get("v", [])
            value = values[0] if len(values) == 1 else ""
        elif p.path.startswith(("/shorts/", "/embed/")):
            value = p.path.split("/")[2]
        else:
            value = ""
    else:
        value = ""
    if len(value) != 11 or any(
        c not in "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-"
        for c in value
    ):
        raise ValueError("invalid YouTube video URL")
    return value


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        return None


def request_json(url, *, data=None, token=None):
    headers = {"Accept": "application/json"}
    if data is not None:
        data = urllib.parse.urlencode(data).encode("ascii")
        headers["Content-Type"] = "application/x-www-form-urlencoded"
    if token:
        headers["Authorization"] = "Bearer " + token
    req = urllib.request.Request(url, data=data, headers=headers)
    with urllib.request.build_opener(NoRedirect()).open(req, timeout=30) as response:
        content = response.read(1024 * 1024 + 1)
        if len(content) > 1024 * 1024:
            raise ValueError("Google API response exceeded one MiB")
        return json.loads(content)


def authenticate(kind, client):
    state = secrets.token_urlsafe(32)
    verifier = secrets.token_urlsafe(64)
    challenge = (
        base64.urlsafe_b64encode(hashlib.sha256(verifier.encode("ascii")).digest())
        .rstrip(b"=")
        .decode("ascii")
    )
    callback = {"state": state, "code": None, "error": None}
    if kind == "web":
        uri = next(
            (
                u
                for u in client.get("redirect_uris", [])
                if urllib.parse.urlsplit(u).scheme == "http"
                and urllib.parse.urlsplit(u).hostname == "localhost"
                and urllib.parse.urlsplit(u).port
            ),
            None,
        )
        if not uri:
            raise ValueError(
                "web client needs a registered http://localhost:PORT redirect URI"
            )
        parsed = urllib.parse.urlsplit(uri)
        if parsed.query or parsed.fragment or parsed.username or parsed.password:
            raise ValueError("invalid localhost redirect URI")
        port, path = parsed.port, parsed.path or "/"
    else:
        uri, port, path = None, 0, "/"

    class Handler(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            p = urllib.parse.urlsplit(self.path)
            q = urllib.parse.parse_qs(p.query)
            if p.path != path or q.get("state") != [state]:
                self.send_error(400)
                return
            callback["code"] = q.get("code", [None])[0]
            callback["error"] = q.get("error", [None])[0]
            content = b"Authorization received. You may close this tab."
            self.send_response(200)
            self.send_header("Content-Type", "text/plain; charset=utf-8")
            self.send_header("Content-Length", str(len(content)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(content)

        def log_message(self, *_args):
            pass

    with http.server.HTTPServer(("127.0.0.1", port), Handler) as server:
        server.timeout = 1
        if uri is None:
            uri = f"http://127.0.0.1:{server.server_port}/"
        params = {
            "client_id": client["client_id"],
            "redirect_uri": uri,
            "response_type": "code",
            "scope": SCOPE,
            "state": state,
            "code_challenge": challenge,
            "code_challenge_method": "S256",
        }
        url = AUTH_URL + "?" + urllib.parse.urlencode(params)
        print(
            "Open this URL to authorize read-only YouTube access:", url, file=sys.stderr
        )
        webbrowser.open(url)
        deadline = time.monotonic() + 180
        while (
            not callback["code"]
            and not callback["error"]
            and time.monotonic() < deadline
        ):
            server.handle_request()
        if callback["error"]:
            raise ValueError("Google authorization was declined or failed")
        if not callback["code"]:
            raise ValueError("Google authorization timed out")
    form = {
        "code": callback["code"],
        "client_id": client["client_id"],
        "redirect_uri": uri,
        "grant_type": "authorization_code",
        "code_verifier": verifier,
    }
    if client.get("client_secret"):
        form["client_secret"] = client["client_secret"]
    result = request_json(TOKEN_URL, data=form)
    token = result.get("access_token")
    if not isinstance(token, str) or not token:
        raise ValueError("Google did not return an access token")
    return token


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--oauth-client", required=True, help="path to your Google OAuth client JSON"
    )
    parser.add_argument("url", help="YouTube video URL")
    args = parser.parse_args()
    try:
        identifier = video_id(args.url)
        kind, client = load_client(args.oauth_client)
        token = authenticate(kind, client)
        query = urllib.parse.urlencode(
            {"part": "snippet,contentDetails,status", "id": identifier}
        )
        result = request_json(VIDEOS_URL + "?" + query, token=token)
        items = result.get("items", [])
        if not items:
            raise ValueError("video is inaccessible to this Google API account")
        print(json.dumps(items[0], ensure_ascii=False, indent=2))
    except (OSError, ValueError, json.JSONDecodeError, urllib.error.URLError) as error:
        print(f"ERROR: {type(error).__name__}: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
