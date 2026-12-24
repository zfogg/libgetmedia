package libgetmedia

import (
	"context"
	"encoding/binary"
	"errors"
	"io"
	"net/http"
	"net/http/httptest"
	"testing"
)

func silentReaderWAV() []byte {
	body := make([]byte, 44+1600)
	copy(body[0:], "RIFF")
	binary.LittleEndian.PutUint32(body[4:], uint32(len(body)-8))
	copy(body[8:], "WAVEfmt ")
	binary.LittleEndian.PutUint32(body[16:], 16)
	binary.LittleEndian.PutUint16(body[20:], 1)
	binary.LittleEndian.PutUint16(body[22:], 1)
	binary.LittleEndian.PutUint32(body[24:], 8000)
	binary.LittleEndian.PutUint32(body[28:], 16000)
	binary.LittleEndian.PutUint16(body[32:], 2)
	binary.LittleEndian.PutUint16(body[34:], 16)
	copy(body[36:], "data")
	binary.LittleEndian.PutUint32(body[40:], 1600)
	return body
}

func TestReaderDecodesSilentAudio(t *testing.T) {
	body := silentReaderWAV()
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, _ *http.Request) { _, _ = w.Write(body) }))
	defer server.Close()
	client, err := NewClient(true)
	if err != nil {
		t.Fatal(err)
	}
	defer client.Close()
	opts := DefaultReaderOptions()
	opts.Video = ReaderDisabled
	opts.Audio = ReaderDecoded
	reader, err := client.OpenReader(context.Background(), server.URL+"/audio.wav", opts)
	if err != nil {
		var native *StreamError
		if errors.As(err, &native) && native.Status == 7 {
			t.Skip("FFmpeg reader unavailable")
		}
		t.Fatal(err)
	}
	defer reader.Close()
	var formats, samples int
	for {
		item, err := reader.Next()
		if err == io.EOF {
			break
		}
		if err != nil {
			t.Fatal(err)
		}
		switch item.Kind {
		case ReaderFormat:
			formats++
			if item.SampleRate != 8000 || item.Channels != 1 {
				t.Fatalf("unexpected format: %+v", item)
			}
		case ReaderAudioFrame:
			samples += int(item.Samples)
			if len(item.Planes) != 1 || len(item.Planes[0].Data) == 0 {
				t.Fatal("missing audio data")
			}
		}
	}
	if formats != 1 || samples != 800 {
		t.Fatalf("formats=%d samples=%d", formats, samples)
	}
}
