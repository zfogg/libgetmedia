# Design and reference inventory

The repository is `zfogg/libgetmedia`. The CMake project is `libgetmedia`, the CLI is `getmedia`, and the library artifact is `getmedia`. The Rust packages are `libgetmedia` and `libgetmedia-sys`. The build targets are `liblibgetmedia` and `liblibgetmedia-static`, with installed aliases `libgetmedia::shared` and `libgetmedia::static`. The public header is `include/libgetmedia/lib.h`, the C symbol prefix is `getmedia_`, and the macro prefix is `GETMEDIA_`. The Go module is `github.com/zfogg/libgetmedia/ffi/go` and the Pages URL is `https://zfogg.github.io/libgetmedia/`.

This repository is in development. The C ABI owns iterator storage and exposes
explicit create/destroy operations; consumers own output buffers. Each iterator
contains a fixed 32 KiB segment. Each segment constructs a temporary sieve up
to the square root of its upper bound. This bounds storage by O(segment size +
sqrt(high)) rather than storing all previous primes, at the cost of recomputing
the base sieve. Near the uint64 limit the base allocation can be impractically
large and the API reports allocation failure.

Reference work inspected so far:

- `cmake-utils/CacheLauncher.cmake` and `CxxApi.cmake`: compiler caching and
  explicit visibility/export assertions. Pinned at `8b395af3979a49fa1ae86c68cf507d17515c115f`.
- `raplace/README.md`, `docs/config-file-reference.md`,
  `docs/template-language-reference.md`, and `cmake/Raplace.cmake`: host
  bootstrap and render integration. Pinned at `276235a8ae72070a5c273c96531701fba989565d`.
  Git state is computed on every render because watch patterns alone cannot
  reliably cover dirty files and Git metadata across worktrees.
- `crosswinds/.github/workflows/ci.yml`: format-before-test effective revision.
- `ascii-chat/dprint.json`, `scripts/install-git-hooks.sh`: formatting and hook conventions.
- `pre-commit/README.md`: staged-file formatting without losing unstaged edits.
- `gotel/.github/workflows/docs.yml`, `sequel/docs/CMakeLists.txt`: Pages and
  standalone documentation orchestration.
- `cxx-github-release-action/.github/workflows/release.yml` at
  `dd9451c52e29c61af33f0146d2743958e93ab1cb`: six native build jobs and one ZIP
  per job. Its publisher can overwrite an existing asset, so this template
  disables that publisher and validates existing checksums before uploading.
- `libplatform`, `libflags`, `recast`, `zdirstat`, `spaniel`, and libgetmedia
  issue 2: dependency, API, release, tooling and overall architecture context.

Pin and review upstream changes before updating shared infrastructure.

Submodule revisions are recorded by Git as gitlinks. Initialize them with
`git submodule update --init --recursive` after cloning.
