# Releases

Set the stable semantic version consistently in `VERSION`, the CMake project, `.raplace/project.toml`, and both Rust manifests. Run `make check`, `make docs`, and `make release`; inspect the ZIP and checksum in `dist/`. The packaging script checks versions, runs native and binding tests, and builds separate static and shared consumers from the extracted SDK. It refuses to replace a different local artifact.

Create and push an annotated `vX.Y.Z` tag only when ready to release. The release workflow invokes the pinned shared native release workflow with publication disabled, collects its six platform artifacts, then uses a single guarded publisher. The shared workflow's own publisher can replace assets, so this repository deliberately does not use it. Existing assets must have identical SHA-256 hashes; a mismatch stops publication. A partially uploaded draft can be resumed safely. Manual workflow dispatch with publication disabled validates without creating a release. Do not publish Rust or Go packages to external registries without separately configured authorization.

For the Go module in `ffi/go`, a Go module release additionally uses the subdirectory tag `ffi/go/vX.Y.Z` pointing at the same commit. This tag does not trigger the native `v*` release workflow. Follow Go's major-version module path rules for v2 and later.

The matrix is intended for Linux, macOS and Windows on x64 and ARM64. A successful local package proves only its own host; inspect the actual workflow run for each platform before claiming it was tested. Configure GitHub Actions permissions and Pages in the repository settings; see README for initialization.
