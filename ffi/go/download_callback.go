//go:build getmedia_experimental

package libgetmedia

/* #include <stdint.h> */
import "C"

import "runtime/cgo"

//export goGetmediaDownloadProgress
func goGetmediaDownloadProgress(written C.uint64_t, handle C.uintptr_t) (result C.int) {
	state := cgo.Handle(handle).Value().(*downloadProgressState)
	defer func() {
		if value := recover(); value != nil {
			state.panicValue = value
			state.panicked = true
			result = 0
		}
	}()
	if state.callback(uint64(written)) {
		return 1
	}
	return 0
}
