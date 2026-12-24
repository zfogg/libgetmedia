"""Experimental direct HTTP streaming over the libgetmedia C ABI."""

from __future__ import annotations

import asyncio
import ctypes
from dataclasses import dataclass
from enum import IntEnum
import os
import threading
from typing import TYPE_CHECKING, Callable, Self

from . import NativeError, _load_library

if TYPE_CHECKING:
    from .reader import Reader


class StreamError(NativeError):
    """The native stream failed; ``status`` is the stable numeric status."""

    def __init__(self, status: int) -> None:
        self.status = status
        super().__init__(f"Native stream failed (status {status})")


class FormatTransport(IntEnum):
    DIRECT = 0
    HLS = 1
    DASH = 2


@dataclass(frozen=True)
class Format:
    url: str
    transport: int


@dataclass(frozen=True)
class Media:
    """Detached metadata snapshot; unavailable text fields are None."""

    source_url: str
    title: str | None
    description: str | None
    formats: tuple[Format, ...]


@dataclass(frozen=True)
class DownloadMetadata:
    """Strong ETag bytes and size to retain with the associated partial file."""

    total_bytes: int
    strong_etag: bytes


class _Options(ctypes.Structure):
    _fields_ = [
        ("struct_size", ctypes.c_uint32),
        ("allow_private_network", ctypes.c_uint32),
    ]


_Progress = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_uint64, ctypes.c_void_p)


class _DownloadOptions(ctypes.Structure):
    _fields_ = [
        ("struct_size", ctypes.c_uint32),
        ("transport", ctypes.c_uint32),
        ("timeout_ms", ctypes.c_uint32),
        ("parallelism", ctypes.c_uint32),
        ("max_segment_bytes", ctypes.c_size_t),
        ("representation_id", ctypes.c_char_p),
        ("progress", _Progress),
        ("userdata", ctypes.c_void_p),
    ]


class _DownloadMetadata(ctypes.Structure):
    _fields_ = [
        ("struct_size", ctypes.c_uint32),
        ("total_bytes", ctypes.c_uint64),
        ("strong_etag", ctypes.c_char * 1025),
    ]


