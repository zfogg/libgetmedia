# Built-in extractor interface

Built-in extractors live in `src/extractors/` and implement the internal
`gm_extractor` contract in `extractor.h`. This is a contributor interface, not
a stable public plugin ABI. Register each implementation in the ordered
`extractors` array in `src/media/extract.c`; more specific extractors go before
the generic HTML extractor, which is always last.

`match(source)` must be a side-effect-free URL check: return 1 for a candidate,
0 for a non-match, or -1 on an internal failure. Do not perform network I/O in
`match`. `extract(host, source, handled)` performs synchronous extraction and
sets `handled` to 1 only after recognizing a response. Returning OK with
`handled` set to 0 declines the URL and lets the next extractor try it. A
non-OK result stops extraction and the host discards any partial result. Never
emit fields before deciding that a response belongs to the extractor.

Use the supplied host callbacks rather than opening sockets directly:

- `fetch` follows the context's network policy and per-request timeout. It
  limits each response to one MiB. On success, free the returned buffer; on
  failure, initialize and retain no buffer.
- `fetch_limited` uses the same network policy with an explicit limit up to
  eight MiB, for large player pages and scripts. `youtube_post` is restricted
  by the host to the YouTube player endpoint and bounds its response and
  request body; it does not grant a script network access.
- `text` copies a borrowed UTF-8 title (`description` 0) or description (1).
- `format` copies a borrowed URL and transport. Use a `GETMEDIA_FORMAT_*` value,
  or -1 when the host should infer transport from the URL. The host resolves
  relative URLs, rejects non-HTTP schemes and credentials, deduplicates URLs,
  and caps the result at 64 formats. Destination policy is checked again when a
  format is fetched.
- `format_detail` additionally copies an optional format ID, MIME type, codecs,
  media kind, dimensions, and bitrate. Strings are borrowed only during the
  call; use zero or unknown for unavailable numeric values. IDs are limited to
  128 bytes, MIME types to 256 bytes, and codec descriptions to 1024 bytes.

Host and source pointers are borrowed for the duration of the call. Do not
retain them or invoke callbacks after returning. Only query public or explicitly
authorized endpoints. Keep service API requests scoped to the source origin and
do not bypass authentication or DRM. The YouTube extractor is an exception to
the general rule against downloaded code: it uses the pinned yt-dlp EJS solver
to process YouTube's player JavaScript inside a capability-restricted QuickJS-NG
runtime. No filesystem, network, process, or native module APIs are exposed to
the script. One worker executes at a time, with a 256 MiB engine memory limit,
an 8 MiB script stack limit, and a cooperative 45-second interrupt deadline;
these are in-process safeguards, not an operating-system security boundary.
Account
for malformed, oversized and unrecognized responses without exposing partial
metadata. The PeerTube extractor demonstrates the contract; the generic
extractor demonstrates deterministic fallback.

Add deterministic local HTTP fixtures in `tests/integration/http_transport.py`
and assertions in `tests/integration/public_stream.c`. Cover matching,
non-matching and fallback URLs, metadata and format normalization, malformed
responses, limits, and the default private-network policy. Run the native
integration test and the relevant build, binding, formatting and docs checks.
