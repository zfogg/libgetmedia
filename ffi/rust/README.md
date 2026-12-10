# Rust bindings

The `experimental-http` feature exposes an owned client and bounded direct,
HLS and DASH streams implementing `std::io::Read`. Build and install the native SDK with
`GETMEDIA_EXPERIMENTAL_HTTP=ON`, set `GETMEDIA_LIB_DIR` to its library directory,
and select `GETMEDIA_LINK=shared` or `static`. Static builds also require
pkg-config metadata for libcurl, libuv and libxml2.

```rust,no_run
use std::io;
use libgetmedia::Client;

# fn run() -> Result<(), Box<dyn std::error::Error>> {
let client = Client::new(false)?;
let mut stream = client.open_stream("https://example.com/video.mp4", 0, 65536)?;
io::copy(&mut stream, &mut io::sink())?;
# Ok(())
# }
```

Dropping a stream cancels it; dropping the client cancels and drains its active
streams. Private network access is disabled unless explicitly enabled. This
experimental interface is blocking. HLS supports unencrypted VOD media and
selected master playlists; DASH supports a single representation from a static
SegmentList or bounded timeline MPD. Manifest opening blocks, and asynchronous Rust APIs, website
extraction and track muxing remain to be implemented.