def _stream_library() -> ctypes.CDLL:
    lib = _load_library()
    handle = ctypes.c_void_p
    try:
        lib.getmedia_context_options_init.argtypes = [ctypes.POINTER(_Options)]
        lib.getmedia_context_options_init.restype = None
        lib.getmedia_context_create.argtypes = [
            ctypes.POINTER(_Options),
            ctypes.POINTER(handle),
        ]
        lib.getmedia_context_create.restype = ctypes.c_int
        lib.getmedia_context_close.argtypes = [handle]
        lib.getmedia_context_close.restype = None
        lib.getmedia_stream_open_url.argtypes = [
            handle,
            ctypes.c_char_p,
            ctypes.c_uint32,
            ctypes.c_size_t,
            ctypes.POINTER(handle),
        ]
        lib.getmedia_stream_open_url.restype = ctypes.c_int
        lib.getmedia_stream_read.argtypes = [
            handle,
            handle,
            ctypes.c_size_t,
            ctypes.POINTER(ctypes.c_size_t),
        ]
        lib.getmedia_stream_read.restype = ctypes.c_int
        lib.getmedia_seekable_stream_open_url.argtypes = [
            handle,
            ctypes.c_char_p,
            ctypes.c_uint32,
            ctypes.c_size_t,
            ctypes.POINTER(handle),
        ]
        lib.getmedia_seekable_stream_open_url.restype = ctypes.c_int
        lib.getmedia_seekable_stream_size.argtypes = [handle]
        lib.getmedia_seekable_stream_size.restype = ctypes.c_uint64
        lib.getmedia_seekable_stream_seek.argtypes = [handle, ctypes.c_uint64]
        lib.getmedia_seekable_stream_seek.restype = ctypes.c_int
        lib.getmedia_seekable_stream_read.argtypes = lib.getmedia_stream_read.argtypes
        lib.getmedia_seekable_stream_read.restype = ctypes.c_int
        lib.getmedia_seekable_stream_close.argtypes = [handle]
        lib.getmedia_seekable_stream_close.restype = None
        lib.getmedia_hls_stream_open_url.argtypes = [
            handle,
            ctypes.c_char_p,
            ctypes.c_uint32,
            ctypes.c_uint32,
            ctypes.c_size_t,
            ctypes.POINTER(handle),
        ]
        lib.getmedia_hls_stream_open_url.restype = ctypes.c_int
        lib.getmedia_dash_stream_open_url.argtypes = [
            handle,
            ctypes.c_char_p,
            ctypes.c_char_p,
            ctypes.c_uint32,
            ctypes.c_uint32,
            ctypes.c_size_t,
            ctypes.POINTER(handle),
        ]
        lib.getmedia_dash_stream_open_url.restype = ctypes.c_int
        lib.getmedia_extract_url.argtypes = [
            handle,
            ctypes.c_char_p,
            ctypes.c_uint32,
            ctypes.POINTER(handle),
        ]
        lib.getmedia_extract_url.restype = ctypes.c_int
        for name in (
            "getmedia_media_source_url",
            "getmedia_media_title",
            "getmedia_media_description",
        ):
            function = getattr(lib, name)
            function.argtypes = [handle]
            function.restype = ctypes.c_char_p
        lib.getmedia_media_format_count.argtypes = [handle]
        lib.getmedia_media_format_count.restype = ctypes.c_size_t
        lib.getmedia_media_format_url.argtypes = [handle, ctypes.c_size_t]
        lib.getmedia_media_format_url.restype = ctypes.c_char_p
        lib.getmedia_media_format_transport.argtypes = [handle, ctypes.c_size_t]
        lib.getmedia_media_format_transport.restype = ctypes.c_int
        lib.getmedia_media_release.argtypes = [handle]
        lib.getmedia_media_release.restype = None
        lib.getmedia_download_options_init.argtypes = [ctypes.POINTER(_DownloadOptions)]
        lib.getmedia_download_options_init.restype = None
        lib.getmedia_download_metadata_init.argtypes = [
            ctypes.POINTER(_DownloadMetadata)
        ]
        lib.getmedia_download_metadata_init.restype = None
        lib.getmedia_download_probe.argtypes = [
            handle,
            ctypes.c_char_p,
            ctypes.c_uint32,
            ctypes.POINTER(_DownloadMetadata),
        ]
        lib.getmedia_download_probe.restype = ctypes.c_int
        lib.getmedia_download_file.argtypes = [
            handle,
            ctypes.c_char_p,
            ctypes.c_char_p,
            ctypes.POINTER(_DownloadOptions),
        ]
        lib.getmedia_download_file.restype = ctypes.c_int
        lib.getmedia_download_checkpoint_file.argtypes = (
            lib.getmedia_download_file.argtypes
        )
        lib.getmedia_download_checkpoint_file.restype = ctypes.c_int
        lib.getmedia_download_resume_file.argtypes = [
            handle,
            ctypes.c_char_p,
            ctypes.c_char_p,
            ctypes.c_char_p,
            ctypes.c_uint64,
            ctypes.c_char_p,
            ctypes.POINTER(_DownloadOptions),
        ]
        lib.getmedia_download_resume_file.restype = ctypes.c_int
        lib.getmedia_hls_stream_read.argtypes = lib.getmedia_stream_read.argtypes
        lib.getmedia_hls_stream_read.restype = ctypes.c_int
        for prefix in ("getmedia_stream", "getmedia_hls_stream"):
            for suffix in ("retain", "release", "close"):
                function = getattr(lib, f"{prefix}_{suffix}")
                function.argtypes = [handle]
                function.restype = None
    except AttributeError as error:
        raise NativeError("Native library lacks the experimental stream API") from error
    return lib


def _check(status: int) -> None:
    if status:
        raise StreamError(status)


