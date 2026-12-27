# libgetmedia

A native C library for media discovery, downloading, and streaming, with
Rust, Go, and Python bindings. Optional FFmpeg integration
provides local remuxing, track merging, and audio-to-WAV conversion.

## Setup

Clone [the repository](https://github.com/zfogg/libgetmedia) with submodules, then run `make setup`.

## Build and test

Prerequisites include Git, CMake 4.5 or later, Ninja, Clang, a supported linker,
pkg-config, libcurl 7.85 or later, libuv 1.34 or later, libxml2, Python 3, Cargo for the
Raplace host tool, and dprint. The HTTP and media APIs are always built. Windows Clang requires a
Windows SDK and MSVC-compatible runtime; run from an environment where those
tools are available. `make setup` validates required tools and uses repository-
local hooks. The Linux CLI also requires libsecret and OpenSSL development packages. Its PowerShell equivalent is `scripts/install-deps.ps1`; use
`-NoHooks` when hooks must not be installed.

The C build also builds [Recast](https://github.com/zfogg/recast) from the
`deps/recast` submodule as a host tool. It needs LLVM and libclang development
files version 19 or newer. On Windows, set `RECAST_LLVM_DEV_ROOT` to an existing
LLVM development installation, or let Recast download its LLVM development
archive into the project dependency cache. Recast itself is built from source.
Downloaded LLVM files live under `.cmake-cache/Release/src/<platform>/recast-llvm`;
its host build lives under the corresponding `build/recast-7a83dc9` directory.

### C cleanup and closures

C sources may use [Recast syntax](https://zfogg.github.io/recast/), which CMake
transforms into C before the compiler sees it. Include `<recast/recast.h>` and
write `defer(free(ptr));` to run cleanup when the enclosing block exits; multiple
defers run in reverse order. A local closure has the form
`closure(name, result_type, (parameters), (copy(value), ref(variable)), { ... });`.
It can be called by name inside its scope: `copy` captures the current value,
while `ref` refers to the original variable. These closures borrow their scope;
do not return them or retain them after that scope ends. The markers are not
standalone C semantics: always compile these files through the CMake build.

```sh
make
make test
make BUILD_TYPE=Release
make format
make format-check
```

`BUILD_DIR`, `JOBS`, `PREFIX` (or lowercase `prefix`), `DESTDIR`, `C_COMPILER`, `CXX_COMPILER`, and `CMAKE_ARGS`
customize the Makefile commands. For example, `C_COMPILER=gcc CXX_COMPILER=g++`
selects GCC. Direct CMake users can run `cmake --preset debug`,
`cmake --build --preset debug`, and `ctest --preset debug`. Presets also include
Release, RelWithDebInfo, MinSizeRel, shared-only, static-only, minimal,
ASan/UBSan, TSan and coverage configurations. Personal CMake presets belong in
the ignored `CMakeUserPresets.json`.

The default build produces `liblibgetmedia` and `liblibgetmedia-static`
targets, plus the `getmedia` executable. The CLI links statically when
available; `GETMEDIA_CLI_LINKAGE` can select `static` or `shared`.

The CLI downloads supported URLs and offers familiar media-inspection options:

```sh
getmedia URL    # download the best available format
getmedia -F URL # list available formats and IDs
getmedia -f 'bestvideo+bestaudio/best' -o "video.%(ext)s" URL
getmedia --json URL    # metadata as JSON, without downloading
getmedia --json-schema # JSON Schema for --json output
getmedia -g URL        # selected media URL
```

`-o` supports `%(title)s` and `%(ext)s`. Existing files are preserved unless
`--force-overwrites` is specified. `--allow-private-network` enables access to
trusted local addresses. For HLS, DASH, and direct URLs without an extension,
`%(ext)s` is based on the downloaded container (`mp4`, `ts`, or `bin` when
unknown), and must appear in the filename rather than a directory. Format IDs
are listed by `-F`. Format selection supports IDs, `best`, `bestvideo`,
`bestaudio`, `+` for combining tracks, and `/` for fallbacks. Separate-track
merging requires `GETMEDIA_ENABLE_FFMPEG=ON`; without it, the default is the
best combined format. The full yt-dlp selector and template syntax is not yet
supported.

`--json` (also `-j`) uses the JSON Schema 2020-12 document printed by
`--json-schema` (also `-J`).
Both commands pretty-print JSON using two-space indentation. For multiple URLs,
`--json` prints one JSON document per URL. It cannot be combined with `-F` or
`-g`.
Each format has an ID, URL, named `kind` (`unknown`, `muxed`, `video`, or
`audio`), and `protocol` (`direct`, `hls`, or `dash`). The output includes
title, description, MIME type, codecs, dimensions, and bitrate when available;
missing fields are omitted. Width and height are in pixels and bitrate is in
bits per second. The schema is generated from the same types as the output.
Use `getmedia --help` for all options. The media API is available in
`include/getmedia/`; see [the C guide](docs/c.md) and the binding READMEs. Python bindings live in `ffi/python`; set
`GETMEDIA_LIBRARY` to the shared library, then run `uv sync --locked` and
`uv run pytest`. Enable `GETMEDIA_BUILD_PYTHON=ON` for CTest integration.

## Supported sites

Public YouTube and YouTube Music watch, short, embed, and playlist URLs can be resolved using the YouTube
player API and the bundled yt-dlp EJS challenge solver. Progressive and
separate audio/video formats are exposed. Playlists are processed in order, and
`--json` emits a document for each entry. Account-only videos and DRM are not
supported.
YouTube changes its clients and player regularly, so availability can change.
The embedded QuickJS-NG runtime and challenge solver are required parts of the build.

For authenticated YouTube metadata, use your own Google Cloud OAuth client and
YouTube Data API v3 credentials:

```sh
getmedia --oauth-client /path/to/client.json --json 'https://www.youtube.com/watch?v=VIDEO_ID'
getmedia --oauth-client /path/to/client.json --oauth-forget
```

Enable the YouTube Data API v3 in your project, create a desktop OAuth client,
and download its JSON file. Web clients also work with a registered
`http://localhost:PORT/path` redirect. If the app is in testing mode, add your
Google account as a test user. The first run opens a browser for read-only
consent. Later runs automatically refresh the access token using your saved
refresh token. `--oauth-forget` removes that locally stored token.

Refresh tokens use Windows Credential Manager, macOS Keychain, or the Linux
Secret Service. If secure storage is locked or unavailable without interaction,
the CLI warns and keeps the authorization for the current session only; it does
not request a storage password. Google may request consent again if access is
revoked or expires. Keep your client JSON private. The Data API returns metadata,
not media download URLs, so authenticated downloads are not supported. Metadata
JSON omits `formats` when no formats are available.

Public PeerTube `/w/<id>` and
`/videos/watch/<id>` URLs use the instance's public video API to discover
metadata, direct files and HLS playlists. The existing generic extractor handles
direct media URLs and ordinary HTML media metadata. Authenticated, private and
DRM-protected video extraction is not supported. The build fetches
pinned yyjson source into the dependency cache for JSON parsing; offline builds
require that source to be cached. See the
[PeerTube API documentation](https://docs.joinpeertube.org/api-rest-reference/api/operations/getvideos.html).
See [the extractor interface](docs/extractors.md) for adding support for a site.

## Install and consume

`make && sudo make install` builds the project as the current user and installs
the selected libraries, public and generated headers, CLI, license, CMake
package, and pkg-config metadata without rebuilding as root. `PREFIX` (or
GNU-style `prefix`) overrides the installation prefix (defaulting to
`/opt/homebrew` on macOS when Homebrew is installed there, and `/usr/local`
otherwise); `DESTDIR` stages the installation under an alternate root
directory. For example, `make install PREFIX=/path/to/prefix` or
`make install DESTDIR=/tmp/stage PREFIX=/usr`.
`make uninstall PREFIX=/path/to/prefix` (with optional `DESTDIR`) removes the
files recorded by that build's install manifest after verifying they lie inside
the prefix. `make rebuild` removes the selected build directory and builds
again, retaining dependency caches.
From a separate CMake project use `find_package(libgetmedia CONFIG REQUIRED)`
and link `libgetmedia::static` or `libgetmedia::shared`. Set
`CMAKE_PREFIX_PATH` to the installation prefix. The C consumer in
`tests/cmake-consumer` demonstrates this approach. Set `PKG_CONFIG_PATH` to the
installed `lib/pkgconfig` directory for pkg-config consumers.

The Rust workspace in `ffi/rust` contains a low-level sys crate and a safe
media wrapper. Set `GETMEDIA_LIB_DIR` to the directory containing the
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
Pinned dependencies are fetched when missing and validated before reuse. `make
clean` removes the selected build directory and keeps the cache; `make
clean-deps` explicitly removes the entire dependency cache. Compiler caching
uses the shared cmake-utils launcher, preferring sccache to ccache.

Linker selection is handled per OS via `cmake-utils` (`wild -> mold -> lld -> gold -> ld`
on Linux, `mold -> lld -> ld-prime -> ld64 -> ld` on macOS, `lld -> ld -> link.exe` on Windows)
and respects an explicit `CMAKE_LINKER_TYPE` or `CMAKE_UTILS_LINKER`. `make cache-check` verifies compiler cache hits, including the media sources. sccache's
distributed ThinLTO backend caching requires compatible Clang and LLD, rather
than wild or mold. With those tools and an sccache supporting `--dtlto`, run
`make cache-link-check` to verify LLVM IR backend hits during a clean relink.
This caches link-time compilation, not the final linked binary.

`GETMEDIA_ENABLE_FFMPEG=ON` enables experimental local-file remuxing, track
merging and audio conversion through libavformat, libavcodec, libavutil and
libswresample. FFmpeg support is optional.
The remux and merge APIs require an explicit MP4, Matroska or WebM container
and copy tracks without transcoding. The conversion API decodes one audio track
to 16-bit PCM WAV, retaining its sample rate and channels. The FFmpeg build configuration
determines the dependency's licensing terms.

For demuxed packets or decoded video frames and audio sample blocks, the
pull-based `getmedia_reader` API in `getmedia/reader.h` supports direct, HLS,
DASH, and separate audio/video sources when `GETMEDIA_ENABLE_FFMPEG=ON`.
Items own their data until released and carry timestamps and format metadata.
See the [C guide](docs/c.md#pulling-packets-and-frames) for lifetime, seeking,
format-change, and cancellation rules. Python, Go, and Rust expose reader
interfaces with owned item data.

`getmedia_download_to_sink` delivers
ordered direct, HLS or DASH media bytes to a caller-provided callback without a
temporary file. The callback consumes each borrowed buffer before returning;
it can stop the operation with an error. The caller controls any rollback of
bytes already delivered.

Raplace is built once as a host executable in the Release dependency cache,
including its Cargo download cache. Set `RAPLACE_EXECUTABLE` to an existing
host binary to skip its Cargo bootstrap; `GETMEDIA_HOST_TARGET_DIR` and
`GETMEDIA_HOST_CARGO_HOME` override its cache locations. Use `make
cache-stats` to inspect compiler-cache statistics and `make cache-check` to
verify hits across clean builds. `make sanitize`, `make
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
