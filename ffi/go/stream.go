//go:build getmedia_experimental

package libgetmedia

/*
#cgo pkg-config: libgetmedia
#include <getmedia/stream.h>
#include <stdlib.h>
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
	s := &Stream{handle: handle, ctx: ctx}
	stop := context.AfterFunc(ctx, func() { _ = s.Close() })
	s.mu.Lock()
	if s.handle == nil {
		s.mu.Unlock()
		stop()
	} else {
		s.stop = stop
		s.mu.Unlock()
	}
	return s, nil
}

// Stream implements io.ReadCloser. A single Read may be active at a time;
// Close may run concurrently with Read.
type Stream struct {
	mu     sync.Mutex
	readMu sync.Mutex
	handle *C.getmedia_stream
	ctx    context.Context
	stop   func() bool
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
	C.getmedia_stream_retain(handle)
	s.mu.Unlock()
	defer C.getmedia_stream_release(handle)
	var n C.size_t
	result := C.getmedia_stream_read(handle, unsafe.Pointer(&p[0]), C.size_t(len(p)), &n)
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
		C.getmedia_stream_close(handle)
	}
	return nil
}
