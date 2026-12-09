# cxx-template

A reusable C and C++ repository template, illustrated by a C prime-sieve
library, a C++ CLI, and Rust and Go bindings. The native library exposes a
small C ABI with explicit ownership and shared and static builds.

<!-- TEMPLATE_SETUP_START -->

## Create a project

1. Choose **Use this template** on [GitHub](https://github.com/zfogg/cxx-template),
   create your repository, and clone it with `git clone --recurse-submodules`.
2. Run `make setup`. It checks the toolchain, initializes submodules,
   bootstraps Raplace, and installs the local formatting hook.
3. Preview and initialize a clean checkout:

   ```sh
   make init PROJECT_NAME=my-project PROJECT_OWNER=my-account DRY_RUN=1
   make init PROJECT_NAME=my-project PROJECT_OWNER=my-account
   ```

   Review and commit the resulting changes. Initialization refuses a dirty
   checkout and a second initialization. `python3 scripts/init-project.py
   --help` lists options for a different repository name, description, version,
   C symbol prefix, library and CLI names, Rust package names, Go module and
   package, and omission of Rust, Go or Python bindings. Pass `PYTHON=python` to make
   on Windows if `python3` is unavailable. Existing user files are not replaced.
4. Build and test as described below. Configure GitHub Pages to use GitHub
   Actions in the new repository's settings when publishing documentation.

<!-- TEMPLATE_SETUP_END -->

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

The default build produces `libcxx-template` and `libcxx-template-static`
targets, plus the `cxx-template` executable. The CLI links statically when
available; `CXX_TEMPLATE_CLI_LINKAGE` can select `static` or `shared`.

```sh
cxx-template --nth 10   # 29
cxx-template --to-nth 5 # 2, 3, 5, 7, 11, one per line
cxx-template --version
```

Without arguments the CLI streams primes until interrupted or its output pipe
closes. The public API lives in `include/cxx-template/lib.h`. Iterator contexts
are independently owned, and callers synchronize concurrent access to the
same context. `cxx_template_iterator_destroy` releases a context; output
buffers remain caller-owned. See [the C guide](docs/c.md) for the algorithm and
memory limits.

For a bounded stream, C callers can use `cxx_template_for_each_prime` with a
callback and context; returning zero stops traversal. Rust callers can use
`Primes::new()?.take(n).try_for_each(...)`, and Go callers can loop over
`Iterator.Next()` and close the iterator when finished. These approaches do not
collect the prime list. The CLI's `--to-nth` uses the C callback API.

The Python bindings in `ffi/python` are a separate uv project. Build the shared
library and set `CXX_TEMPLATE_LIBRARY` to its full path, then run `uv sync
--locked` and `uv run pytest` in that directory. `Primes` is a lazy iterator
and context manager; `nth(1001)` returns `7927`. The tests use pytest-xdist.
Enable `CXX_TEMPLATE_BUILD_PYTHON=ON` to add the `python-test` target and CTest
integration; it requires the shared library and uv.

## Install and consume

`make install PREFIX=/path/to/prefix` installs the selected libraries, public
and generated headers, CLI, license, CMake package, and pkg-config metadata.
`make uninstall PREFIX=/path/to/prefix` removes the files recorded by that
build's install manifest after verifying they lie inside the prefix. `make
rebuild` removes the selected build directory and builds again, retaining
dependency caches.
From a separate CMake project use `find_package(cxx-template CONFIG REQUIRED)`
and link `cxx-template::static` or `cxx-template::shared`. Set
`CMAKE_PREFIX_PATH` to the installation prefix. The C consumer in
`tests/cmake-consumer` demonstrates this approach. Set `PKG_CONFIG_PATH` to the
installed `lib/pkgconfig` directory for pkg-config consumers.

The Rust workspace in `ffi/rust` contains a low-level sys crate and a safe
iterator wrapper. Set `CXX_TEMPLATE_LIB_DIR` to the directory containing the
built native library before running `cargo test --workspace`; set
`CXX_TEMPLATE_LINK=shared` for shared linkage. Go uses cgo and pkg-config:
install the library, set `PKG_CONFIG_PATH`, and run `go test ./...` from
`ffi/go`. Shared libraries must also be discoverable by the platform loader.
CMake can enable the optional build-tree checks with
`-DCXX_TEMPLATE_BUILD_RUST=ON -DCXX_TEMPLATE_BUILD_GO=ON`; the corresponding
targets are `rust-test` and `go-test`. If a binding directory is intentionally
removed, leave its CMake option disabled.

## Documentation and caches

`make docs` builds and checks the C, C++, Rust, Go and Python site using Doxygen,
rustdoc, Golds and pdoc; `make docs-check`, `make docs-c`, `make docs-cxx`,
`make docs-rust`, `make docs-go`, and `make docs-python` expose individual targets. Documentation
tooling is locked with uv. The standalone equivalent is `cmake -S docs -B
build/docs` followed by `cmake --build build/docs --target docs`. Generated
pages go to `build/docs/site`; the intended hosted site is
<https://zfogg.github.io/cxx-template/>.

Downloaded dependencies and their build products live under
`.cmake-cache/<BuildType>/{src,build}/<platform>`; Docker and WSL insert their
distribution before the build type. The platform includes the target OS,
architecture and compiler, with separate sanitizer and musl variants.
Catch2 is pinned and its source checkout is validated before reuse. Set
`CXX_TEMPLATE_OFFLINE=ON` when the required source is already cached. `make
clean` removes the selected build directory and keeps the cache; `make
clean-deps` explicitly removes the entire dependency cache. Compiler caching
uses the shared cmake-utils launcher, preferring sccache to ccache.

Raplace is built once as a host executable in the Release dependency cache,
including its Cargo download cache. Set `RAPLACE_EXECUTABLE` to an existing
host binary to skip its Cargo bootstrap; `CXX_TEMPLATE_HOST_TARGET_DIR` and
`CXX_TEMPLATE_HOST_CARGO_HOME` override its cache locations. Use `make
cache-stats` to inspect compiler-cache statistics and `make cache-check` to
verify hits across clean builds. `make benchmark`, `make sanitize`, `make
coverage`, and `make release` run their respective local checks. See
[RELEASE.md](RELEASE.md) before tagging a release.

The Dockerfiles in `docker/` provide Ubuntu and Fedora development images.
For example, build with `docker build -f docker/Dockerfile.ubuntu -t
cxx-template-dev .` and run with `docker run --rm --user "$(id -u):$(id -g)"
-v "$PWD:/workspace" -w /workspace cxx-template-dev make test`. Using the
host UID and a mounted workspace keeps its `.cmake-cache` persistent and
avoids root-owned project files. Set `DEPENDENCY_CACHE_HOST_DISTRO` when
configuring CMake if automatic container distribution detection needs an override.

## License

The template is MIT licensed. See [LICENSE](LICENSE) and [NOTICE](NOTICE) for
the adapted documentation tools and third-party attribution.
