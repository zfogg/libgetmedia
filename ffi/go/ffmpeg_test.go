//go:build getmedia_experimental && getmedia_ffmpeg

package libgetmedia

import (
	"os"
	"os/exec"
	"path/filepath"
	"testing"
)

func TestMergeFiles(t *testing.T) {
	ffmpeg, err := exec.LookPath("ffmpeg")
	if err != nil {
		t.Skip("ffmpeg fixture generator unavailable")
	}
	dir := t.TempDir()
	video, audio, output := filepath.Join(dir, "video.mp4"), filepath.Join(dir, "audio.m4a"), filepath.Join(dir, "out.mp4")
	for _, fixture := range []struct{ source, codec, path string }{
		{"testsrc=size=32x32:rate=5", "mpeg4", video},
		{"sine=frequency=440:sample_rate=8000", "aac", audio},
	} {
		command := exec.Command(ffmpeg, "-nostdin", "-hide_banner", "-loglevel", "error", "-f", "lavfi", "-i", fixture.source, "-t", "1", "-c", fixture.codec, fixture.path)
		if data, err := command.CombinedOutput(); err != nil {
			t.Fatalf("fixture: %s: %v", data, err)
		}
	}
	if err := os.WriteFile(output, []byte("keep"), 0600); err != nil {
		t.Fatal(err)
	}
	if err := MergeFiles(video, audio, output, "mp4", func(uint64) bool { return false }); err == nil {
		t.Fatal("expected cancellation")
	}
	if data, _ := os.ReadFile(output); string(data) != "keep" {
		t.Fatalf("output changed: %q", data)
	}
	if err := MergeFiles(video, audio, output, "mp4", nil); err != nil {
		t.Fatal(err)
	}
	if info, err := os.Stat(output); err != nil || info.Size() <= 4 {
		t.Fatalf("missing merged output: %v", err)
	}
	converted := filepath.Join(dir, "converted.wav")
	if err := ConvertAudioToWAV(audio, converted, nil); err != nil {
		t.Fatal(err)
	}
	if info, err := os.Stat(converted); err != nil || info.Size() <= 44 {
		t.Fatalf("missing converted output: %v", err)
	}
}
