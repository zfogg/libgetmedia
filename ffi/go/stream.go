//go:build getmedia_experimental

package libgetmedia

/*
#cgo pkg-config: libgetmedia
#include <getmedia/stream.h>
#include <stdlib.h>
static void stream_retain(void *p, int segmented) {
    if (segmented) getmedia_hls_stream_retain((getmedia_hls_stream *)p);
    else getmedia_stream_retain((getmedia_stream *)p);
}
static void stream_release(void *p, int segmented) {
    if (segmented) getmedia_hls_stream_release((getmedia_hls_stream *)p);
    else getmedia_stream_release((getmedia_stream *)p);
}
static void stream_close(void *p, int segmented) {
    if (segmented) getmedia_hls_stream_close((getmedia_hls_stream *)p);
    else getmedia_stream_close((getmedia_stream *)p);
}
static getmedia_stream_status stream_read(void *p, int segmented, void *buffer, size_t size, size_t *count) {
    if (segmented) return getmedia_hls_stream_read((getmedia_hls_stream *)p, buffer, size, count);
    return getmedia_stream_read((getmedia_stream *)p, buffer, size, count);
}
*/
import "C"

import (
	"context"
	"errors"
	"fmt"
	"io"
	"strings"
	"sync"
	"unsafe"
)

// StreamError reports a native stream status.
type StreamError struct{ Status int }

func (e *StreamError) Error() string { return fmt.Sprintf("getmedia stream status %d", e.Status) }

func streamError(status C.getmedia_stream_status) error {
	if status == C.GETMEDIA_STREAM_OK {
		return nil
	}
	return &StreamError{Status: int(status)}
}

// Client owns a native runtime. Close it when all new operations have been submitted.
type Client struct {
	mu     sync.Mutex
	handle *C.getmedia_context
}

// NewClient creates a runtime. Private addresses are denied unless explicitly enabled.
func NewClient(allowPrivateNetwork bool) (*Client, error) {
	var options C.getmedia_context_options
	C.getmedia_context_options_init(&options)
	if allowPrivateNetwork {
		options.allow_private_network = 1
	}
	var handle *C.getmedia_context
	if err := streamError(C.getmedia_context_create(&options, &handle)); err != nil {
		return nil, err
	}
	return &Client{handle: handle}, nil
}

// Close cancels active operations and waits for the runtime to drain.
func (c *Client) Close() error {
	if c == nil {
		return nil
	}
	c.mu.Lock()
	handle := c.handle
	c.handle = nil
	c.mu.Unlock()
	if handle != nil {
		C.getmedia_context_close(handle)
	}
	return nil
}

// Open returns a bounded pull stream; cancelling ctx closes it and wakes reads.
// timeoutMS of zero means no native transfer timeout. bufferSize must be >= 16384.
func (c *Client) Open(ctx context.Context, url string, timeoutMS uint32, bufferSize int) (*Stream, error) {
	if c == nil || ctx == nil || url == "" || strings.IndexByte(url, 0) >= 0 || bufferSize < 16384 {
		return nil, errors.New("invalid stream options")
	}
	if err := ctx.Err(); err != nil {
		return nil, err
	}
	cURL := C.CString(url)
	defer C.free(unsafe.Pointer(cURL))
	var handle *C.getmedia_stream
	c.mu.Lock()
	if c.handle == nil {
		c.mu.Unlock()
		return nil, errors.New("client is closed")
	}
	err := streamError(C.getmedia_stream_open_url(c.handle, cURL, C.uint32_t(timeoutMS), C.size_t(bufferSize), &handle))
	c.mu.Unlock()
	if err != nil {
		return nil, err
	}
	return newStream(ctx, unsafe.Pointer(handle), false)
}

func newStream(ctx context.Context, handle unsafe.Pointer, segmented bool) (*Stream, error) {
	s := &Stream{handle: handle, ctx: ctx, segmented: segmented}
	stop := context.AfterFunc(ctx, func() { _ = s.Close() })
	s.mu.Lock()
	if s.handle == nil {
		s.mu.Unlock()
		stop()
	} else {
		s.stop = stop
		s.mu.Unlock()
	}
	if err := ctx.Err(); err != nil {
		_ = s.Close()
		return nil, err
	}
	return s, nil
}

