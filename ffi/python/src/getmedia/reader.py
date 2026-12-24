"""Pull demuxed packets or decoded frames from a selected media URL."""

from __future__ import annotations

import ctypes
from dataclasses import dataclass
from enum import IntEnum
import threading
from typing import TYPE_CHECKING, Self

from .stream import FormatTransport, StreamError, _check

if TYPE_CHECKING:
    from .stream import Client


class ReaderMode(IntEnum):
    DISABLED = 0
    ENCODED = 1
    DECODED = 2


class ItemKind(IntEnum):
    FORMAT = 1
    PACKET = 2
    VIDEO_FRAME = 3
    AUDIO_FRAME = 4


class _Options(ctypes.Structure):
    _fields_ = [
        ("struct_size", ctypes.c_uint32),
        ("transport", ctypes.c_uint32),
        ("video", ctypes.c_uint32),
        ("audio", ctypes.c_uint32),
        ("timeout_ms", ctypes.c_uint32),
        ("parallelism", ctypes.c_uint32),
        ("max_segment_bytes", ctypes.c_size_t),
        ("representation_id", ctypes.c_char_p),
        ("audio_url", ctypes.c_char_p),
        ("audio_transport", ctypes.c_uint32),
        ("audio_representation_id", ctypes.c_char_p),
        ("video_track", ctypes.c_int32),
        ("audio_track", ctypes.c_int32),
    ]


class _Info(ctypes.Structure):
    _fields_ = [
        ("struct_size", ctypes.c_uint32),
        ("kind", ctypes.c_uint32),
        ("media_kind", ctypes.c_uint32),
        ("track_index", ctypes.c_uint32),
        ("source_index", ctypes.c_uint32),
        ("pts_us", ctypes.c_int64),
        ("dts_us", ctypes.c_int64),
        ("duration_us", ctypes.c_int64),
        ("has_pts", ctypes.c_uint32),
        ("has_dts", ctypes.c_uint32),
        ("has_duration", ctypes.c_uint32),
        ("keyframe", ctypes.c_uint32),
        ("width", ctypes.c_uint32),
        ("height", ctypes.c_uint32),
        ("sample_rate", ctypes.c_uint32),
        ("channels", ctypes.c_uint32),
        ("samples", ctypes.c_uint32),
        ("plane_count", ctypes.c_uint32),
        ("codec", ctypes.c_char_p),
        ("format", ctypes.c_char_p),
        ("channel_layout", ctypes.c_char_p),
        ("codec_extra", ctypes.c_void_p),
        ("codec_extra_size", ctypes.c_size_t),
    ]


@dataclass(frozen=True)
class ReaderPlane:
    data: bytes
    stride: int


@dataclass(frozen=True)
class ReaderItem:
    kind: ItemKind
    media_kind: int
    track_index: int
    source_index: int
    pts_us: int | None
    dts_us: int | None
    duration_us: int | None
    keyframe: bool
    width: int
    height: int
    sample_rate: int
    channels: int
    samples: int
    codec: str | None
    format: str | None
    channel_layout: str | None
    codec_extra: bytes
    planes: tuple[ReaderPlane, ...]


def _configure(lib: ctypes.CDLL) -> None:
    handle = ctypes.c_void_p
    lib.getmedia_reader_options_init.argtypes = [ctypes.POINTER(_Options)]
    lib.getmedia_reader_options_init.restype = None
    lib.getmedia_reader_open.argtypes = [
        handle,
        ctypes.c_char_p,
        ctypes.POINTER(_Options),
        ctypes.POINTER(handle),
    ]
    lib.getmedia_reader_open.restype = ctypes.c_int
    lib.getmedia_reader_next.argtypes = [handle, ctypes.POINTER(handle)]
    lib.getmedia_reader_next.restype = ctypes.c_int
    lib.getmedia_reader_cancel.argtypes = [handle]
    lib.getmedia_reader_cancel.restype = None
    lib.getmedia_reader_close.argtypes = [handle]
    lib.getmedia_reader_close.restype = None
    lib.getmedia_item_get_info.argtypes = [handle, ctypes.POINTER(_Info)]
    lib.getmedia_item_get_info.restype = ctypes.c_int
    lib.getmedia_item_plane.argtypes = [
        handle,
        ctypes.c_uint32,
        ctypes.POINTER(ctypes.c_size_t),
        ctypes.POINTER(ctypes.c_int),
    ]
    lib.getmedia_item_plane.restype = handle
    lib.getmedia_item_release.argtypes = [handle]
    lib.getmedia_item_release.restype = None


def _utf8(value: str | None) -> bytes | None:
    if value is None:
        return None
    if not isinstance(value, str) or not value or "\0" in value:
        raise ValueError(
            "URL or representation ID must be a nonempty string without NUL"
        )
    return value.encode("utf-8")


