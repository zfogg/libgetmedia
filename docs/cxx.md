# C++ integration

The C headers expose an `extern "C"` API and can be used from C++ applications.
Wrap context and stream handles with RAII deleters that call their respective
close functions. The CLI currently supports `--help` and `--version`.

The CLI accepts media URLs; run `getmedia --help` for format listing, JSON metadata, and download options.
