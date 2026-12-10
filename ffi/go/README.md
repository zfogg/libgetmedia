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

`Stream` implements `io.ReadCloser`, permits one reader at a time, and can be
closed concurrently with a read. Context cancellation closes the stream and
wakes pending reads. Local and private network destinations require an explicit
opt-in to `NewClient`. Redirects and website extraction are not yet supported.
The API is experimental and will evolve with the native SDK.

Run `go test -race -tags getmedia_experimental ./...` against an installed
experimental SDK. Without the build tag, the template prime example remains
available while the repository is migrated.
