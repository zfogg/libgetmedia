//go:build getmedia_experimental

package libgetmedia

/*
#cgo pkg-config: libgetmedia
#include <getmedia/download.h>
#include <stdint.h>
#include <stdlib.h>
extern int goGetmediaDownloadProgress(uint64_t, uintptr_t);
static int download_progress(uint64_t count, void *user) {
    return goGetmediaDownloadProgress(count, (uintptr_t)user);
}
static getmedia_stream_status download_file(getmedia_context *context,
    const char *url, const char *path, const getmedia_download_options *options,
    uintptr_t handle) {
    getmedia_download_options copy = *options;
    if (handle) { copy.progress = download_progress; copy.userdata = (void *)handle; }
    return getmedia_download_file(context, url, path, &copy);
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

// DownloadTransport selects the native direct, HLS or DASH transfer.
type DownloadTransport uint32

const (
	DownloadDirect DownloadTransport = iota
	DownloadHLS
	DownloadDASH
)

// DownloadOptions configures an atomic file download.
type DownloadOptions struct {
	Transport        DownloadTransport
	TimeoutMS        uint32
	Parallelism      uint32
	MaxSegmentBytes  uint64
	RepresentationID *string
	Progress         func(uint64) bool
}

// DefaultDownloadOptions returns the native default transfer settings.
func DefaultDownloadOptions() DownloadOptions {
	return DownloadOptions{Parallelism: 4, MaxSegmentBytes: 8 * 1024 * 1024}
}

type downloadProgressState struct {
	callback   func(uint64) bool
	panicValue any
	panicked   bool
}

// DownloadFile atomically replaces path on success. Progress runs synchronously
// and returns false to cancel. It must not call methods on this Client. Panics
// are resumed after native cleanup. URLs and paths must be UTF-8 without NUL.
func (c *Client) DownloadFile(url, path string, options DownloadOptions) error {
	if c == nil || url == "" || path == "" || !utf8.ValidString(url) || !utf8.ValidString(path) || strings.IndexByte(url, 0) >= 0 || strings.IndexByte(path, 0) >= 0 || options.Transport > DownloadDASH || options.MaxSegmentBytes > uint64(^uintptr(0)) {
		return errors.New("invalid download options")
	}
	if options.RepresentationID != nil && (options.Transport != DownloadDASH || !utf8.ValidString(*options.RepresentationID) || strings.IndexByte(*options.RepresentationID, 0) >= 0) {
		return errors.New("invalid DASH representation")
	}
	cURL, cPath := C.CString(url), C.CString(path)
	defer C.free(unsafe.Pointer(cURL))
	defer C.free(unsafe.Pointer(cPath))
	var raw C.getmedia_download_options
	C.getmedia_download_options_init(&raw)
	raw.transport = C.uint32_t(options.Transport)
	raw.timeout_ms = C.uint32_t(options.TimeoutMS)
	raw.parallelism = C.uint32_t(options.Parallelism)
	raw.max_segment_bytes = C.size_t(options.MaxSegmentBytes)
	if options.RepresentationID != nil {
		raw.representation_id = C.CString(*options.RepresentationID)
		defer C.free(unsafe.Pointer(raw.representation_id))
	}
	var state *downloadProgressState
	var handle cgo.Handle
	if options.Progress != nil {
		state = &downloadProgressState{callback: options.Progress}
		handle = cgo.NewHandle(state)
		defer handle.Delete()
	}
	c.mu.Lock()
	if c.handle == nil {
		c.mu.Unlock()
		return errors.New("client is closed")
	}
	status := C.download_file(c.handle, cURL, cPath, &raw, C.uintptr_t(handle))
	c.mu.Unlock()
	if state != nil && state.panicked {
		panic(state.panicValue)
	}
	return streamError(status)
}