class Client:
    """Own a native runtime. Use a context manager or explicitly call close()."""

    def open_reader(
        self,
        url: str,
        *,
        video: int = 1,
        audio: int = 1,
        transport: FormatTransport = FormatTransport.DIRECT,
        representation_id: str | None = None,
        audio_url: str | None = None,
        audio_transport: FormatTransport = FormatTransport.DIRECT,
        audio_representation_id: str | None = None,
        video_track: int = -1,
        audio_track: int = -1,
        timeout_ms: int = 30000,
        parallelism: int = 2,
        max_segment_bytes: int = 4 * 1024 * 1024,
    ) -> Reader:
        """Open a pull reader for demuxed packets or decoded media frames."""
        from .reader import open_reader

        return open_reader(
            self,
            url,
            video=video,
            audio=audio,
            transport=transport,
            representation_id=representation_id,
            audio_url=audio_url,
            audio_transport=audio_transport,
            audio_representation_id=audio_representation_id,
            video_track=video_track,
            audio_track=audio_track,
            timeout_ms=timeout_ms,
            parallelism=parallelism,
            max_segment_bytes=max_segment_bytes,
        )

    def probe_download(self, url: str, *, timeout_ms: int = 0) -> DownloadMetadata:
        """Discover metadata before creating a partial file and save it with that file."""
        if not isinstance(url, str) or not url or "\0" in url:
            raise ValueError("url must be a nonempty string without NUL")
        if not isinstance(timeout_ms, int) or not 0 <= timeout_ms <= 0xFFFFFFFF:
            raise ValueError("timeout_ms must be a nonnegative 32-bit integer")
        metadata = _DownloadMetadata()
        self._library.getmedia_download_metadata_init(ctypes.byref(metadata))
        with self._lock:
            if not self._handle:
                raise ValueError("client is closed")
            _check(
                self._library.getmedia_download_probe(
                    self._handle,
                    url.encode("utf-8"),
                    timeout_ms,
                    ctypes.byref(metadata),
                )
            )
        return DownloadMetadata(metadata.total_bytes, metadata.strong_etag)

    def __init__(self, *, allow_private_network: bool = False) -> None:
        self._library = _stream_library()
        self._lock = threading.Lock()
        self._handle = ctypes.c_void_p()
        options = _Options()
        self._library.getmedia_context_options_init(ctypes.byref(options))
        options.allow_private_network = bool(allow_private_network)
        _check(
            self._library.getmedia_context_create(
                ctypes.byref(options), ctypes.byref(self._handle)
            )
        )

    def open_seekable_stream(
        self, url: str, *, timeout_ms: int = 0, buffer_size: int = 65536
    ) -> SeekableStream:
        """Open a direct URL with a known length and strong ETag."""
        if not isinstance(url, str) or not url or "\0" in url:
            raise ValueError("url must be a nonempty string without NUL")
        if not isinstance(timeout_ms, int) or not 0 <= timeout_ms <= 0xFFFFFFFF:
            raise ValueError("timeout_ms must be a nonnegative 32-bit integer")
        if not isinstance(buffer_size, int) or not 16384 <= buffer_size <= 0xFFFFFFFF:
            raise ValueError("buffer_size must be between 16384 and 4294967295 bytes")
        output = ctypes.c_void_p()
        with self._lock:
            if not self._handle:
                raise ValueError("client is closed")
            _check(
                self._library.getmedia_seekable_stream_open_url(
                    self._handle,
                    url.encode("utf-8"),
                    timeout_ms,
                    buffer_size,
                    ctypes.byref(output),
                )
            )
        return SeekableStream(self._library, output)

    def open_stream(
        self, url: str, *, timeout_ms: int = 0, buffer_size: int = 65536
    ) -> Stream:
        """Open an HTTP(S) URL. Local addresses require explicit opt-in."""
        if not isinstance(url, str) or not url or "\0" in url:
            raise ValueError("url must be a nonempty string without NUL")
        if not isinstance(timeout_ms, int) or not 0 <= timeout_ms <= 0xFFFFFFFF:
            raise ValueError("timeout_ms must be a nonnegative 32-bit integer")
        if not isinstance(buffer_size, int) or not 16384 <= buffer_size <= 0xFFFFFFFF:
            raise ValueError("buffer_size must be between 16384 and 4294967295 bytes")
        output = ctypes.c_void_p()
        with self._lock:
            if not self._handle:
                raise ValueError("client is closed")
            _check(
                self._library.getmedia_stream_open_url(
                    self._handle,
                    url.encode("utf-8"),
                    timeout_ms,
                    buffer_size,
                    ctypes.byref(output),
                )
            )
        return Stream(self._library, output)

    def extract(self, url: str, *, timeout_ms: int = 0) -> Media:
        """Extract a direct URL or basic HTML metadata; this call blocks."""
        if not isinstance(url, str) or not url or "\0" in url:
            raise ValueError("url must be a nonempty string without NUL")
        if not isinstance(timeout_ms, int) or not 0 <= timeout_ms <= 0xFFFFFFFF:
            raise ValueError("timeout_ms must be a nonnegative 32-bit integer")
        handle = ctypes.c_void_p()
        with self._lock:
            if not self._handle:
                raise ValueError("client is closed")
            _check(
                self._library.getmedia_extract_url(
                    self._handle, url.encode("utf-8"), timeout_ms, ctypes.byref(handle)
                )
            )
        try:

            def optional(value: bytes | None) -> str | None:
                return value.decode("utf-8") if value is not None else None

            source = optional(self._library.getmedia_media_source_url(handle))
            if source is None:
                raise NativeError("native media snapshot has no source URL")
            formats = []
            for index in range(self._library.getmedia_media_format_count(handle)):
                format_url = optional(
                    self._library.getmedia_media_format_url(handle, index)
                )
                if format_url is None:
                    raise NativeError("native media snapshot has an invalid format URL")
                formats.append(
                    Format(
                        format_url,
                        self._library.getmedia_media_format_transport(handle, index),
                    )
                )
            return Media(
                source,
                optional(self._library.getmedia_media_title(handle)),
                optional(self._library.getmedia_media_description(handle)),
                tuple(formats),
            )
        finally:
            self._library.getmedia_media_release(handle)

    def open_hls_stream(
        self,
        url: str,
        *,
        timeout_ms: int = 0,
        parallelism: int = 4,
        max_segment_bytes: int = 8 * 1024 * 1024,
    ) -> Stream:
        """Fetch a media playlist and open its ordered segment stream.

        This call blocks while the playlist is fetched. Live, encrypted,
        and discontinuous playlists are not yet supported.
        """
        if not isinstance(url, str) or not url or "\0" in url:
            raise ValueError("url must be a nonempty string without NUL")
        if not isinstance(timeout_ms, int) or not 0 <= timeout_ms <= 0xFFFFFFFF:
            raise ValueError("timeout_ms must be a nonnegative 32-bit integer")
        if not isinstance(parallelism, int) or not 1 <= parallelism <= 32:
            raise ValueError("parallelism must be between 1 and 32")
        if (
            not isinstance(max_segment_bytes, int)
            or not 1 <= max_segment_bytes <= 0xFFFFFFFF
        ):
            raise ValueError("max_segment_bytes must be between 1 and 4294967295")
        output = ctypes.c_void_p()
        with self._lock:
            if not self._handle:
                raise ValueError("client is closed")
            _check(
                self._library.getmedia_hls_stream_open_url(
                    self._handle,
                    url.encode("utf-8"),
                    timeout_ms,
                    parallelism,
                    max_segment_bytes,
                    ctypes.byref(output),
                )
            )
        return Stream(self._library, output, hls=True)

    def open_dash_stream(
        self,
        url: str,
        *,
        representation_id: str | None = None,
        timeout_ms: int = 0,
        parallelism: int = 4,
        max_segment_bytes: int = 8 * 1024 * 1024,
    ) -> Stream:
        """Fetch a supported static MPD and open one representation.

        Playlist fetching blocks. The first representation is selected when
        representation_id is None; no audio/video muxing is performed.
        """
        if not isinstance(url, str) or not url or "\0" in url:
            raise ValueError("url must be a nonempty string without NUL")
        if representation_id is not None and (
            not isinstance(representation_id, str) or "\0" in representation_id
        ):
            raise ValueError("representation_id must be a string without NUL")
        if not isinstance(timeout_ms, int) or not 0 <= timeout_ms <= 0xFFFFFFFF:
            raise ValueError("timeout_ms must be a nonnegative 32-bit integer")
        if not isinstance(parallelism, int) or not 1 <= parallelism <= 32:
            raise ValueError("parallelism must be between 1 and 32")
        if (
            not isinstance(max_segment_bytes, int)
            or not 1 <= max_segment_bytes <= 0xFFFFFFFF
        ):
            raise ValueError("max_segment_bytes must be between 1 and 4294967295")
        output = ctypes.c_void_p()
        representation = (
            representation_id.encode("utf-8") if representation_id is not None else None
        )
        with self._lock:
            if not self._handle:
                raise ValueError("client is closed")
            _check(
                self._library.getmedia_dash_stream_open_url(
                    self._handle,
                    url.encode("utf-8"),
                    representation,
                    timeout_ms,
                    parallelism,
                    max_segment_bytes,
                    ctypes.byref(output),
                )
            )
        return Stream(self._library, output, hls=True)

    def download(
        self,
        url: str,
        path: str | os.PathLike[str],
        *,
        transport: FormatTransport = FormatTransport.DIRECT,
        representation_id: str | None = None,
        timeout_ms: int = 0,
        parallelism: int = 4,
        max_segment_bytes: int = 8 * 1024 * 1024,
        progress: Callable[[int], bool] | None = None,
    ) -> None:
        """Download atomically; return False from progress to cancel."""
        self._download(
            url,
            path,
            transport=transport,
            representation_id=representation_id,
            timeout_ms=timeout_ms,
            parallelism=parallelism,
            max_segment_bytes=max_segment_bytes,
            progress=progress,
        )

    def _download(
        self,
        url: str,
        path: str | os.PathLike[str],
        *,
        transport: FormatTransport = FormatTransport.DIRECT,
        representation_id: str | None = None,
        timeout_ms: int = 0,
        parallelism: int = 4,
        max_segment_bytes: int = 8 * 1024 * 1024,
        progress: Callable[[int], bool] | None = None,
        _resume: tuple[str, int, bytes] | None = None,
        _checkpoint: bool = False,
    ) -> None:
        """Download atomically. progress returns False to cancel.

        The callback runs on this caller thread and must not call this Client.
        Exceptions from it cancel the transfer and are re-raised afterward.
        """
        if not isinstance(url, str) or not url or "\0" in url:
            raise ValueError("url must be a nonempty string without NUL")
        output_path = os.fspath(path)
        if not isinstance(output_path, str) or not output_path or "\0" in output_path:
            raise ValueError("path must be a nonempty string without NUL")
        try:
            kind = FormatTransport(transport)
        except (ValueError, TypeError) as error:
            raise ValueError("unsupported transport") from error
        if representation_id is not None and (
            kind != FormatTransport.DASH
            or not isinstance(representation_id, str)
            or "\0" in representation_id
        ):
            raise ValueError(
                "representation_id is valid only for DASH and must not contain NUL"
            )
        if not isinstance(timeout_ms, int) or not 0 <= timeout_ms <= 0xFFFFFFFF:
            raise ValueError("timeout_ms must be a nonnegative 32-bit integer")
        if not isinstance(parallelism, int) or not 1 <= parallelism <= 32:
            raise ValueError("parallelism must be between 1 and 32")
        if (
            not isinstance(max_segment_bytes, int)
            or not 1 <= max_segment_bytes <= 0xFFFFFFFF
        ):
            raise ValueError("max_segment_bytes must be between 1 and 4294967295")
        if progress is not None and not callable(progress):
            raise TypeError("progress must be callable")
        options = _DownloadOptions()
        self._library.getmedia_download_options_init(ctypes.byref(options))
        options.transport = kind
        options.timeout_ms = timeout_ms
        options.parallelism = parallelism
        options.max_segment_bytes = max_segment_bytes
        options.representation_id = (
            representation_id.encode("utf-8") if representation_id is not None else None
        )
        raised: list[BaseException] = []
        if progress is not None:

            def invoke(written: int, _userdata: int) -> int:
                try:
                    return int(bool(progress(written)))
                except BaseException as error:
                    raised.append(error)
                    return 0

            callback = _Progress(invoke)
            options.progress = callback
        with self._lock:
            if not self._handle:
                raise ValueError("client is closed")
            if _checkpoint:
                status = self._library.getmedia_download_checkpoint_file(
                    self._handle,
                    url.encode("utf-8"),
                    output_path.encode("utf-8"),
                    ctypes.byref(options),
                )
            elif _resume is None:
                status = self._library.getmedia_download_file(
                    self._handle,
                    url.encode("utf-8"),
                    output_path.encode("utf-8"),
                    ctypes.byref(options),
                )
            else:
                partial, total, etag = _resume
                status = self._library.getmedia_download_resume_file(
                    self._handle,
                    url.encode("utf-8"),
                    partial.encode("utf-8"),
                    output_path.encode("utf-8"),
                    total,
                    etag,
                    ctypes.byref(options),
                )
        if raised:
            raise raised[0]
        _check(status)

    def download_checkpoint_file(
        self,
        url: str,
        path: str | os.PathLike[str],
        *,
        timeout_ms: int = 0,
        progress: Callable[[int], bool] | None = None,
    ) -> None:
        """Download with a managed checkpoint for a resumable direct URL.

        Serialize calls for the same output and leave its sidecars unchanged.
        """
        self._download(
            url, path, timeout_ms=timeout_ms, progress=progress, _checkpoint=True
        )

    def resume_file(
        self,
        url: str,
        partial_path: str | os.PathLike[str],
        output_path: str | os.PathLike[str],
        *,
        total_bytes: int,
        strong_etag: str | bytes,
        timeout_ms: int = 0,
        progress: Callable[[int], bool] | None = None,
    ) -> None:
        """Resume an unchanged partial file with its strong ETag and total size.

        The output is replaced only after the range and validator are verified.
        The partial and output paths may be the same.
        """
        partial = os.fspath(partial_path)
        if not isinstance(partial, str) or not partial or "\0" in partial:
            raise ValueError("partial_path must be a nonempty string without NUL")
        if (
            not isinstance(total_bytes, int)
            or not 0 < total_bytes <= 0xFFFFFFFFFFFFFFFF
        ):
            raise ValueError("total_bytes must be a positive 64-bit integer")
        if isinstance(strong_etag, str):
            strong_etag = strong_etag.encode("utf-8")
        if not isinstance(strong_etag, bytes) or b"\0" in strong_etag:
            raise ValueError("strong_etag must be bytes or a string without NUL")
        self._download(
            url,
            output_path,
            timeout_ms=timeout_ms,
            progress=progress,
            _resume=(partial, total_bytes, strong_etag),
        )

    def close(self) -> None:
        """Cancel active streams and wait for native runtime shutdown."""
        with self._lock:
            handle, self._handle = self._handle, ctypes.c_void_p()
        if handle:
            self._library.getmedia_context_close(handle)

    def __enter__(self) -> Self:
        return self

    def __exit__(self, *_args: object) -> None:
        self.close()

    async def __aenter__(self) -> Self:
        return self

    async def __aexit__(self, *_args: object) -> None:
        await asyncio.to_thread(self.close)


