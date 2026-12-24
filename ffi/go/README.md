# Go bindings

The HTTP stream API is available by default. Install the native SDK and set
`PKG_CONFIG_PATH` to its pkg-config directory.

```go
client, err := libgetmedia.NewClient(false)
if err != nil {
	return err
}
defer client.Close()
stream, err := client.Open(ctx, url, 0, 65536)
if err != nil {
	return err
}
defer stream.Close()
_, err = io.Copy(destination, stream)
return err
```

`OpenHLS` and `OpenDASH` open bounded segmented streams; `OpenDASH` accepts an
optional representation ID and returns one track. Fetching a manifest during
open is synchronous: its native timeout applies, and context cancellation is
observed when open returns. Once open, cancellation wakes blocked reads. Only
unencrypted VOD and live HLS with a stable initialization map and media sequence,
and static SegmentList or bounded timeline DASH are supported.

`Stream` implements `io.ReadCloser`, permits one reader at a time, and can be
closed concurrently with a read. Context cancellation closes the stream and
wakes pending reads. Local and private network destinations require an explicit
opt-in to `NewClient`. Generic HTML discovery is available; redirects and
other site-specific extractors are not yet supported; public PeerTube watch pages are supported.
The API is experimental and will evolve with the native SDK.

`OpenSeekable` provides `io.ReadSeekCloser` for a direct URL with a strong ETag
and known length. `DownloadCheckpointFile` maintains a resumable checkpoint.
For local remuxing and video/audio track merging, enable native FFmpeg support
and build Go with the `getmedia_ffmpeg` tag; use
`RemuxFile` or `MergeFiles`. `ConvertAudioToWAV` decodes a local audio track to
16-bit PCM WAV.

Run `go test -race ./...` against an installed SDK.

Use `client.OpenReader(ctx, url, DefaultReaderOptions())` and call `Next` until `io.EOF`. Returned items own their copied bytes; call `Close` when done. Canceling the context wakes a pending read. FFmpeg must be enabled in the native build.
