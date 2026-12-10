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
}
