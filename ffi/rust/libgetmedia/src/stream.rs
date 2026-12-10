//! Experimental direct HTTP streams, backed by the native bounded runtime.
use libgetmedia_sys as sys;
use std::{error::Error, ffi::CString, fmt, io, ptr::NonNull};

/// Native status returned by the experimental stream API.
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct StreamError(pub i32);
impl fmt::Display for StreamError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(f, "getmedia stream status {}", self.0)
    }
}
impl Error for StreamError {}

/// Owns a native runtime. Dropping it cancels and drains active streams.
pub struct Client(NonNull<sys::ContextHandle>);
// The native runtime permits a context to be moved between caller threads;
// this type is not Sync and close is serialized with calls through &self.
unsafe impl Send for Client {}

impl Client {
    /// Local/private network access is disabled unless explicitly enabled.
    pub fn new(allow_private_network: bool) -> Result<Self, StreamError> {
        let mut options = sys::ContextOptions {
            struct_size: 0,
            allow_private_network: 0,
        };
        unsafe { sys::getmedia_context_options_init(&mut options) };
        options.allow_private_network = u32::from(allow_private_network);
        let mut handle = std::ptr::null_mut();
        let status = unsafe { sys::getmedia_context_create(&options, &mut handle) };
        if status != 0 {
            return Err(StreamError(status));
        }
        NonNull::new(handle).map(Self).ok_or(StreamError(6))
    }

    /// Opens a direct HTTP(S) URL. The prefetch budget must be at least 16384
    /// bytes; a zero timeout means no native transfer timeout.
    pub fn open_stream(
        &self,
        url: &str,
        timeout_ms: u32,
        capacity: usize,
    ) -> Result<Stream, StreamError> {
        let url = CString::new(url).map_err(|_| StreamError(2))?;
        let mut handle = std::ptr::null_mut();
        let status = unsafe {
            sys::getmedia_stream_open_url(
                self.0.as_ptr(),
                url.as_ptr(),
                timeout_ms,
                capacity,
                &mut handle,
            )
        };
        if status != 0 {
            return Err(StreamError(status));
        }
        NonNull::new(handle).map(Stream).ok_or(StreamError(6))
    }
}
impl Drop for Client {
    fn drop(&mut self) {
        unsafe { sys::getmedia_context_close(self.0.as_ptr()) }
    }
}

/// A bounded, blocking `Read` stream. Dropping it cancels the transfer.
pub struct Stream(NonNull<sys::StreamHandle>);
// Native task handles can move across threads; &mut self serializes reads.
unsafe impl Send for Stream {}
impl io::Read for Stream {
    fn read(&mut self, buffer: &mut [u8]) -> io::Result<usize> {
        if buffer.is_empty() {
            return Ok(0);
        }
        let mut count = 0;
        let status = unsafe {
            sys::getmedia_stream_read(
                self.0.as_ptr(),
                buffer.as_mut_ptr().cast(),
                buffer.len(),
                &mut count,
            )
        };
        match status {
            0 => Ok(count),
            1 => Ok(0),
            3 => Err(io::Error::new(
                io::ErrorKind::Interrupted,
                StreamError(status),
            )),
            4 => Err(io::Error::new(io::ErrorKind::TimedOut, StreamError(status))),
            _ => Err(io::Error::other(StreamError(status))),
        }
    }
}
impl Drop for Stream {
    fn drop(&mut self) {
        unsafe { sys::getmedia_stream_close(self.0.as_ptr()) }
    }
}
