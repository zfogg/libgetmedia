# Contributing

Run `make setup`, `make format-check`, and `make test` before submitting changes.
Use `make format` to apply the pinned dprint plugins and native formatters.
The local hook formats the staged snapshot and preserves unstaged changes.

Keep public C ABI declarations and ownership rules in `include/cxx-template/`.
Implement native code under `src/`, keep tests deterministic, and add independent
consumer coverage for installation changes. Update the relevant documentation
and run `make docs` when changing public APIs or site infrastructure.
