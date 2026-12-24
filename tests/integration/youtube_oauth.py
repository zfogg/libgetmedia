#!/usr/bin/env python3
"""Exercise the local OAuth flow without real credentials or network access."""

import importlib.util
import base64
import hashlib
import json
from pathlib import Path
import tempfile
import threading
import urllib.parse
import urllib.request
from unittest import mock

root = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location(
    "youtube_oauth", root / "src" / "cli" / "youtube_oauth.py"
)
oauth = importlib.util.module_from_spec(spec)
spec.loader.exec_module(oauth)

with tempfile.TemporaryDirectory() as directory:
    path = Path(directory) / "client.json"
    path.write_text(
        json.dumps(
            {"installed": {"client_id": "test-client", "client_secret": "test-secret"}}
        )
    )
    kind, client = oauth.load_client(path)
    assert kind == "installed" and client["client_id"] == "test-client"
    assert (
        oauth.video_id("https://www.youtube.com/watch?v=abcDEF123_-") == "abcDEF123_-"
    )
    for invalid in (
        "https://youtube.com.evil.example/watch?v=abcDEF123_-",
        "http://youtube.com/watch?v=abcDEF123_-",
        "https://youtu.be/too-short",
    ):
        try:
            oauth.video_id(invalid)
        except ValueError:
            pass
        else:
            raise AssertionError("invalid video URL was accepted")

    def open_browser(url):
        query = urllib.parse.parse_qs(urllib.parse.urlsplit(url).query)
        assert query["scope"] == [oauth.SCOPE]
        assert query["code_challenge_method"] == ["S256"]
        redirect = query["redirect_uri"][0]
        state = query["state"][0]
        client["expected_challenge"] = query["code_challenge"][0]

        def respond():
            try:
                urllib.request.urlopen(
                    redirect
                    + "?"
                    + urllib.parse.urlencode({"state": "incorrect", "code": "bad"}),
                    timeout=5,
                )
                raise AssertionError("incorrect OAuth state was accepted")
            except urllib.error.HTTPError as error:
                assert error.code == 400
            with urllib.request.urlopen(
                redirect
                + "?"
                + urllib.parse.urlencode({"state": state, "code": "test-code"}),
                timeout=5,
            ) as response:
                assert response.status == 200

        thread = threading.Thread(target=respond)
        thread.start()
        return True

    def exchange(url, *, data=None, token=None):
        assert url == oauth.TOKEN_URL and token is None
        assert data["code"] == "test-code" and data["client_id"] == "test-client"
        assert len(data["code_verifier"]) >= 43
        digest = hashlib.sha256(data["code_verifier"].encode("ascii")).digest()
        assert (
            base64.urlsafe_b64encode(digest).rstrip(b"=").decode("ascii")
            == client["expected_challenge"]
        )
        return {"access_token": "test-token"}

    with (
        mock.patch.object(oauth.webbrowser, "open", side_effect=open_browser),
        mock.patch.object(oauth, "request_json", side_effect=exchange),
    ):
        assert oauth.authenticate(kind, client) == "test-token"
