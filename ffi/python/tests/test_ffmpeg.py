import json
import shutil
import subprocess

import pytest

from getmedia import StreamError, _load_library, convert_audio_to_wav, merge_files


def test_merge_files_and_callback_cancellation(tmp_path):
    ffmpeg, ffprobe = shutil.which("ffmpeg"), shutil.which("ffprobe")
    if (
        not ffmpeg
        or not ffprobe
        or not hasattr(_load_library(), "getmedia_merge_files")
    ):
        pytest.skip("FFmpeg support or fixture tools unavailable")
    video, audio, output = (
        tmp_path / name for name in ("video.mp4", "audio.m4a", "out.mp4")
    )

    def make(source, codec, path):
        subprocess.run(
            [
                ffmpeg,
                "-nostdin",
                "-hide_banner",
                "-loglevel",
                "error",
                "-f",
                "lavfi",
                "-i",
                source,
                "-t",
                "1",
                "-c",
                codec,
                str(path),
            ],
            check=True,
            timeout=20,
        )

    make("testsrc=size=32x32:rate=5", "mpeg4", video)
    make("sine=frequency=440:sample_rate=8000", "aac", audio)
    output.write_bytes(b"keep")
    with pytest.raises(StreamError):
        merge_files(video, audio, output, "mp4", progress=lambda _: False)
    assert output.read_bytes() == b"keep"
    merge_files(video, audio, output, "mp4")
    result = subprocess.run(
        [
            ffprobe,
            "-v",
            "error",
            "-show_entries",
            "stream=codec_type",
            "-of",
            "json",
            str(output),
        ],
        check=True,
        capture_output=True,
        text=True,
        timeout=10,
    )
    assert sorted(
        stream["codec_type"] for stream in json.loads(result.stdout)["streams"]
    ) == ["audio", "video"]
    converted = tmp_path / "converted.wav"
    convert_audio_to_wav(audio, converted)
    result = subprocess.run(
        [
            ffprobe,
            "-v",
            "error",
            "-show_entries",
            "stream=codec_name",
            "-of",
            "json",
            str(converted),
        ],
        check=True,
        capture_output=True,
        text=True,
        timeout=10,
    )
    assert json.loads(result.stdout)["streams"][0]["codec_name"] == "pcm_s16le"