class SeekableStream:
    """Blocking range stream; calls are serialized with close."""

    def __init__(self, library: ctypes.CDLL, handle: ctypes.c_void_p) -> None:
        self._library, self._handle = library, handle
        self._lock = threading.Lock()
        self._size = library.getmedia_seekable_stream_size(handle)
        self._position = 0

    def read(self, size: int = 65536) -> bytes:
        if not isinstance(size, int) or size < 0:
            raise ValueError("size must be nonnegative")
        with self._lock:
            if not self._handle:
                raise ValueError("stream is closed")
            if size == 0:
                return b""
            buffer = ctypes.create_string_buffer(size)
            count = ctypes.c_size_t()
            status = self._library.getmedia_seekable_stream_read(
                self._handle, buffer, size, ctypes.byref(count)
            )
            if status == 1:
                return b""
            _check(status)
            self._position += count.value
            return buffer.raw[: count.value]

    def seek(self, offset: int, whence: int = os.SEEK_SET) -> int:
        if not isinstance(offset, int) or whence not in (
            os.SEEK_SET,
            os.SEEK_CUR,
            os.SEEK_END,
        ):
            raise ValueError("invalid seek")
        with self._lock:
            if not self._handle:
                raise ValueError("stream is closed")
            base = (0, self._position, self._size)[whence]
            target = base + offset
            if not 0 <= target <= self._size:
                raise ValueError("seek out of bounds")
            _check(self._library.getmedia_seekable_stream_seek(self._handle, target))
            self._position = target
            return target

    def tell(self) -> int:
        with self._lock:
            if not self._handle:
                raise ValueError("stream is closed")
            return self._position

    def close(self) -> None:
        with self._lock:
            handle, self._handle = self._handle, ctypes.c_void_p()
            if handle:
                self._library.getmedia_seekable_stream_close(handle)

    def __enter__(self) -> Self:
        return self

    def __exit__(self, *_args: object) -> None:
        self.close()

    def __del__(self) -> None:
        if hasattr(self, "_lock"):
            self.close()


