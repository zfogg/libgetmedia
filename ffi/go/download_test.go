//go:build getmedia_experimental

package libgetmedia

import (
	"fmt"
	"io"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"testing"
)

func TestDownloadFile(t *testing.T) {
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		switch r.URL.Path {
		case "/checkpoint":
			body := "complete"
			var start, end int
			if n, _ := fmt.Sscanf(r.Header.Get("Range"), "bytes=%d-%d", &start, &end); n != 2 || start < 0 || end < start || end >= len(body) {
				http.Error(w, "bad range", 400)
				return
			}
			w.Header().Set("ETag", `"v1"`)
			w.Header().Set("Content-Range", fmt.Sprintf("bytes %d-%d/8", start, end))
			w.WriteHeader(http.StatusPartialContent)
			_, _ = w.Write([]byte(body[start : end+1]))
			return
		case "/probe":
			if r.Header.Get("Range") != "bytes=0-0" {
				http.Error(w, "bad range", 400)
				return
			}
			w.Header().Set("ETag", "\"\x80\"")
			w.Header().Set("Content-Range", "bytes 0-0/8")
			w.WriteHeader(http.StatusPartialContent)
			_, _ = w.Write([]byte("c"))
			return
		case "/resume-opaque":
			if r.Header.Get("If-Range") != "\"\x80\"" {
				http.Error(w, "bad validator", 400)
				return
			}
			w.Header().Set("ETag", "\"\x80\"")
			w.Header().Set("Content-Range", "bytes 3-7/8")
			w.WriteHeader(http.StatusPartialContent)
			_, _ = w.Write([]byte("plete"))
			return
		case "/resume", "/resume-changed":
			if r.Header.Get("Range") != "bytes=3-7" || r.Header.Get("If-Range") != `"v1"` {
				http.Error(w, "bad resume headers", http.StatusBadRequest)
				return
			}
			etag := `"v1"`
			if r.URL.Path == "/resume-changed" {
				etag = `"other"`
			}
			w.Header().Set("ETag", etag)
			w.Header().Set("Content-Range", "bytes 3-7/8")
			w.WriteHeader(http.StatusPartialContent)
			_, _ = w.Write([]byte("plete"))
			return
		case "/list":
			_, _ = w.Write([]byte("#EXTM3U\n#EXT-X-TARGETDURATION:2\n#EXTINF:1,\none\n#EXTINF:1,\ntwo\n#EXT-X-ENDLIST\n"))
		case "/manifest":
			_, _ = w.Write([]byte("<MPD xmlns='urn:mpeg:dash:schema:mpd:2011'><Period><AdaptationSet><Representation id='video'><SegmentList><Initialization sourceURL='one'/><SegmentURL media='two'/></SegmentList></Representation></AdaptationSet></Period></MPD>"))
		case "/one":
			_, _ = w.Write([]byte("first-"))
		case "/two":
			_, _ = w.Write([]byte("second"))
		default:
			_, _ = w.Write([]byte("direct"))
		}
	}))
	defer server.Close()
	client, err := NewClient(true)
	if err != nil {
		t.Fatal(err)
	}
	defer client.Close()
	dir := t.TempDir()
	path := filepath.Join(dir, "media")
	checkpointOptions := DefaultDownloadOptions()
	checkpointOptions.Progress = func(uint64) bool { return false }
	if err := client.DownloadCheckpointFile(server.URL+"/checkpoint", path, checkpointOptions); err == nil {
		t.Fatal("checkpoint cancellation succeeded")
	}
	checkpointOptions.Progress = nil
	if err := client.DownloadCheckpointFile(server.URL+"/checkpoint", path, checkpointOptions); err != nil {
		t.Fatal(err)
	}
	checkpointResult, err := os.ReadFile(path)
	if err != nil || string(checkpointResult) != "complete" {
		t.Fatalf("checkpoint resume: %q %v", checkpointResult, err)
	}
	seekable, err := client.OpenSeekable(server.URL+"/checkpoint", 5000, 16384)
	if err != nil {
		t.Fatal(err)
	}
	defer seekable.Close()
	first := make([]byte, 3)
	if _, err := io.ReadFull(seekable, first); err != nil || string(first) != "com" {
		t.Fatalf("seek read: %q %v", first, err)
	}
	if position, err := seekable.Seek(-3, io.SeekEnd); err != nil || position != 5 {
		t.Fatalf("seek: %d %v", position, err)
	}
	if _, err := io.ReadFull(seekable, first); err != nil || string(first) != "ete" {
		t.Fatalf("seek end: %q %v", first, err)
	}
	metadata, err := client.ProbeDownload(server.URL+"/probe", 5000)
	if err != nil || metadata.TotalBytes != 8 || metadata.StrongETag != "\"\x80\"" {
		t.Fatalf("probe: %#v %v", metadata, err)
	}
	if err := os.WriteFile(path, []byte("com"), 0600); err != nil {
		t.Fatal(err)
	}
	if err := client.ResumeFile(server.URL+"/resume-opaque", path, path, metadata.TotalBytes, metadata.StrongETag, DefaultDownloadOptions()); err != nil {
		t.Fatal(err)
	}
	probed, err := os.ReadFile(path)
	if err != nil || string(probed) != "complete" {
		t.Fatalf("probed resume: %q %v", probed, err)
	}
	opts := DefaultDownloadOptions()
	var progress uint64
	opts.Progress = func(n uint64) bool { progress = n; return true }
	if err := client.DownloadFile(server.URL, path, opts); err != nil {
		t.Fatal(err)
	}
	got, err := os.ReadFile(path)
	if err != nil || string(got) != "direct" || progress != 6 {
		t.Fatalf("direct: %q %d %v", got, progress, err)
	}
	opts.Progress = func(uint64) bool { return false }
	if err := client.DownloadFile(server.URL, path, opts); err == nil {
		t.Fatal("cancellation succeeded")
	}
	got, _ = os.ReadFile(path)
	if string(got) != "direct" {
		t.Fatalf("cancel overwrote destination: %q", got)
	}
	if err := os.WriteFile(path, []byte("com"), 0600); err != nil {
		t.Fatal(err)
	}
	opts.Progress = nil
	if err := client.ResumeFile(server.URL+"/resume-changed", path, path, 8, `"v1"`, opts); err == nil {
		t.Fatal("changed ETag accepted")
	}
	got, _ = os.ReadFile(path)
	if string(got) != "com" {
		t.Fatalf("changed ETag overwrote prefix: %q", got)
	}
	progress = 0
	opts.Progress = func(n uint64) bool { progress = n; return true }
	if err := client.ResumeFile(server.URL+"/resume", path, path, 8, `"v1"`, opts); err != nil {
		t.Fatal(err)
	}
	got, _ = os.ReadFile(path)
	if string(got) != "complete" || progress != 8 {
		t.Fatalf("resume: %q %d", got, progress)
	}
	if err := os.WriteFile(path, []byte("direct"), 0600); err != nil {
		t.Fatal(err)
	}
	opts.Progress = func(uint64) bool { panic("progress panic") }
	func() {
		defer func() {
			if recover() != "progress panic" {
				t.Error("callback panic was not resumed")
			}
		}()
		_ = client.DownloadFile(server.URL, path, opts)
	}()
	got, _ = os.ReadFile(path)
	if string(got) != "direct" {
		t.Fatalf("panic overwrote destination: %q", got)
	}
	opts.Progress = nil
	opts.Transport = DownloadHLS
	if err := client.DownloadFile(server.URL+"/list", path, opts); err != nil {
		t.Fatal(err)
	}
	got, _ = os.ReadFile(path)
	if string(got) != "first-second" {
		t.Fatalf("HLS: %q", got)
	}
	id := "video"
	opts.Transport, opts.RepresentationID = DownloadDASH, &id
	if err := client.DownloadFile(server.URL+"/manifest", path, opts); err != nil {
		t.Fatal(err)
	}
	got, _ = os.ReadFile(path)
	if string(got) != "first-second" {
		t.Fatalf("DASH: %q", got)
	}
	entries, err := os.ReadDir(dir)
	if err != nil || len(entries) != 1 {
		t.Fatalf("temporary files remain: %v %v", entries, err)
	}
}
