# Go bindings

The experimental direct HTTP stream API requires a native SDK built with
`GETMEDIA_EXPERIMENTAL_HTTP=ON` and the `getmedia_experimental` Go build tag.
Install the SDK and set `PKG_CONFIG_PATH` to its pkg-config directory.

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
and build Go with both `getmedia_experimental` and `getmedia_ffmpeg` tags; use
`RemuxFile` or `MergeFiles`. `ConvertAudioToWAV` decodes a local audio track to
16-bit PCM WAV.

Run `go test -race -tags getmedia_experimental ./...` against an installed
experimental SDK. Without the build tag, the template prime example remains
available while the repository is migrated.
