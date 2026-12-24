# Design

The experimental C ABI separates media discovery, transfer, and optional local
media processing. A context manages the HTTP runtime; callers own stream and
media handles and release them using the public API. Bounded buffers and
parallelism limit transfer memory. The C headers document synchronization,
cancellation, and ownership requirements. Rust, Go, and Python bindings build
on the same native ABI.
