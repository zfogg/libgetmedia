#!/usr/bin/env python3
"""Generate a tiny fixture and verify native remuxing with ffprobe."""

import json
from pathlib import Path
import os
import subprocess
import sys
import tempfile


with tempfile.TemporaryDirectory(prefix="getmedia-remux-") as directory:
    root = Path(directory)
    source = root / "input.mp4"
    output = root / "output.mp4"
    blocked = root / "playlist.m3u8"
    video = root / "video.mp4"
    audio = root / "audio.m4a"
    converted = root / "converted.wav"
    blocked.write_text("#EXTM3U\n#EXTINF:1,\nfile:///etc/passwd\n#EXT-X-ENDLIST\n")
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
            str(source),
        ],
        check=True,
        timeout=20,
    )
    for stream, target in (("0:v:0", video), ("0:a:0", audio)):
        subprocess.run(
            [
                sys.argv[2],
                "-nostdin",
                "-hide_banner",
                "-loglevel",
                "error",
                "-i",
                str(source),
                "-map",
                stream,
                "-c",
                "copy",
                str(target),
            ],
            check=True,
            timeout=20,
        )
    subprocess.run(
        [sys.argv[1]],
        env={
            **os.environ,
            "GETMEDIA_TEST_ARGUMENT_1": str(source),
            "GETMEDIA_TEST_ARGUMENT_2": str(output),
            "GETMEDIA_TEST_ARGUMENT_3": str(blocked),
            "GETMEDIA_TEST_ARGUMENT_4": str(video),
            "GETMEDIA_TEST_ARGUMENT_5": str(audio),
            "GETMEDIA_TEST_ARGUMENT_6": str(converted),
        },
        check=True,
        timeout=20,
    )

    def codecs(path):
        result = subprocess.run(
            [
                sys.argv[3],
                "-v",
                "error",
                "-show_entries",
                "stream=codec_name,codec_type",
                "-of",
                "json",
                str(path),
            ],
            check=True,
            capture_output=True,
            text=True,
            timeout=10,
        )
        return sorted(
            (s["codec_type"], s["codec_name"])
            for s in json.loads(result.stdout)["streams"]
        )

    assert codecs(source) == codecs(output) == [("audio", "aac"), ("video", "mpeg4")]
    assert codecs(converted) == [("audio", "pcm_s16le")]
    subprocess.run(
        [
            sys.argv[2],
            "-nostdin",
            "-hide_banner",
            "-loglevel",
            "error",
            "-i",
            str(output),
            "-f",
            "null",
            "-",
        ],
        check=True,
        timeout=20,
    )
    assert sorted(path.name for path in root.iterdir()) == [
        "audio.m4a",
        "converted.wav",
        "input.mp4",
        "output.mp4",
        "playlist.m3u8",
        "video.mp4",
    ]
