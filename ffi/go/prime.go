// Package prime wraps the cxx-template C prime iterator. Install the native
// library and make its pkg-config file available before building this package.
package prime

/*
#cgo pkg-config: cxx-template
#include <cxx-template/lib.h>
*/
import "C"

import (
	"fmt"
)

func status(s C.cxx_template_status) error {
	if s == C.CXX_TEMPLATE_OK {
		return nil
	}
	return fmt.Errorf("native prime generator returned status %d", int(s))
}

// Iterator owns a native iterator and must be closed by its caller. Call Next
// in a loop to process a bounded stream without collecting it. Operations on
// the same iterator must be synchronized externally.
type Iterator struct{ handle *C.cxx_template_iterator }

// NewIterator creates a new independent iterator.
func NewIterator() (*Iterator, error) {
	var h *C.cxx_template_iterator
	if err := status(C.cxx_template_iterator_create(&h)); err != nil {
		return nil, err
	}
	return &Iterator{handle: h}, nil
}

// Next returns the next prime.
func (i *Iterator) Next() (uint64, error) {
	if i == nil || i.handle == nil {
		return 0, fmt.Errorf("iterator is closed")
	}
	var value C.uint64_t
	err := status(C.cxx_template_iterator_next(i.handle, &value))
	return uint64(value), err
}

// Close releases the iterator; repeated calls are harmless.
func (i *Iterator) Close() {
	if i != nil && i.handle != nil {
		C.cxx_template_iterator_destroy(i.handle)
		i.handle = nil
	}
}

// Nth returns the one-based nth prime.
func Nth(n uint64) (uint64, error) {
	var value C.uint64_t
	err := status(C.cxx_template_nth(C.uint64_t(n), &value))
	return uint64(value), err
}

// Version returns the version string of the loaded native library.
func Version() string { return C.GoString(C.cxx_template_version()) }
