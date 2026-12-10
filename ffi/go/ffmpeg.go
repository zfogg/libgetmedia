//go:build getmedia_experimental && getmedia_ffmpeg

package libgetmedia

/*
#cgo pkg-config: libgetmedia
#include <getmedia/remux.h>
#include <stdlib.h>
extern int goGetmediaDownloadProgress(uint64_t, uintptr_t);
static int ffmpeg_progress(uint64_t count, void *user) {
    return goGetmediaDownloadProgress(count, (uintptr_t)user);
}
static getmedia_stream_status run_ffmpeg(const char *input, const char *audio,
    const char *output, const char *container, uintptr_t handle) {
    getmedia_remux_progress_fn progress = handle ? ffmpeg_progress : NULL;
    void *user = (void *)handle;
    if (audio) return getmedia_merge_files(input, audio, output, container, progress, user);
    return getmedia_remux_file(input, output, container, progress, user);
}
*/
import "C"

import (
	"errors"
	"runtime/cgo"
	"strings"
	"unicode/utf8"
	"unsafe"
)

// RemuxFile copies a local file into a new container without transcoding.
// Progress runs synchronously, can cancel by returning false, and may panic.
func RemuxFile(input, output, container string, progress func(uint64) bool) error {
	return runFFmpeg(input, "", output, container, progress)
}

// MergeFiles atomically merges video and audio tracks from two local files.
func MergeFiles(video, audio, output, container string, progress func(uint64) bool) error {
	if audio == "" {
		return errors.New("empty audio path")
	}
	return runFFmpeg(video, audio, output, container, progress)
}

func runFFmpeg(input, audio, output, container string, progress func(uint64) bool) error {
	for _, value := range []string{input, output, container} {
		if value == "" || !utf8.ValidString(value) || strings.IndexByte(value, 0) >= 0 {
			return errors.New("invalid FFmpeg argument")
		}
	}
	if !utf8.ValidString(audio) || strings.IndexByte(audio, 0) >= 0 {
		return errors.New("invalid audio path")
	}
	cInput, cOutput, cContainer := C.CString(input), C.CString(output), C.CString(container)
	defer C.free(unsafe.Pointer(cInput))
	defer C.free(unsafe.Pointer(cOutput))
	defer C.free(unsafe.Pointer(cContainer))
	var cAudio *C.char
	if audio != "" {
		cAudio = C.CString(audio)
		defer C.free(unsafe.Pointer(cAudio))
	}
	var state *downloadProgressState
	var handle cgo.Handle
	if progress != nil {
		state = &downloadProgressState{callback: progress}
		handle = cgo.NewHandle(state)
		defer handle.Delete()
	}
	status := C.run_ffmpeg(cInput, cAudio, cOutput, cContainer, C.uintptr_t(handle))
	if state != nil && state.panicked {
		panic(state.panicValue)
	}
	return streamError(status)
}
