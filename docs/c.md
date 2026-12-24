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

## Pulling packets and frames

Include `getmedia/reader.h` and initialize `getmedia_reader_options`. Select
`GETMEDIA_READER_ENCODED`, `GETMEDIA_READER_DECODED`, or
`GETMEDIA_READER_DISABLED` independently for audio and video. Open a selected
transport URL with `getmedia_reader_open`, or pass indexes from a media snapshot
to `getmedia_reader_open_media`. Use the same index for both tracks when the
format contains both; use `GETMEDIA_READER_NO_TRACK` to omit a track. Set
`audio_url` when the tracks come from separate URLs.

Call `getmedia_reader_next` until it returns `GETMEDIA_STREAM_EOF`. Format
items describe a track before its packets or frames and when decoded format
changes. Each returned item owns its views until `getmedia_item_release`, even
after the reader and context close. Packet bytes use plane zero. Frame planes
include byte lengths and signed strides; negative video strides point to the
first logical row. Audio frames contain blocks of samples in the named sample
format and channel layout. Timestamps are microseconds, with explicit validity
flags. Separate sources are interleaved by their available DTS or PTS; missing
timestamps prevent interleaving and return `UNSUPPORTED`.

Only one caller may read a reader at a time. `getmedia_reader_cancel` may run
concurrently with `next` and wakes blocked reads; serialize `close` against
both. FFmpeg support must be enabled at build time. Direct sources with strong
ETags and valid range support are seekable; other sources are non-seekable and
containers requiring unavailable seeks fail. HLS and DASH inherit the
limitations documented in `getmedia/stream.h`, including no encrypted media.
