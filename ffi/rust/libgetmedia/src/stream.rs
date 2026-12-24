//! Experimental direct HTTP streams, backed by the native bounded runtime.
use libgetmedia_sys as sys;
use std::{error::Error, ffi::CString, fmt, io, path::Path, ptr::NonNull};

/// Native status returned by the experimental stream API.
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct StreamError(pub i32);
impl fmt::Display for StreamError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(f, "getmedia stream status {}", self.0)
    }
}
impl Error for StreamError {}

/// Metadata to retain alongside a partial file. ETag bytes include the quotes.
#[derive(Clone, Debug, Eq, PartialEq)]
pub struct DownloadMetadata {
    pub total_bytes: u64,
    pub strong_etag: Vec<u8>,
}

/// Transport used for an atomic file download.
#[derive(Clone, Copy, Debug, Default)]
pub enum DownloadTransport {
    #[default]
    Direct,
    Hls,
    Dash,
}

/// Bounded transfer settings. A zero timeout disables the request timeout.
#[derive(Clone, Debug)]
pub struct DownloadOptions {
    pub transport: DownloadTransport,
    pub timeout_ms: u32,
    pub parallelism: u32,
    pub max_segment_bytes: usize,
    pub representation_id: Option<String>,
}

impl Default for DownloadOptions {
    fn default() -> Self {
        Self {
            transport: DownloadTransport::Direct,
            timeout_ms: 0,
            parallelism: 4,
            max_segment_bytes: 8 * 1024 * 1024,
            representation_id: None,
        }
    }
}

struct ProgressState<'a> {
    callback: &'a mut dyn FnMut(u64) -> bool,
    panic: Option<Box<dyn std::any::Any + Send>>,
}

unsafe extern "C" fn report_progress(written: u64, user: *mut std::ffi::c_void) -> i32 {
    let state = &mut *(user as *mut ProgressState<'_>);
    match std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| (state.callback)(written))) {
        Ok(keep_going) => i32::from(keep_going),
        Err(payload) => {
            state.panic = Some(payload);
            0
        }
    }
}

