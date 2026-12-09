# C++ integration

The `cxx-template` CLI is a C++23 consumer of the public C API. The header
provides `extern "C"` declarations and can be included directly from C++.
Manage each opaque iterator with RAII, using
`cxx_template_iterator_destroy` as the deleter. The CLI demonstrates this
pattern and supports `--nth`, `--to-nth`, `--help` and `--version`.

This section describes C++ use of the C library; it does not declare a separate
C++ library ABI.
