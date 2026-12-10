# Python bindings

The experimental `Client` and `Stream` support direct HTTP(S) URLs when the
native library is built with `GETMEDIA_EXPERIMENTAL_HTTP=ON`. The API remains
under development and supports generic HTML discovery, not website-specific extraction.

`client.extract(url)` returns a detached immutable `Media` snapshot for direct
media URLs and basic HTML Open Graph or video/audio source tags. Extraction is
blocking and bounded to a 1 MiB HTML response; unavailable fields are `None`.

```python
from getmedia import Client

with Client() as client, client.open_stream("https://example.com/video.mp4") as stream:
    while chunk := stream.read(65536):
        consume(chunk)
```

An async context and iteration interface is also available:

```python
async with Client() as client:
    async with client.open_stream(url) as stream:
        async for chunk in stream:
            await consume(chunk)
```

Async reads run off the event loop. Cancelling a pending `aread()` closes the
stream and waits for its native read to finish. Only one read may be active per
stream. Streams and clients should be closed explicitly or with context
managers. The default network policy rejects local and private destinations;
`Client(allow_private_network=True)` is intended for trusted applications.
HTTP redirects are not yet supported. Failures raise `StreamError`, whose
`status` is the native status code.

`client.open_hls_stream(playlist_url)` synchronously fetches an unencrypted VOD
media playlist and returns an ordered stream with bounded parallel segment
fetching. A master playlist selects its highest-bandwidth variant without
separate audio/video groups. Live playlists require media sequence numbers and
a stable initialization map. Encrypted and discontinuous playlists are unsupported.
`client.open_dash_stream(mpd_url, representation_id="video")` opens one
representation from a static MPD with explicit `SegmentList` URLs or bounded
`SegmentTemplate` timelines. Ranges, open-ended timelines, encryption, live
MPDs are not yet supported.

`client.download(url, path, transport=FormatTransport.DIRECT)` writes through a
temporary file and replaces the destination only on success. An optional
`progress(bytes_written)` callback can return `False` to cancel; it runs on the
calling thread and must not reenter the client. HLS and DASH transports use the
same bounded segmented streams described above. `download_checkpoint_file`
maintains a resumable direct download when the server supplies a strong ETag and
known length. `open_seekable_stream` supports byte seeks under the same conditions.

When the native library is built with `GETMEDIA_ENABLE_FFMPEG=ON`, `remux_file`
and `merge_files` operate on local files and replace the output only on success.
They copy streams without transcoding. `convert_audio_to_wav` decodes a local
audio track to 16-bit PCM WAV while retaining its sample rate and channels.

The template's prime example is still present while the project is migrated:

Build the native shared library, then set `GETMEDIA_LIBRARY` to its full
path. On Windows, if its dependent DLLs are in other directories, list those
directories in `GETMEDIA_DLL_DIRS`, separated by semicolons. Run `uv sync --locked` to install the project and its test dependencies,
then `uv run pytest` to run the test with two pytest-xdist workers.

```python
from itertools import islice
from getmedia import Primes, nth

assert nth(1001) == 7927
with Primes() as primes:
    for prime in islice(primes, 10):
        print(prime)
```

`Primes` obtains each value on demand. Its context manager closes the native
iterator even if iteration stops early. Without a context manager, call `close`
when finished. `nth` and `Primes` raise `NativeError` for native errors.
