//go:build getmedia_experimental

package libgetmedia

import (
	"bytes"
	"context"
	"errors"
	"io"
	"net/http"
	"net/http/httptest"
	"testing"
	"time"
)

func TestStream(t *testing.T) {
	payload := bytes.Repeat([]byte("media bytes"), 100000)
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		switch r.URL.Path {
		case "/list.m3u8":
			_, _ = w.Write([]byte("#EXTM3U\n#EXT-X-TARGETDURATION:2\n#EXTINF:1,\none\n#EXTINF:1,\ntwo\n#EXT-X-ENDLIST\n"))
			return
		case "/slowlist.m3u8":
			_, _ = w.Write([]byte("#EXTM3U\n#EXT-X-TARGETDURATION:2\n#EXTINF:1,\nslow\n#EXT-X-ENDLIST\n"))
			return
		case "/manifest.mpd":
			_, _ = w.Write([]byte("<MPD xmlns='urn:mpeg:dash:schema:mpd:2011'><Period><AdaptationSet><Representation id='video'><SegmentList><Initialization sourceURL='one'/><SegmentURL media='two'/></SegmentList></Representation></AdaptationSet></Period></MPD>"))
			return
		case "/one":
			_, _ = w.Write([]byte("first-"))
			return
		case "/two":
			_, _ = w.Write([]byte("second"))
			return
		}
		if r.URL.Path == "/slow" {
			time.Sleep(300 * time.Millisecond)
		}
		if r.URL.Path == "/missing" {
			http.NotFound(w, r)
			return
		}
		_, _ = w.Write(payload)
	}))
	defer server.Close()
	denied, err := NewClient(false)
	if err != nil {
		t.Fatal(err)
	}
	s, err := denied.Open(context.Background(), server.URL, 5000, 16384)
	if err != nil {
		t.Fatal(err)
	}
	if _, err = io.ReadAll(s); err == nil {
		t.Fatal("local endpoint unexpectedly allowed")
	}
	_ = s.Close()
	_ = denied.Close()

	client, err := NewClient(true)
	if err != nil {
		t.Fatal(err)
	}
	defer client.Close()
	s, err = client.Open(context.Background(), server.URL, 5000, 16384)
	if err != nil {
		t.Fatal(err)
	}
	got, err := io.ReadAll(s)
	if err != nil || !bytes.Equal(got, payload) {
		t.Fatalf("read: %d bytes, %v", len(got), err)
	}
	_ = s.Close()
	_ = s.Close()
	s, err = client.OpenHLS(context.Background(), server.URL+"/list.m3u8", 5000, 2, 1024)
	if err != nil {
		t.Fatal(err)
	}
	got, err = io.ReadAll(s)
	if err != nil || string(got) != "first-second" {
		t.Fatalf("HLS: %q %v", got, err)
	}
	_ = s.Close()
	id := "video"
	s, err = client.OpenDASH(context.Background(), server.URL+"/manifest.mpd", &id, 5000, 2, 1024)
	if err != nil {
		t.Fatal(err)
	}
	got, err = io.ReadAll(s)
	if err != nil || string(got) != "first-second" {
		t.Fatalf("DASH: %q %v", got, err)
	}
	_ = s.Close()
	s, err = client.Open(context.Background(), server.URL+"/missing", 5000, 16384)
	if err != nil {
		t.Fatal(err)
	}
	if _, err = io.ReadAll(s); err == nil {
		t.Fatal("404 succeeded")
	}
	_ = s.Close()

	ctx, cancel := context.WithCancel(context.Background())
	s, err = client.Open(ctx, server.URL+"/slow", 5000, 16384)
	if err != nil {
		t.Fatal(err)
	}
	result := make(chan error, 1)
	go func() { _, err := s.Read(make([]byte, 32)); result <- err }()
	time.Sleep(30 * time.Millisecond)
	cancel()
	select {
	case err := <-result:
		if !errors.Is(err, context.Canceled) {
			t.Fatalf("cancel: %v", err)
		}
	case <-time.After(2 * time.Second):
		t.Fatal("cancel did not wake reader")
	}
	_ = s.Close()
	segCtx, segCancel := context.WithCancel(context.Background())
	s, err = client.OpenHLS(segCtx, server.URL+"/slowlist.m3u8", 5000, 1, 1024*1024)
	if err != nil {
		t.Fatal(err)
	}
	result = make(chan error, 1)
	go func() { _, err := s.Read(make([]byte, 32)); result <- err }()
	time.Sleep(30 * time.Millisecond)
	segCancel()
	select {
	case err := <-result:
		if !errors.Is(err, context.Canceled) {
			t.Fatalf("segmented cancel: %v", err)
		}
	case <-time.After(2 * time.Second):
		t.Fatal("segmented cancel did not wake reader")
	}
	_ = s.Close()
}
