"""Optional local FFmpeg file operations."""

from __future__ import annotations

import ctypes
import os
from collections.abc import Callable

from .stream import _check, _Progress, _stream_library


def _run(
    input_path: str | os.PathLike[str],
    audio_path: str | os.PathLike[str] | None,
    output_path: str | os.PathLike[str],
    container: str | None,
    progress: Callable[[int], bool] | None,
) -> None:
    def encode_path(value: str | os.PathLike[str]) -> bytes:
        value = os.fspath(value)
        if not isinstance(value, str) or not value or "\0" in value:
            raise ValueError("path must be a nonempty string without NUL")
        return value.encode("utf-8")

    source, output = encode_path(input_path), encode_path(output_path)
    audio = encode_path(audio_path) if audio_path is not None else None
    if container is not None and (
        not isinstance(container, str) or not container or "\0" in container
    ):
        raise ValueError("container must be a nonempty string without NUL")
    if progress is not None and not callable(progress):
        raise TypeError("progress must be callable")
    lib = _stream_library()
    try:
        fn = (
            lib.getmedia_convert_audio_to_wav
            if container is None
            else lib.getmedia_merge_files
            if audio is not None
            else lib.getmedia_remux_file
        )
    except AttributeError as error:
        raise RuntimeError("native library lacks FFmpeg support") from error
    strings = [ctypes.c_char_p] * (
        2 if container is None else 4 if audio is not None else 3
    )
    fn.argtypes = [*strings, _Progress, ctypes.c_void_p]
    fn.restype = ctypes.c_int
    raised: list[BaseException] = []

    def invoke(count: int, _user: int) -> int:
        try:
            return int(bool(progress(count))) if progress is not None else 1
        except BaseException as error:
            raised.append(error)
            return 0

    callback = _Progress(invoke) if progress is not None else _Progress()
    if container is None:
        arguments = [source, output]
    elif audio is not None:
        arguments = [source, audio, output, container.encode("utf-8")]
    else:
        arguments = [source, output, container.encode("utf-8")]
    status = fn(*arguments, callback, None)
    if raised:
        raise raised[0]
    _check(status)


def remux_file(
    input_path: str | os.PathLike[str],
    output_path: str | os.PathLike[str],
    container: str,
    *,
    progress: Callable[[int], bool] | None = None,
) -> None:
    """Copy local streams to a container, replacing output only on success."""
    _run(input_path, None, output_path, container, progress)


def merge_files(
    video: str | os.PathLike[str],
    audio: str | os.PathLike[str],
    output: str | os.PathLike[str],
    container: str,
    *,
    progress: Callable[[int], bool] | None = None,
) -> None:
    """Merge local video and audio tracks, replacing output only on success."""
    _run(video, audio, output, container, progress)


def convert_audio_to_wav(
    input_path: str | os.PathLike[str],
    output_path: str | os.PathLike[str],
    *,
    progress: Callable[[int], bool] | None = None,
) -> None:
    """Decode a local audio track to 16-bit PCM WAV atomically."""
    _run(input_path, None, output_path, None, progress)
