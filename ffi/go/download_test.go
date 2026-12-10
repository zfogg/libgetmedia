//go:build getmedia_experimental

package libgetmedia

import (
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"testing"
)

func TestDownloadFile(t *testing.T) {
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		switch r.URL.Path {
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
