package libgetmedia

/*
#cgo pkg-config: libgetmedia
#include <getmedia/reader.h>
#include <stdlib.h>
*/
import "C"

import (
	"context"
	"errors"
	"io"
	"strings"
	"sync"
	"unsafe"
)

type ReaderMode uint32

const (
	ReaderDisabled ReaderMode = iota
	ReaderEncoded
	ReaderDecoded
)

type ReaderOptions struct {
	Transport              DownloadTransport
	Video, Audio           ReaderMode
	TimeoutMS, Parallelism uint32
	MaxSegmentBytes        uint64
	RepresentationID       string
	AudioURL               string
	AudioTransport         DownloadTransport
	AudioRepresentationID  string
	VideoTrack, AudioTrack int32
}

// DefaultReaderOptions returns bounded defaults for both encoded tracks.
func DefaultReaderOptions() ReaderOptions {
	return ReaderOptions{Video: ReaderEncoded, Audio: ReaderEncoded, TimeoutMS: 30000, Parallelism: 2, MaxSegmentBytes: 4 * 1024 * 1024, VideoTrack: -1, AudioTrack: -1}
}

// ReaderItemKind identifies a format event, packet or decoded frame.
type ReaderItemKind uint32

const (
	ReaderFormat ReaderItemKind = 1 + iota
	ReaderPacket
	ReaderVideoFrame
	ReaderAudioFrame
)

type ReaderPlane struct {
	Data   []byte
	Stride int
}

type ReaderItem struct {
	Kind                                         ReaderItemKind
	MediaKind, TrackIndex, SourceIndex           uint32
	PTSUS, DTSUS, DurationUS                     int64
	HasPTS, HasDTS, HasDuration, Keyframe        bool
	Width, Height, SampleRate, Channels, Samples uint32
	Codec, Format, ChannelLayout                 string
	CodecExtra                                   []byte
	Planes                                       []ReaderPlane
}

// Reader owns a single-consumer media reader. Items returned by Next own copies.
type Reader struct {
	mu     sync.Mutex
	readMu sync.Mutex
	handle *C.getmedia_reader
	done   chan struct{}
	once   sync.Once
	ctx    context.Context
}

// OpenReader opens selected media URLs. Canceling ctx wakes a blocked Next.
func (c *Client) OpenReader(ctx context.Context, url string, options ReaderOptions) (*Reader, error) {
	if c == nil || ctx == nil || url == "" || strings.IndexByte(url, 0) >= 0 ||
		strings.IndexByte(options.AudioURL, 0) >= 0 || strings.IndexByte(options.RepresentationID, 0) >= 0 || strings.IndexByte(options.AudioRepresentationID, 0) >= 0 {
		return nil, errors.New("invalid reader options")
	}
	if options.MaxSegmentBytes > uint64(^uintptr(0)) {
		return nil, errors.New("segment limit exceeds platform size")
	}
	if err := ctx.Err(); err != nil {
		return nil, err
	}
	rawURL := C.CString(url)
	defer C.free(unsafe.Pointer(rawURL))
	var raw C.getmedia_reader_options
	C.getmedia_reader_options_init(&raw)
	raw.transport = C.uint32_t(options.Transport)
	raw.video, raw.audio = C.uint32_t(options.Video), C.uint32_t(options.Audio)
	raw.timeout_ms, raw.parallelism = C.uint32_t(options.TimeoutMS), C.uint32_t(options.Parallelism)
	raw.max_segment_bytes = C.size_t(options.MaxSegmentBytes)
	raw.audio_transport = C.uint32_t(options.AudioTransport)
	raw.video_track, raw.audio_track = C.int32_t(options.VideoTrack), C.int32_t(options.AudioTrack)
	if options.RepresentationID != "" {
		raw.representation_id = C.CString(options.RepresentationID)
		defer C.free(unsafe.Pointer(raw.representation_id))
	}
	if options.AudioURL != "" {
		raw.audio_url = C.CString(options.AudioURL)
		defer C.free(unsafe.Pointer(raw.audio_url))
	}
	if options.AudioRepresentationID != "" {
		raw.audio_representation_id = C.CString(options.AudioRepresentationID)
		defer C.free(unsafe.Pointer(raw.audio_representation_id))
	}
	var handle *C.getmedia_reader
	c.mu.Lock()
	if c.handle == nil {
		c.mu.Unlock()
		return nil, errors.New("client is closed")
	}
	status := C.getmedia_reader_open(c.handle, rawURL, &raw, &handle)
	c.mu.Unlock()
	if err := streamError(status); err != nil {
		return nil, err
	}
	r := &Reader{handle: handle, done: make(chan struct{}), ctx: ctx}
	go func() {
		select {
		case <-ctx.Done():
			r.Cancel()
		case <-r.done:
		}
	}()
	return r, nil
}

