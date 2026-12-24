# Rust bindings

The binding exposes an owned client and bounded direct, HLS and DASH streams
implementing `std::io::Read`. Build and install the native SDK, set
`GETMEDIA_LIB_DIR` to its library directory,
and select `GETMEDIA_LINK=shared` or `static`. Static builds also require
pkg-config metadata for libcurl, libuv and libxml2. Dependency linking uses
the platform's normal library selection; set `GETMEDIA_STATIC_DEPENDENCIES=1`
to include pkg-config's private transitive dependencies when needed.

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
experimental interface is blocking. HLS supports unencrypted VOD media,
selected master playlists and live media playlists with a stable initialization
map and media sequence; DASH supports a single representation from a static
SegmentList or bounded timeline MPD. Manifest opening blocks. Generic HTML
discovery is available; public PeerTube watch pages are supported; asynchronous Rust APIs
remain to be implemented. `open_seekable_stream` implements `Read` and `Seek`
for direct URLs with a strong ETag and known length. `download_checkpoint_file`
maintains a resumable checkpoint for such URLs.

For local remuxing and video/audio track merging, build the native SDK with
`GETMEDIA_ENABLE_FFMPEG=ON` and enable the Rust `ffmpeg` feature. Use
`remux_file` or `merge_files`; both preserve the output on failure or cancellation.
`convert_audio_to_wav` decodes a local audio track to 16-bit PCM WAV.

Use `Client::open_reader(url, &ReaderOptions::default())` to iterate over owned packets, frames, and format events. A cancellation handle can wake a blocked read from another thread. FFmpeg must be enabled in the native build.
