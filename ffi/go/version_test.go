package libgetmedia

import "testing"

func TestVersion(t *testing.T) {
	if Version() == "" {
		t.Fatal("native version is empty")
	}
}
