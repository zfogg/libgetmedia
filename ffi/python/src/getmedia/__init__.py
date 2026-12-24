"""Python bindings for the native libgetmedia SDK."""

from __future__ import annotations

import ctypes
import ctypes.util
import os
from pathlib import Path
import sys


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
    return lib


def version() -> str:
    """Return the native library version."""
    lib = _load_library()
    lib.getmedia_version.argtypes = []
    lib.getmedia_version.restype = ctypes.c_char_p
    return lib.getmedia_version().decode("utf-8")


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

from .reader import ItemKind, Reader, ReaderItem, ReaderMode, ReaderPlane  # noqa: E402
