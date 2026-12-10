//! Low-level C ABI declarations for libgetmedia.
use std::ffi::{c_char, c_int};

#[repr(C)]
pub struct IteratorHandle {
    _private: [u8; 0],
}

pub const OK: c_int = 0;
pub const EXHAUSTED: c_int = 3;
pub const STOPPED: c_int = 4;

extern "C" {
    pub fn getmedia_iterator_create(out: *mut *mut IteratorHandle) -> c_int;
    pub fn getmedia_iterator_next(it: *mut IteratorHandle, out: *mut u64) -> c_int;
    pub fn getmedia_iterator_destroy(it: *mut IteratorHandle);
    pub fn getmedia_nth(n: u64, out: *mut u64) -> c_int;
    pub fn getmedia_for_each_prime(
        count: u64,
        callback: Option<unsafe extern "C" fn(u64, *mut std::ffi::c_void) -> c_int>,
        context: *mut std::ffi::c_void,
    ) -> c_int;
    pub fn getmedia_version() -> *const c_char;
}
