//go:build getmedia_experimental

package libgetmedia

/*
#cgo pkg-config: libgetmedia
#include <getmedia/stream.h>
#include <stdlib.h>
*/
import "C"

import (
	"errors"
	"io"
	"math"
	"strings"
	"sync"
	"unsafe"
)

// SeekableStream implements io.ReadSeekCloser for a range-capable resource.
// Calls serialize with Close; closing the client cancels blocked reads.
type SeekableStream struct {
	mu             sync.Mutex
	handle         *C.getmedia_seekable_stream
	size, position int64
}

// OpenSeekable opens a direct URL with a strong ETag and known size.
func (c *Client) OpenSeekable(url string, timeoutMS uint32, bufferSize int) (*SeekableStream, error) {
	if c == nil || url == "" || strings.IndexByte(url, 0) >= 0 || bufferSize < 16384 {
		return nil, errors.New("invalid stream options")
	}
	cURL := C.CString(url)
	defer C.free(unsafe.Pointer(cURL))
	var handle *C.getmedia_seekable_stream
	c.mu.Lock()
	if c.handle == nil {
		c.mu.Unlock()
		return nil, errors.New("client is closed")
	}
	status := C.getmedia_seekable_stream_open_url(c.handle, cURL, C.uint32_t(timeoutMS), C.size_t(bufferSize), &handle)
	c.mu.Unlock()
	if err := streamError(status); err != nil {
		return nil, err
	}
	size := uint64(C.getmedia_seekable_stream_size(handle))
	if size > math.MaxInt64 {
		C.getmedia_seekable_stream_close(handle)
		return nil, errors.New("resource exceeds Go seek range")
	}
	return &SeekableStream{handle: handle, size: int64(size)}, nil
}

func (s *SeekableStream) Read(p []byte) (int, error) {
	if s == nil {
		return 0, errors.New("stream is closed")
	}
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.handle == nil {
		return 0, errors.New("stream is closed")
	}
	if len(p) == 0 {
		return 0, nil
	}
	var count C.size_t
	status := C.getmedia_seekable_stream_read(s.handle, unsafe.Pointer(&p[0]), C.size_t(len(p)), &count)
	if status == C.GETMEDIA_STREAM_EOF {
		return 0, io.EOF
	}
	if err := streamError(status); err != nil {
		return 0, err
	}
	s.position += int64(count)
	return int(count), nil
}

func (s *SeekableStream) Seek(offset int64, whence int) (int64, error) {
	if s == nil {
		return 0, errors.New("stream is closed")
	}
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.handle == nil {
		return 0, errors.New("stream is closed")
	}
	var base int64
	switch whence {
	case io.SeekStart:
		base = 0
	case io.SeekCurrent:
		base = s.position
	case io.SeekEnd:
		base = s.size
	default:
		return 0, errors.New("invalid seek origin")
	}
	if offset < -base || offset > s.size-base {
		return 0, errors.New("seek out of bounds")
	}
	target := base + offset
	if err := streamError(C.getmedia_seekable_stream_seek(s.handle, C.uint64_t(target))); err != nil {
		return 0, err
	}
	s.position = target
	return target, nil
}

func (s *SeekableStream) Close() error {
	if s == nil {
		return nil
	}
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.handle != nil {
		C.getmedia_seekable_stream_close(s.handle)
		s.handle = nil
	}
	return nil
}
