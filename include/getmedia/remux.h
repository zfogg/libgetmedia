#ifndef GETMEDIA_EXPERIMENTAL_REMUX_H
#define GETMEDIA_EXPERIMENTAL_REMUX_H

#include <getmedia/stream.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Called on the calling thread after each copied packet. Return zero to cancel.
 * Foreign exceptions and panics must not unwind through the callback. */
typedef int (*getmedia_remux_progress_fn)(uint64_t packets, void *userdata);

/* Stream-copy a local UTF-8 file to an explicit container: "mp4", "matroska"
 * or "webm". No codecs are transcoded. Unsupported streams or codec/container
 * combinations return UNSUPPORTED. Input is read through a restricted local
 * file handle; demuxer access to other URLs is denied. Writes a temporary file
 * beside output and replaces output only after success. This blocking API is
 * experimental and available only with GETMEDIA_ENABLE_FFMPEG. */
GETMEDIA_EXPORT getmedia_stream_status getmedia_remux_file(
    const char *input, const char *output, const char *container,
    getmedia_remux_progress_fn progress, void *userdata);

/* Stream-copy local video and audio inputs into one container. The same local
 * input restrictions, atomic output and cancellation rules as remux apply.
 * Packets are merged in timestamp order with at most one packet buffered per
 * input; inputs without usable timestamps are unsupported. */
GETMEDIA_EXPORT getmedia_stream_status getmedia_merge_files(
    const char *video_input, const char *audio_input, const char *output,
    const char *container, getmedia_remux_progress_fn progress, void *userdata);

#ifdef __cplusplus
}
#endif
#endif
