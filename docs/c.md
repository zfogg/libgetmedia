# C API

Create a context with `getmedia_context_create`, then use the extraction,
streaming, or download functions in `getmedia/media.h`, `getmedia/stream.h`,
and `getmedia/download.h`. Close streams and the context when finished.
Callbacks and their data are borrowed for each operation. Consult the public
headers for threading, ownership, and supported transport restrictions.

Enable `GETMEDIA_ENABLE_FFMPEG` for local remux, merge, and WAV conversion.
The always-available `getmedia_version()` returns a library-owned string.
For site support, see the [built-in extractor interface](extractors.md).

A successful `getmedia_extract_url` can return a playlist snapshot. Check
`getmedia_media_is_playlist`, then iterate `getmedia_media_entry_count` and
`getmedia_media_entry_url` in order. Each entry URL is borrowed from the
snapshot and can be passed to `getmedia_extract_url` to obtain its formats.
The playlist snapshot owns those URLs until `getmedia_media_release`; repeated
entries remain repeated, and an empty playlist has zero entries.