// Cancel wakes an in-progress Next. Close must still be called.
func (r *Reader) Cancel() {
	if r == nil {
		return
	}
	r.mu.Lock()
	defer r.mu.Unlock()
	if r.handle != nil {
		C.getmedia_reader_cancel(r.handle)
	}
}

// Close cancels and releases the reader after any active Next returns.
func (r *Reader) Close() error {
	if r == nil {
		return nil
	}
	r.once.Do(func() { close(r.done) })
	r.Cancel()
	r.readMu.Lock()
	defer r.readMu.Unlock()
	r.mu.Lock()
	handle := r.handle
	r.handle = nil
	r.mu.Unlock()
	if handle != nil {
		C.getmedia_reader_close(handle)
	}
	return nil
}

func readerString(value *C.char) string {
	if value == nil {
		return ""
	}
	return C.GoString(value)
}

// Next returns the next format event, encoded packet, or decoded frame.
func (r *Reader) Next() (*ReaderItem, error) {
	if r == nil {
		return nil, errors.New("nil reader")
	}
	r.readMu.Lock()
	defer r.readMu.Unlock()
	r.mu.Lock()
	handle := r.handle
	r.mu.Unlock()
	if handle == nil {
		return nil, errors.New("reader is closed")
	}
	var raw *C.getmedia_item
	status := C.getmedia_reader_next(handle, &raw)
	if status == C.GETMEDIA_STREAM_EOF {
		return nil, io.EOF
	}
	if err := streamError(status); err != nil {
		if r.ctx.Err() != nil {
			return nil, r.ctx.Err()
		}
		return nil, err
	}
	defer C.getmedia_item_release(raw)
	var info C.getmedia_item_info
	info.struct_size = C.uint32_t(C.sizeof_getmedia_item_info)
	if err := streamError(C.getmedia_item_get_info(raw, &info)); err != nil {
		return nil, err
	}
	item := &ReaderItem{Kind: ReaderItemKind(info.kind), MediaKind: uint32(info.media_kind), TrackIndex: uint32(info.track_index), SourceIndex: uint32(info.source_index), PTSUS: int64(info.pts_us), DTSUS: int64(info.dts_us), DurationUS: int64(info.duration_us), HasPTS: info.has_pts != 0, HasDTS: info.has_dts != 0, HasDuration: info.has_duration != 0, Keyframe: info.keyframe != 0, Width: uint32(info.width), Height: uint32(info.height), SampleRate: uint32(info.sample_rate), Channels: uint32(info.channels), Samples: uint32(info.samples), Codec: readerString(info.codec), Format: readerString(info.format), ChannelLayout: readerString(info.channel_layout)}
	if uint64(info.codec_extra_size) > 0x7fffffff {
		return nil, errors.New("codec data too large")
	}
	if info.codec_extra_size > 0 {
		item.CodecExtra = C.GoBytes(unsafe.Pointer(info.codec_extra), C.int(info.codec_extra_size))
	}
	for i := uint32(0); i < uint32(info.plane_count); i++ {
		var size C.size_t
		var stride C.int
		p := C.getmedia_item_plane(raw, C.uint32_t(i), &size, &stride)
		if p == nil || uint64(size) > 0x7fffffff {
			return nil, errors.New("unsupported or oversized plane")
		}
		plane := ReaderPlane{Stride: int(stride)}
		if stride < 0 {
			row := int(-stride)
			count := int(size) / row
			plane.Data = make([]byte, 0, int(size))
			for j := 0; j < count; j++ {
				plane.Data = append(plane.Data, C.GoBytes(unsafe.Add(unsafe.Pointer(p), -j*row), C.int(row))...)
			}
			plane.Stride = row
		} else {
			plane.Data = C.GoBytes(unsafe.Pointer(p), C.int(size))
		}
		item.Planes = append(item.Planes, plane)
	}
	return item, nil
}
