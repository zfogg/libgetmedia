# libgetmedia

A reusable C and C++ repository template, illustrated by a C prime-sieve
library, a C++ CLI, and Rust and Go bindings. The native library exposes a
small C ABI with explicit ownership and shared and static builds.

## Setup

Clone [the repository](https://github.com/zfogg/libgetmedia) with submodules, then run `make setup`.

## Build and test

Prerequisites include Git, CMake 4.5 or later, Ninja, Clang, a supported linker,
Python 3, Cargo for the Raplace host tool, and dprint. Windows Clang requires a
Windows SDK and MSVC-compatible runtime; run from an environment where those
tools are available. `make setup` validates required tools and uses repository-
local hooks. Its PowerShell equivalent is `scripts/install-deps.ps1`; use
`-NoHooks` when hooks must not be installed.

The C build also builds [Recast](https://github.com/zfogg/recast) from the
`deps/recast` submodule as a host tool. It needs LLVM and libclang development
files version 19 or newer. On Windows, set `RECAST_LLVM_DEV_ROOT` to an existing
LLVM development installation, or let Recast download its LLVM development
archive into the project dependency cache. Recast itself is built from source.
Downloaded LLVM files live under `.cmake-cache/Release/src/<platform>/recast-llvm`;
its host build lives under the corresponding `build/recast-7a83dc9` directory.

### C cleanup and closures

Some C sources use [Recast syntax](https://zfogg.github.io/recast/), which CMake
transforms into C before the compiler sees it. Include `<recast/recast.h>` and
write `defer(free(ptr));` to run cleanup when the enclosing block exits; multiple
defers run in reverse order. A local closure has the form
`closure(name, result_type, (parameters), (copy(value), ref(variable)), { ... });`.
It can be called by name inside its scope: `copy` captures the current value,
while `ref` refers to the original variable. These closures borrow their scope;
do not return them or retain them after that scope ends. The markers are not
standalone C semantics: always compile these files through the CMake build.

```sh
make build
make test
make build BUILD_TYPE=Release
make format
make format-check
```

`BUILD_DIR`, `JOBS`, `PREFIX`, `C_COMPILER`, `CXX_COMPILER`, and `CMAKE_ARGS`
customize the Makefile commands. For example, `C_COMPILER=gcc CXX_COMPILER=g++`
selects GCC. Direct CMake users can run `cmake --preset debug`,
`cmake --build --preset debug`, and `ctest --preset debug`. Presets also include
Release, RelWithDebInfo, MinSizeRel, shared-only, static-only, minimal,
ASan/UBSan, TSan and coverage configurations. Personal CMake presets belong in
the ignored `CMakeUserPresets.json`.

The default build produces `liblibgetmedia` and `liblibgetmedia-static`
targets, plus the `getmedia` executable. The CLI links statically when
available; `GETMEDIA_CLI_LINKAGE` can select `static` or `shared`.

```sh
getmedia --nth 10   # 29
getmedia --to-nth 5 # 2, 3, 5, 7, 11, one per line
getmedia --version
```

Without arguments the CLI streams primes until interrupted or its output pipe
closes. The public API lives in `include/libgetmedia/lib.h`. Iterator contexts
are independently owned, and callers synchronize concurrent access to the
same context. `getmedia_iterator_destroy` releases a context; output
buffers remain caller-owned. See [the C guide](docs/c.md) for the algorithm and
memory limits.

For a bounded stream, C callers can use `getmedia_for_each_prime` with a
callback and context; returning zero stops traversal. Rust callers can use
`Primes::new()?.take(n).try_for_each(...)`, and Go callers can loop over
`Iterator.Next()` and close the iterator when finished. These approaches do not
collect the prime list. The CLI's `--to-nth` uses the C callback API.

The Python bindings in `ffi/python` are a separate uv project. Build the shared
library and set `GETMEDIA_LIBRARY` to its full path, then run `uv sync
--locked` and `uv run pytest` in that directory. `Primes` is a lazy iterator
and context manager; `nth(1001)` returns `7927`. The tests use pytest-xdist.
Enable `GETMEDIA_BUILD_PYTHON=ON` to add the `python-test` target and CTest
integration; it requires the shared library and uv.

## Supported sites

With `GETMEDIA_EXPERIMENTAL_HTTP=ON`, public PeerTube `/w/<id>` and
`/videos/watch/<id>` URLs use the instance's public video API to discover
metadata, direct files and HLS playlists. The existing generic extractor handles
direct media URLs and ordinary HTML media metadata. Authenticated, private and
DRM-protected video extraction is not supported. The HTTP-enabled build fetches
pinned yyjson source into the dependency cache for JSON parsing; offline builds
require that source to be cached. See the
[PeerTube API documentation](https://docs.joinpeertube.org/api-rest-reference/api/operations/getvideos.html).

## Install and consume

`make install PREFIX=/path/to/prefix` installs the selected libraries, public
and generated headers, CLI, license, CMake package, and pkg-config metadata.
`make uninstall PREFIX=/path/to/prefix` removes the files recorded by that
build's install manifest after verifying they lie inside the prefix. `make
rebuild` removes the selected build directory and builds again, retaining
dependency caches.
From a separate CMake project use `find_package(libgetmedia CONFIG REQUIRED)`
and link `libgetmedia::static` or `libgetmedia::shared`. Set
`CMAKE_PREFIX_PATH` to the installation prefix. The C consumer in
`tests/cmake-consumer` demonstrates this approach. Set `PKG_CONFIG_PATH` to the
installed `lib/pkgconfig` directory for pkg-config consumers.

The Rust workspace in `ffi/rust` contains a low-level sys crate and a safe
iterator wrapper. Set `GETMEDIA_LIB_DIR` to the directory containing the
built native library before running `cargo test --workspace`; set
`GETMEDIA_LINK=shared` for shared linkage. Go uses cgo and pkg-config:
install the library, set `PKG_CONFIG_PATH`, and run `go test ./...` from
`ffi/go`. Shared libraries must also be discoverable by the platform loader.
CMake can enable the optional build-tree checks with
`-DGETMEDIA_BUILD_RUST=ON -DGETMEDIA_BUILD_GO=ON`; the corresponding
targets are `rust-test` and `go-test`. If a binding directory is intentionally
removed, leave its CMake option disabled.

## Documentation and caches

`make docs` builds and checks the C, C++, Rust, Go and Python site using Doxygen,
rustdoc, Golds and pdoc; `make docs-check`, `make docs-c`, `make docs-cxx`,
`make docs-rust`, `make docs-go`, and `make docs-python` expose individual targets. Documentation
tooling is locked with uv. The standalone equivalent is `cmake -S docs -B
build/docs` followed by `cmake --build build/docs --target docs`. Generated
pages go to `build/docs/site`; the intended hosted site is
<https://zfogg.github.io/libgetmedia/>.

Downloaded dependencies and their build products live under
`.cmake-cache/<BuildType>/{src,build}/<platform>`; Docker and WSL insert their
distribution before the build type. The platform includes the target OS,
architecture and compiler, with separate sanitizer and musl variants.
Catch2 is pinned and its source checkout is validated before reuse. Set
`GETMEDIA_OFFLINE=ON` when the required source is already cached. `make
clean` removes the selected build directory and keeps the cache; `make
clean-deps` explicitly removes the entire dependency cache. Compiler caching
uses the shared cmake-utils launcher, preferring sccache to ccache.

On Linux, the build prefers mold when available and respects an explicit
`CMAKE_LINKER_TYPE`. `make cache-check` verifies compiler cache hits; set
`GETMEDIA_CACHE_CHECK_EXPERIMENTAL=1` to include the media sources. sccache's
distributed ThinLTO backend caching requires compatible Clang and LLD, rather
than mold. With those tools and an sccache supporting `--dtlto`, run
`make cache-link-check` to verify LLVM IR backend hits during a clean relink.
This caches link-time compilation, not the final linked binary.

`GETMEDIA_ENABLE_FFMPEG=ON` enables experimental local-file remuxing, track
merging and audio conversion through libavformat, libavcodec, libavutil and
libswresample. It currently requires
`GETMEDIA_EXPERIMENTAL_HTTP=ON`; builds without the option do not link FFmpeg.
The remux and merge APIs require an explicit MP4, Matroska or WebM container
and copy tracks without transcoding. The conversion API decodes one audio track
to 16-bit PCM WAV, retaining its sample rate and channels. The FFmpeg build configuration
determines the dependency's licensing terms.

With `GETMEDIA_EXPERIMENTAL_HTTP=ON`, `getmedia_download_to_sink` delivers
ordered direct, HLS or DASH media bytes to a caller-provided callback without a
temporary file. The callback consumes each borrowed buffer before returning;
it can stop the operation with an error. The caller controls any rollback of
bytes already delivered.

Raplace is built once as a host executable in the Release dependency cache,
including its Cargo download cache. Set `RAPLACE_EXECUTABLE` to an existing
host binary to skip its Cargo bootstrap; `GETMEDIA_HOST_TARGET_DIR` and
`GETMEDIA_HOST_CARGO_HOME` override its cache locations. Use `make
cache-stats` to inspect compiler-cache statistics and `make cache-check` to
verify hits across clean builds. `make benchmark`, `make sanitize`, `make
coverage`, and `make release` run their respective local checks. See
[RELEASE.md](RELEASE.md) before tagging a release.

The Dockerfiles in `docker/` provide Ubuntu and Fedora development images.
For example, build with `docker build -f docker/Dockerfile.ubuntu -t
libgetmedia-dev .` and run with `docker run --rm --user "$(id -u):$(id -g)"
-v "$PWD:/workspace" -w /workspace libgetmedia-dev make test`. Using the
host UID and a mounted workspace keeps its `.cmake-cache` persistent and
avoids root-owned project files. Set `DEPENDENCY_CACHE_HOST_DISTRO` when
configuring CMake if automatic container distribution detection needs an override.

## License

The template is MIT licensed. See [LICENSE](LICENSE) and [NOTICE](NOTICE) for
the adapted documentation tools and third-party attribution.
