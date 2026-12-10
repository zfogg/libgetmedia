"""Experimental direct HTTP streaming over the libgetmedia C ABI."""

from __future__ import annotations

import asyncio
import ctypes
from dataclasses import dataclass
from enum import IntEnum
import threading
from typing import Self

from . import NativeError, _load_library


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


class _Options(ctypes.Structure):
    _fields_ = [
        ("struct_size", ctypes.c_uint32),
        ("allow_private_network", ctypes.c_uint32),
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
        """Fetch a VOD media playlist and open its ordered segment stream.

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
        """Fetch a static SegmentList MPD and open one representation.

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