class Stream:
    """A bounded, blocking byte stream with an async iteration adapter."""

    def __init__(
        self, library: ctypes.CDLL, handle: ctypes.c_void_p, *, hls: bool = False
    ) -> None:
        self._library = library
        self._handle = handle
        self._lock = threading.Lock()
        self._read_lock = threading.Lock()
        prefix = "getmedia_hls_stream" if hls else "getmedia_stream"
        self._retain = getattr(library, f"{prefix}_retain")
        self._release = getattr(library, f"{prefix}_release")
        self._read = getattr(library, f"{prefix}_read")
        self._close = getattr(library, f"{prefix}_close")

    def read(self, size: int = 65536) -> bytes:
        """Read up to size bytes; return b'' at EOF. One reader at a time."""
        if not isinstance(size, int) or size <= 0:
            raise ValueError("size must be a positive integer")
        if not self._read_lock.acquire(blocking=False):
            raise RuntimeError("only one read may be in progress")
        try:
            with self._lock:
                if not self._handle:
                    raise ValueError("stream is closed")
                handle = self._handle
                self._retain(handle)
            try:
                buffer = ctypes.create_string_buffer(size)
                count = ctypes.c_size_t()
                status = self._read(handle, buffer, size, ctypes.byref(count))
                if status == 1:
                    return b""
                _check(status)
                return buffer.raw[: count.value]
            finally:
                self._release(handle)
        finally:
            self._read_lock.release()

    async def aread(self, size: int = 65536) -> bytes:
        """Read without blocking the event loop; cancellation closes the stream."""
        worker = asyncio.create_task(asyncio.to_thread(self.read, size))
        try:
            return await asyncio.shield(worker)
        except asyncio.CancelledError:
            await asyncio.to_thread(self.close)
            try:
                await worker
            except Exception:
                pass
            raise

    def close(self) -> None:
        """Cancel the transfer and wake any pending read; safe to call twice."""
        with self._lock:
            handle, self._handle = self._handle, ctypes.c_void_p()
        if handle:
            self._close(handle)

    def __enter__(self) -> Self:
        return self

    def __exit__(self, *_args: object) -> None:
        self.close()

    async def __aenter__(self) -> Self:
        return self

    async def __aexit__(self, *_args: object) -> None:
        await asyncio.to_thread(self.close)

    def __aiter__(self) -> Self:
        return self

    async def __anext__(self) -> bytes:
        chunk = await self.aread()
        if not chunk:
            raise StopAsyncIteration
        return chunk