def open_reader(
    client: Client,
    url: str,
    *,
    video: ReaderMode = ReaderMode.ENCODED,
    audio: ReaderMode = ReaderMode.ENCODED,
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
    """Open selected media URLs. A separate audio URL is optional."""
    encoded_url, encoded_audio = _utf8(url), _utf8(audio_url)
    if encoded_url is None:
        raise ValueError("url is required")
    video, audio = ReaderMode(video), ReaderMode(audio)
    transport, audio_transport = (
        FormatTransport(transport),
        FormatTransport(audio_transport),
    )
    if (
        not 0 <= timeout_ms <= 0xFFFFFFFF
        or not 1 <= parallelism <= 32
        or max_segment_bytes <= 0
        or not -1 <= video_track <= 0x7FFFFFFF
        or not -1 <= audio_track <= 0x7FFFFFFF
    ):
        raise ValueError("invalid timeout, parallelism or segment limit")
    lib = client._library
    _configure(lib)
    options = _Options()
    lib.getmedia_reader_options_init(ctypes.byref(options))
    options.video, options.audio = video, audio
    options.video_track, options.audio_track = video_track, audio_track
    options.transport, options.audio_transport = transport, audio_transport
    options.timeout_ms, options.parallelism, options.max_segment_bytes = (
        timeout_ms,
        parallelism,
        max_segment_bytes,
    )
    options.representation_id = _utf8(representation_id)
    options.audio_url = encoded_audio
    options.audio_representation_id = _utf8(audio_representation_id)
    result = ctypes.c_void_p()
    with client._lock:
        if not client._handle:
            raise ValueError("client is closed")
        _check(
            lib.getmedia_reader_open(
                client._handle, encoded_url, ctypes.byref(options), ctypes.byref(result)
            )
        )
    return Reader(lib, result)


class Reader:
    """Single-consumer iterator. Returned items contain independent copied data."""

    def __init__(self, library: ctypes.CDLL, handle: ctypes.c_void_p) -> None:
        self._library, self._handle = library, handle
        self._lock = threading.Lock()
        self._read_lock = threading.Lock()

    def __iter__(self) -> Self:
        return self

    def __next__(self) -> ReaderItem:
        with self._read_lock:
            with self._lock:
                if not self._handle:
                    raise ValueError("reader is closed")
                handle = self._handle
            item = ctypes.c_void_p()
            status = self._library.getmedia_reader_next(handle, ctypes.byref(item))
            if status == 1:
                raise StopIteration
            _check(status)
            try:
                info = _Info()
                info.struct_size = ctypes.sizeof(info)
                _check(self._library.getmedia_item_get_info(item, ctypes.byref(info)))
                planes = []
                for index in range(info.plane_count):
                    size, stride = ctypes.c_size_t(), ctypes.c_int()
                    pointer = self._library.getmedia_item_plane(
                        item, index, ctypes.byref(size), ctypes.byref(stride)
                    )
                    if not pointer:
                        raise StreamError(7)
                    if stride.value < 0:
                        rows = size.value // -stride.value
                        data = b"".join(
                            ctypes.string_at(
                                pointer + row * stride.value, -stride.value
                            )
                            for row in range(rows)
                        )
                        plane_stride = -stride.value
                    else:
                        data = ctypes.string_at(pointer, size.value)
                        plane_stride = stride.value
                    planes.append(ReaderPlane(data, plane_stride))
                decode = lambda value: value.decode("utf-8") if value else None
                extra = (
                    ctypes.string_at(info.codec_extra, info.codec_extra_size)
                    if info.codec_extra_size
                    else b""
                )
                return ReaderItem(
                    ItemKind(info.kind),
                    info.media_kind,
                    info.track_index,
                    info.source_index,
                    info.pts_us if info.has_pts else None,
                    info.dts_us if info.has_dts else None,
                    info.duration_us if info.has_duration else None,
                    bool(info.keyframe),
                    info.width,
                    info.height,
                    info.sample_rate,
                    info.channels,
                    info.samples,
                    decode(info.codec),
                    decode(info.format),
                    decode(info.channel_layout),
                    extra,
                    tuple(planes),
                )
            finally:
                self._library.getmedia_item_release(item)

    def cancel(self) -> None:
        with self._lock:
            if self._handle:
                self._library.getmedia_reader_cancel(self._handle)

    def close(self) -> None:
        self.cancel()
        with self._read_lock:
            with self._lock:
                handle, self._handle = self._handle, ctypes.c_void_p()
            if handle:
                self._library.getmedia_reader_close(handle)

    def __enter__(self) -> Self:
        return self

    def __exit__(self, *_args: object) -> None:
        self.close()
