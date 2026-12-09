"""Lazy Python bindings for the native cxx-template prime sieve."""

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
    explicit = os.environ.get("CXX_TEMPLATE_LIBRARY")
    directory = os.environ.get("CXX_TEMPLATE_LIB_DIR")
    if explicit:
        path = explicit
    elif directory:
        if sys.platform == "win32":
            names = ("cxx-template.dll", "libcxx-template.dll")
        elif sys.platform == "darwin":
            names = ("libcxx-template.dylib",)
        else:
            names = ("libcxx-template.so",)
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
        path = ctypes.util.find_library("cxx-template")
        if not path:
            raise NativeError(
                "Native shared library not found; set CXX_TEMPLATE_LIBRARY to its path"
            )
    try:
        lib = ctypes.CDLL(path)
    except OSError as error:
        raise NativeError(
            f"Cannot load native shared library {path}: {error}"
        ) from error
    handle = ctypes.c_void_p
    uint = ctypes.c_uint64
    lib.cxx_template_iterator_create.argtypes = [ctypes.POINTER(handle)]
    lib.cxx_template_iterator_create.restype = ctypes.c_int
    lib.cxx_template_iterator_next.argtypes = [handle, ctypes.POINTER(uint)]
    lib.cxx_template_iterator_next.restype = ctypes.c_int
    lib.cxx_template_iterator_destroy.argtypes = [handle]
    lib.cxx_template_iterator_destroy.restype = None
    lib.cxx_template_nth.argtypes = [uint, ctypes.POINTER(uint)]
    lib.cxx_template_nth.restype = ctypes.c_int
    return lib


def _check(status: int) -> None:
    if status:
        raise NativeError(f"Native prime generator returned status {status}")


def nth(n: int) -> int:
    """Return the one-based nth prime without storing the preceding primes."""
    if not isinstance(n, int) or not 0 < n <= (1 << 64) - 1:
        raise ValueError("n must be a positive 64-bit integer")
    result = ctypes.c_uint64()
    _check(_load_library().cxx_template_nth(n, ctypes.byref(result)))
    return result.value


class Primes(Iterator[int]):
    """Pull primes lazily; close the iterator or use it as a context manager."""

    def __init__(self) -> None:
        self._library = _load_library()
        self._handle = ctypes.c_void_p()
        _check(self._library.cxx_template_iterator_create(ctypes.byref(self._handle)))

    def __iter__(self) -> Primes:
        return self

    def __next__(self) -> int:
        if not self._handle:
            raise StopIteration
        value = ctypes.c_uint64()
        status = self._library.cxx_template_iterator_next(
            self._handle, ctypes.byref(value)
        )
        if status == 3:
            self.close()
            raise StopIteration
        _check(status)
        return value.value

    def close(self) -> None:
        """Release the native iterator; repeated calls are harmless."""
        handle = getattr(self, "_handle", None)
        if handle:
            self._library.cxx_template_iterator_destroy(handle)
            self._handle = ctypes.c_void_p()

    def __enter__(self) -> Primes:
        return self

    def __exit__(self, *args: object) -> None:
        self.close()

    def __del__(self) -> None:
        self.close()