// OpenHLS fetches an unencrypted VOD media playlist and opens an ordered stream.
// Playlist fetching is synchronous and uses timeoutMS; cancellation takes effect
// after the native open returns. Separate audio/video groups are unsupported.
func (c *Client) OpenHLS(ctx context.Context, url string, timeoutMS uint32, parallelism int, maxSegmentBytes int) (*Stream, error) {
	return c.openSegmented(ctx, url, nil, timeoutMS, parallelism, maxSegmentBytes, false)
}

// OpenDASH opens one representation from a static SegmentList MPD. A nil ID
// chooses the first representation. It does not mux audio and video.
func (c *Client) OpenDASH(ctx context.Context, url string, representationID *string, timeoutMS uint32, parallelism int, maxSegmentBytes int) (*Stream, error) {
	return c.openSegmented(ctx, url, representationID, timeoutMS, parallelism, maxSegmentBytes, true)
}

func (c *Client) openSegmented(ctx context.Context, url string, representationID *string, timeoutMS uint32, parallelism int, maxSegmentBytes int, dash bool) (*Stream, error) {
	if c == nil || ctx == nil || url == "" || strings.IndexByte(url, 0) >= 0 || parallelism < 1 || parallelism > 32 || maxSegmentBytes < 1 || (representationID != nil && strings.IndexByte(*representationID, 0) >= 0) {
		return nil, errors.New("invalid stream options")
	}
	if err := ctx.Err(); err != nil {
		return nil, err
	}
	cURL := C.CString(url)
	defer C.free(unsafe.Pointer(cURL))
	var id *C.char
	if representationID != nil {
		id = C.CString(*representationID)
		defer C.free(unsafe.Pointer(id))
	}
	var handle *C.getmedia_hls_stream
	c.mu.Lock()
	if c.handle == nil {
		c.mu.Unlock()
		return nil, errors.New("client is closed")
	}
	var status C.getmedia_stream_status
	if dash {
		status = C.getmedia_dash_stream_open_url(c.handle, cURL, id, C.uint32_t(timeoutMS), C.uint32_t(parallelism), C.size_t(maxSegmentBytes), &handle)
	} else {
		status = C.getmedia_hls_stream_open_url(c.handle, cURL, C.uint32_t(timeoutMS), C.uint32_t(parallelism), C.size_t(maxSegmentBytes), &handle)
	}
	c.mu.Unlock()
	if err := streamError(status); err != nil {
		if cancelled := ctx.Err(); cancelled != nil {
			return nil, cancelled
		}
		return nil, err
	}
	return newStream(ctx, unsafe.Pointer(handle), true)
}

// Stream implements io.ReadCloser. A single Read may be active at a time;
// Close may run concurrently with Read.
type Stream struct {
	mu        sync.Mutex
	readMu    sync.Mutex
	handle    unsafe.Pointer
	segmented bool
	ctx       context.Context
	stop      func() bool
}

func (s *Stream) Read(p []byte) (int, error) {
	if len(p) == 0 {
		return 0, nil
	}
	if s == nil {
		return 0, errors.New("stream is closed")
	}
	if !s.readMu.TryLock() {
		return 0, errors.New("concurrent stream reads are unsupported")
	}
	defer s.readMu.Unlock()
	s.mu.Lock()
	handle := s.handle
	if handle == nil {
		s.mu.Unlock()
		if err := s.ctx.Err(); err != nil {
			return 0, err
		}
		return 0, errors.New("stream is closed")
	}
	segmented := C.int(0)
	if s.segmented {
		segmented = 1
	}
	C.stream_retain(handle, segmented)
	s.mu.Unlock()
	defer C.stream_release(handle, segmented)
	var n C.size_t
	result := C.stream_read(handle, segmented, unsafe.Pointer(&p[0]), C.size_t(len(p)), &n)
	if result == C.GETMEDIA_STREAM_EOF {
		return 0, io.EOF
	}
	if result != C.GETMEDIA_STREAM_OK {
		if err := s.ctx.Err(); err != nil {
			return int(n), err
		}
		return int(n), streamError(result)
	}
	return int(n), nil
}

func (s *Stream) Close() error {
	if s == nil {
		return nil
	}
	s.mu.Lock()
	handle := s.handle
	s.handle = nil
	stop := s.stop
	s.stop = nil
	s.mu.Unlock()
	if stop != nil {
		stop()
	}
	if handle != nil {
		segmented := C.int(0)
		if s.segmented {
			segmented = 1
		}
		C.stream_close(handle, segmented)
	}
	return nil
}
