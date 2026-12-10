package libgetmedia

import "testing"

func TestPrime(t *testing.T) {
	value, err := Nth(10)
	if err != nil || value != 29 {
		t.Fatalf("Nth(10) = %d, %v", value, err)
	}
	if _, err := Nth(0); err == nil {
		t.Fatal("Nth(0) succeeded")
	}
	it, err := NewIterator()
	if err != nil {
		t.Fatal(err)
	}
	defer it.Close()
	for _, want := range []uint64{2, 3, 5, 7, 11} {
		got, err := it.Next()
		if err != nil || got != want {
			t.Fatalf("Next() = %d, %v; want %d", got, err, want)
		}
	}
	if Version() == "" {
		t.Fatal("empty version")
	}
}
