//! Safe bindings for the native media SDK.
use libgetmedia_sys as sys;
use std::ffi::CStr;

#[cfg(feature = "ffmpeg")]
mod ffmpeg;
mod reader;
mod stream;
#[cfg(feature = "ffmpeg")]
pub use ffmpeg::{convert_audio_to_wav, merge_files, remux_file};
pub use reader::{
    Reader, ReaderCancel, ReaderItem, ReaderItemKind, ReaderMode, ReaderOptions, ReaderPlane,
};
pub use stream::{
    Client, DownloadMetadata, DownloadOptions, DownloadTransport, SeekableStream, Stream,
    StreamError,
};

/// Return the native library version.
pub fn version() -> &'static CStr {
    unsafe { CStr::from_ptr(sys::getmedia_version()) }
}

#[cfg(test)]
mod tests {
    #[test]
    fn version_is_nonempty() {
        assert!(!super::version().to_bytes().is_empty());
    }
}
