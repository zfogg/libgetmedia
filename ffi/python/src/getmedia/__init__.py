"""Lazy Python bindings for the native libgetmedia prime sieve."""

from __future__ import annotations

import ctypes
import ctypes.util
import os
from pathlib import Path
import sys
from typing import Iterator


class NativeError(RuntimeError):
    """The native library could not complete an operation."""


def _load_library() -> ctypes.CDLL:
    explicit = os.environ.get("GETMEDIA_LIBRARY")
    directory = os.environ.get("GETMEDIA_LIB_DIR")
    if explicit:
        path = explicit
    elif directory:
        if sys.platform == "win32":
            names = ("getmedia.dll", "libgetmedia.dll")
        elif sys.platform == "darwin":
            names = ("libgetmedia.dylib",)
        else:
            names = ("libgetmedia.so",)
        path = str(
            next(
                (
                    Path(directory) / name
                    for name in names
                    if (Path(directory) / name).is_file()
                ),
                Path(directory) / names[0],
            )
        )
    else:
        path = ctypes.util.find_library("getmedia")
        if not path:
            raise NativeError(
                "Native shared library not found; set GETMEDIA_LIBRARY to its path"
            )
    dll_directories = []
    try:
        if sys.platform == "win32":
            for directory in filter(
                None, os.environ.get("GETMEDIA_DLL_DIRS", "").split(os.pathsep)
            ):
                dll_directories.append(os.add_dll_directory(directory))
        lib = ctypes.CDLL(path)
    except OSError as error:
        for handle in dll_directories:
            handle.close()
        raise NativeError(
            f"Cannot load native shared library {path}: {error}"
        ) from error
    # Keep explicitly configured search directories alive for delayed imports.
    lib._getmedia_dll_directories = dll_directories
    handle = ctypes.c_void_p
    uint = ctypes.c_uint64
    lib.getmedia_iterator_create.argtypes = [ctypes.POINTER(handle)]
    lib.getmedia_iterator_create.restype = ctypes.c_int
    lib.getmedia_iterator_next.argtypes = [handle, ctypes.POINTER(uint)]
    lib.getmedia_iterator_next.restype = ctypes.c_int
    lib.getmedia_iterator_destroy.argtypes = [handle]
    lib.getmedia_iterator_destroy.restype = None
    lib.getmedia_nth.argtypes = [uint, ctypes.POINTER(uint)]
    lib.getmedia_nth.restype = ctypes.c_int
    return lib


def _check(status: int) -> None:
    if status:
        raise NativeError(f"Native prime generator returned status {status}")


def nth(n: int) -> int:
    """Return the one-based nth prime without storing the preceding primes."""
    if not isinstance(n, int) or not 0 < n <= (1 << 64) - 1:
        raise ValueError("n must be a positive 64-bit integer")
    result = ctypes.c_uint64()
    _check(_load_library().getmedia_nth(n, ctypes.byref(result)))
    return result.value


class Primes(Iterator[int]):
    """Pull primes lazily; close the iterator or use it as a context manager."""

    def __init__(self) -> None:
        self._library = _load_library()
        self._handle = ctypes.c_void_p()
        _check(self._library.getmedia_iterator_create(ctypes.byref(self._handle)))

    def __iter__(self) -> Primes:
        return self

    def __next__(self) -> int:
        if not self._handle:
            raise StopIteration
        value = ctypes.c_uint64()
        status = self._library.getmedia_iterator_next(self._handle, ctypes.byref(value))
        if status == 3:
            self.close()
            raise StopIteration
        _check(status)
        return value.value

    def close(self) -> None:
        """Release the native iterator; repeated calls are harmless."""
        handle = getattr(self, "_handle", None)
        if handle:
            self._library.getmedia_iterator_destroy(handle)
            self._handle = ctypes.c_void_p()

    def __enter__(self) -> Primes:
        return self

    def __exit__(self, *args: object) -> None:
        self.close()

    def __del__(self) -> None:
        self.close()


from .stream import (
    Client,
    DownloadMetadata,
    Format,
    FormatTransport,
    Media,
    SeekableStream,
    Stream,
    StreamError,
)  # noqa: E402
from .ffmpeg import convert_audio_to_wav, merge_files, remux_file  # noqa: E402