/// Owns a native runtime. Dropping it cancels and drains active streams.
pub struct Client(pub(crate) NonNull<sys::ContextHandle>);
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

    /// Probe a direct URL before creating a partial file. Save the result with
    /// that file; a later probe cannot establish the identity of old bytes.
    pub fn probe_download(
        &self,
        url: &str,
        timeout_ms: u32,
    ) -> Result<DownloadMetadata, StreamError> {
        let url = CString::new(url).map_err(|_| StreamError(2))?;
        let mut raw = std::mem::MaybeUninit::<sys::DownloadMetadata>::uninit();
        unsafe { sys::getmedia_download_metadata_init(raw.as_mut_ptr()) };
        let mut raw = unsafe { raw.assume_init() };
        let status = unsafe {
            sys::getmedia_download_probe(self.0.as_ptr(), url.as_ptr(), timeout_ms, &mut raw)
        };
        if status != 0 {
            return Err(StreamError(status));
        }
        let etag = unsafe { std::ffi::CStr::from_ptr(raw.strong_etag.as_ptr()) }
            .to_bytes()
            .to_vec();
        Ok(DownloadMetadata {
            total_bytes: raw.total_bytes,
            strong_etag: etag,
        })
    }

    /// Downloads into a temporary file and atomically replaces `path` on success.
    /// The path must be UTF-8. The optional progress callback runs on this thread;
    /// return false to cancel. A callback panic is resumed after native cleanup.
    pub fn download_file(
        &self,
        url: &str,
        path: &Path,
        options: &DownloadOptions,
        progress: Option<&mut dyn FnMut(u64) -> bool>,
    ) -> Result<(), StreamError> {
        self.download_impl(url, path, options, progress, None, false)
    }

    /// Download a direct URL with an automatically maintained checkpoint.
    /// Serialize calls for the same output and do not modify the sidecar files.
    pub fn download_checkpoint_file(
        &self,
        url: &str,
        path: &Path,
        options: &DownloadOptions,
        progress: Option<&mut dyn FnMut(u64) -> bool>,
    ) -> Result<(), StreamError> {
        self.download_impl(url, path, options, progress, None, true)
    }

    /// Resume from an unchanged partial file associated with `strong_etag` and
    /// `total_bytes`. The partial and output paths may be the same. The output
    /// is replaced only after the server validates the range and it completes.
    pub fn resume_file(
        &self,
        url: &str,
        partial: &Path,
        output: &Path,
        total_bytes: u64,
        strong_etag: impl AsRef<[u8]>,
        options: &DownloadOptions,
        progress: Option<&mut dyn FnMut(u64) -> bool>,
    ) -> Result<(), StreamError> {
        self.download_impl(
            url,
            output,
            options,
            progress,
            Some((partial, total_bytes, strong_etag.as_ref())),
            false,
        )
    }

    fn download_impl(
        &self,
        url: &str,
        path: &Path,
        options: &DownloadOptions,
        progress: Option<&mut dyn FnMut(u64) -> bool>,
        resume: Option<(&Path, u64, &[u8])>,
        managed: bool,
    ) -> Result<(), StreamError> {
        let url = CString::new(url).map_err(|_| StreamError(2))?;
        let path =
            CString::new(path.to_str().ok_or(StreamError(2))?).map_err(|_| StreamError(2))?;
        let representation = options
            .representation_id
            .as_deref()
            .map(CString::new)
            .transpose()
            .map_err(|_| StreamError(2))?;
        let mut raw = std::mem::MaybeUninit::<sys::DownloadOptions>::uninit();
        unsafe { sys::getmedia_download_options_init(raw.as_mut_ptr()) };
        let mut raw = unsafe { raw.assume_init() };
        raw.transport = match options.transport {
            DownloadTransport::Direct => 0,
            DownloadTransport::Hls => 1,
            DownloadTransport::Dash => 2,
        };
        raw.timeout_ms = options.timeout_ms;
        raw.parallelism = options.parallelism;
        raw.max_segment_bytes = options.max_segment_bytes;
        raw.representation_id = representation
            .as_ref()
            .map_or(std::ptr::null(), |s| s.as_ptr());
        let mut state = progress.map(|callback| ProgressState {
            callback,
            panic: None,
        });
        if let Some(state) = state.as_mut() {
            raw.progress = Some(report_progress);
            raw.userdata = (state as *mut ProgressState<'_>).cast();
        }
        let checkpoint = resume
            .map(|(partial, total, etag)| {
                Ok::<_, StreamError>((
                    CString::new(partial.to_str().ok_or(StreamError(2))?)
                        .map_err(|_| StreamError(2))?,
                    total,
                    CString::new(etag).map_err(|_| StreamError(2))?,
                ))
            })
            .transpose()?;
        let status = unsafe {
            match checkpoint.as_ref() {
                Some((partial, total, etag)) => sys::getmedia_download_resume_file(
                    self.0.as_ptr(),
                    url.as_ptr(),
                    partial.as_ptr(),
                    path.as_ptr(),
                    *total,
                    etag.as_ptr(),
                    &raw,
                ),
                None if managed => sys::getmedia_download_checkpoint_file(
                    self.0.as_ptr(),
                    url.as_ptr(),
                    path.as_ptr(),
                    &raw,
                ),
                None => {
                    sys::getmedia_download_file(self.0.as_ptr(), url.as_ptr(), path.as_ptr(), &raw)
                }
            }
        };
        if let Some(payload) = state.and_then(|state| state.panic) {
            std::panic::resume_unwind(payload);
        }
        if status == 0 {
            Ok(())
        } else {
            Err(StreamError(status))
        }
    }

    /// Opens a range-capable direct resource for byte reads and seeks.
    /// The server must provide a strong ETag and known length.
    pub fn open_seekable_stream(
        &self,
        url: &str,
        timeout_ms: u32,
        capacity: usize,
    ) -> Result<SeekableStream, StreamError> {
        let url = CString::new(url).map_err(|_| StreamError(2))?;
        let mut handle = std::ptr::null_mut();
        let status = unsafe {
            sys::getmedia_seekable_stream_open_url(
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
        let handle = NonNull::new(handle).ok_or(StreamError(6))?;
        let size = unsafe { sys::getmedia_seekable_stream_size(handle.as_ptr()) };
        Ok(SeekableStream {
            handle,
            size,
            position: 0,
        })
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
        NonNull::new(handle)
            .map(|h| Stream(StreamHandle::Direct(h)))
            .ok_or(StreamError(6))
    }

    /// Fetches an HLS playlist synchronously, then streams ordered segments.
    pub fn open_hls(
        &self,
        url: &str,
        timeout_ms: u32,
        parallelism: u32,
        max_segment_bytes: usize,
    ) -> Result<Stream, StreamError> {
        let url = CString::new(url).map_err(|_| StreamError(2))?;
        let mut handle = std::ptr::null_mut();
        let status = unsafe {
            sys::getmedia_hls_stream_open_url(
                self.0.as_ptr(),
                url.as_ptr(),
                timeout_ms,
                parallelism,
                max_segment_bytes,
                &mut handle,
            )
        };
        if status != 0 {
            return Err(StreamError(status));
        }
        NonNull::new(handle)
            .map(|h| Stream(StreamHandle::Segmented(h)))
            .ok_or(StreamError(6))
    }

    /// Fetches a supported static MPD and opens one selected representation.
    /// None chooses the first representation; separate tracks are not muxed.
    pub fn open_dash(
        &self,
        url: &str,
        representation_id: Option<&str>,
        timeout_ms: u32,
        parallelism: u32,
        max_segment_bytes: usize,
    ) -> Result<Stream, StreamError> {
        let url = CString::new(url).map_err(|_| StreamError(2))?;
        let representation = representation_id
            .map(CString::new)
            .transpose()
            .map_err(|_| StreamError(2))?;
        let mut handle = std::ptr::null_mut();
        let status = unsafe {
            sys::getmedia_dash_stream_open_url(
                self.0.as_ptr(),
                url.as_ptr(),
                representation
                    .as_ref()
                    .map_or(std::ptr::null(), |v| v.as_ptr()),
                timeout_ms,
                parallelism,
                max_segment_bytes,
                &mut handle,
            )
        };
        if status != 0 {
            return Err(StreamError(status));
        }
        NonNull::new(handle)
            .map(|h| Stream(StreamHandle::Segmented(h)))
            .ok_or(StreamError(6))
    }
}
impl Drop for Client {
    fn drop(&mut self) {
        unsafe { sys::getmedia_context_close(self.0.as_ptr()) }
    }
}

/// A bounded, blocking `Read` stream. Dropping it cancels the transfer.
#[derive(Clone, Copy)]
enum StreamHandle {
    Direct(NonNull<sys::StreamHandle>),
    Segmented(NonNull<sys::SegmentedStreamHandle>),
}
/// A direct resource with validated byte-range seeking.
pub struct SeekableStream {
    handle: NonNull<sys::SeekableStreamHandle>,
    size: u64,
    position: u64,
}
unsafe impl Send for SeekableStream {}
impl io::Read for SeekableStream {
    fn read(&mut self, buffer: &mut [u8]) -> io::Result<usize> {
        if buffer.is_empty() {
            return Ok(0);
        }
        let mut count = 0;
        let status = unsafe {
            sys::getmedia_seekable_stream_read(
                self.handle.as_ptr(),
                buffer.as_mut_ptr().cast(),
                buffer.len(),
                &mut count,
            )
        };
        match status {
            0 => {
                self.position += count as u64;
                Ok(count)
            }
            1 => Ok(0),
            other => Err(io::Error::other(StreamError(other))),
        }
    }
}
impl io::Seek for SeekableStream {
    fn seek(&mut self, from: io::SeekFrom) -> io::Result<u64> {
        let target = match from {
            io::SeekFrom::Start(value) => i128::from(value),
            io::SeekFrom::Current(value) => i128::from(self.position) + i128::from(value),
            io::SeekFrom::End(value) => i128::from(self.size) + i128::from(value),
        };
        if target < 0 || target > i128::from(self.size) {
            return Err(io::Error::new(
                io::ErrorKind::InvalidInput,
                "seek out of bounds",
            ));
        }
        let target = target as u64;
        let status = unsafe { sys::getmedia_seekable_stream_seek(self.handle.as_ptr(), target) };
        if status != 0 {
            return Err(io::Error::other(StreamError(status)));
        }
        self.position = target;
        Ok(target)
    }
}
impl Drop for SeekableStream {
    fn drop(&mut self) {
        unsafe { sys::getmedia_seekable_stream_close(self.handle.as_ptr()) }
    }
}

pub struct Stream(StreamHandle);
// Native task handles can move across threads; &mut self serializes reads.
unsafe impl Send for Stream {}
impl io::Read for Stream {
    fn read(&mut self, buffer: &mut [u8]) -> io::Result<usize> {
        if buffer.is_empty() {
            return Ok(0);
        }
        let mut count = 0;
        let status = unsafe {
            match self.0 {
                StreamHandle::Direct(handle) => sys::getmedia_stream_read(
                    handle.as_ptr(),
                    buffer.as_mut_ptr().cast(),
                    buffer.len(),
                    &mut count,
                ),
                StreamHandle::Segmented(handle) => sys::getmedia_hls_stream_read(
                    handle.as_ptr(),
                    buffer.as_mut_ptr().cast(),
                    buffer.len(),
                    &mut count,
                ),
            }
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
        unsafe {
            match self.0 {
                StreamHandle::Direct(handle) => sys::getmedia_stream_close(handle.as_ptr()),
                StreamHandle::Segmented(handle) => sys::getmedia_hls_stream_close(handle.as_ptr()),
            }
        }
    }
}
