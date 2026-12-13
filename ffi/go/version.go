// Package libgetmedia provides Go bindings for the native libgetmedia SDK.
package libgetmedia

/*
#cgo pkg-config: libgetmedia
#include <libgetmedia/lib.h>
*/
import "C"

// Version returns the native library version.
func Version() string { return C.GoString(C.getmedia_version()) }
