# C API

Create a context with `getmedia_context_create`, then use the extraction,
streaming, or download functions in `getmedia/media.h`, `getmedia/stream.h`,
and `getmedia/download.h`. Close streams and the context when finished.
Callbacks and their data are borrowed for each operation. Consult the public
headers for threading, ownership, and supported transport restrictions.

Enable `GETMEDIA_ENABLE_FFMPEG` for local remux, merge, and WAV conversion.
The always-available `getmedia_version()` returns a library-owned string.
For site support, see the [built-in extractor interface](extractors.md).
