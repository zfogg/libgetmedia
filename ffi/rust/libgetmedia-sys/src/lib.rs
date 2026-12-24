//! Low-level C ABI declarations for libgetmedia.
use std::ffi::c_char;
use std::ffi::c_int;

#[cfg(feature = "ffmpeg")]
extern "C" {
    pub fn getmedia_merge_files(
        video: *const c_char,
        audio: *const c_char,
        output: *const c_char,
        container: *const c_char,
        progress: Option<unsafe extern "C" fn(u64, *mut std::ffi::c_void) -> c_int>,
        userdata: *mut std::ffi::c_void,
    ) -> c_int;
    pub fn getmedia_remux_file(
        input: *const c_char,
        output: *const c_char,
        container: *const c_char,
        progress: Option<unsafe extern "C" fn(u64, *mut std::ffi::c_void) -> c_int>,
        userdata: *mut std::ffi::c_void,
    ) -> c_int;
    pub fn getmedia_convert_audio_to_wav(
        input: *const c_char,
        output: *const c_char,
        progress: Option<unsafe extern "C" fn(u64, *mut std::ffi::c_void) -> c_int>,
        userdata: *mut std::ffi::c_void,
    ) -> c_int;
}

#[repr(C)]
pub struct ContextHandle {
    _private: [u8; 0],
}
#[repr(C)]
pub struct StreamHandle {
    _private: [u8; 0],
}
#[repr(C)]
pub struct SeekableStreamHandle {
    _private: [u8; 0],
}
#[repr(C)]
pub struct SegmentedStreamHandle {
    _private: [u8; 0],
}
#[repr(C)]
pub struct ContextOptions {
    pub struct_size: u32,
    pub allow_private_network: u32,
}

#[repr(C)]
pub struct DownloadOptions {
    pub struct_size: u32,
    pub transport: u32,
    pub timeout_ms: u32,
    pub parallelism: u32,
    pub max_segment_bytes: usize,
    pub representation_id: *const c_char,
    pub progress: Option<unsafe extern "C" fn(u64, *mut std::ffi::c_void) -> c_int>,
    pub userdata: *mut std::ffi::c_void,
}

#[repr(C)]
pub struct DownloadMetadata {
    pub struct_size: u32,
    pub total_bytes: u64,
    pub strong_etag: [c_char; 1025],
}

extern "C" {
    pub fn getmedia_context_options_init(options: *mut ContextOptions);
    pub fn getmedia_context_create(
        options: *const ContextOptions,
        out: *mut *mut ContextHandle,
    ) -> c_int;
    pub fn getmedia_context_close(context: *mut ContextHandle);
    pub fn getmedia_download_options_init(options: *mut DownloadOptions);
    pub fn getmedia_download_metadata_init(metadata: *mut DownloadMetadata);
    pub fn getmedia_download_probe(
        context: *mut ContextHandle,
        url: *const c_char,
        timeout_ms: u32,
        metadata: *mut DownloadMetadata,
    ) -> c_int;
    pub fn getmedia_download_file(
        context: *mut ContextHandle,
        url: *const c_char,
        path: *const c_char,
        options: *const DownloadOptions,
    ) -> c_int;
    pub fn getmedia_download_checkpoint_file(
        context: *mut ContextHandle,
        url: *const c_char,
        path: *const c_char,
        options: *const DownloadOptions,
    ) -> c_int;
    pub fn getmedia_download_resume_file(
        context: *mut ContextHandle,
        url: *const c_char,
        partial_path: *const c_char,
        output_path: *const c_char,
        total_bytes: u64,
        strong_etag: *const c_char,
        options: *const DownloadOptions,
    ) -> c_int;
    pub fn getmedia_stream_open_url(
        context: *mut ContextHandle,
        url: *const c_char,
        timeout_ms: u32,
        capacity: usize,
        out: *mut *mut StreamHandle,
    ) -> c_int;
    pub fn getmedia_stream_read(
        stream: *mut StreamHandle,
        buffer: *mut std::ffi::c_void,
        capacity: usize,
        count: *mut usize,
    ) -> c_int;
    pub fn getmedia_stream_close(stream: *mut StreamHandle);
    pub fn getmedia_seekable_stream_open_url(
        context: *mut ContextHandle,
        url: *const c_char,
        timeout_ms: u32,
        capacity: usize,
        out: *mut *mut SeekableStreamHandle,
    ) -> c_int;
    pub fn getmedia_seekable_stream_size(stream: *const SeekableStreamHandle) -> u64;
    pub fn getmedia_seekable_stream_seek(stream: *mut SeekableStreamHandle, offset: u64) -> c_int;
    pub fn getmedia_seekable_stream_read(
        stream: *mut SeekableStreamHandle,
        buffer: *mut std::ffi::c_void,
        capacity: usize,
        count: *mut usize,
    ) -> c_int;
    pub fn getmedia_seekable_stream_close(stream: *mut SeekableStreamHandle);
    pub fn getmedia_hls_stream_open_url(
        context: *mut ContextHandle,
        url: *const c_char,
        timeout_ms: u32,
        parallelism: u32,
        max_segment_bytes: usize,
        out: *mut *mut SegmentedStreamHandle,
    ) -> c_int;
    pub fn getmedia_dash_stream_open_url(
        context: *mut ContextHandle,
        url: *const c_char,
        representation_id: *const c_char,
        timeout_ms: u32,
        parallelism: u32,
        max_segment_bytes: usize,
        out: *mut *mut SegmentedStreamHandle,
    ) -> c_int;
    pub fn getmedia_hls_stream_read(
        stream: *mut SegmentedStreamHandle,
        buffer: *mut std::ffi::c_void,
        capacity: usize,
        count: *mut usize,
    ) -> c_int;
    pub fn getmedia_hls_stream_close(stream: *mut SegmentedStreamHandle);
}

extern "C" {
    pub fn getmedia_version() -> *const c_char;
}

#[repr(C)]
pub struct ReaderHandle {
    _private: [u8; 0],
}
#[repr(C)]
pub struct ReaderItemHandle {
    _private: [u8; 0],
}
#[repr(C)]
pub struct ReaderOptions {
    pub struct_size: u32,
    pub transport: u32,
    pub video: u32,
    pub audio: u32,
    pub timeout_ms: u32,
    pub parallelism: u32,
    pub max_segment_bytes: usize,
    pub representation_id: *const c_char,
    pub audio_url: *const c_char,
    pub audio_transport: u32,
    pub audio_representation_id: *const c_char,
    pub video_track: i32,
    pub audio_track: i32,
}
#[repr(C)]
pub struct ReaderItemInfo {
    pub struct_size: u32,
    pub kind: u32,
    pub media_kind: u32,
    pub track_index: u32,
    pub source_index: u32,
    pub pts_us: i64,
    pub dts_us: i64,
    pub duration_us: i64,
    pub has_pts: u32,
    pub has_dts: u32,
    pub has_duration: u32,
    pub keyframe: u32,
    pub width: u32,
    pub height: u32,
    pub sample_rate: u32,
    pub channels: u32,
    pub samples: u32,
    pub plane_count: u32,
    pub codec: *const c_char,
    pub format: *const c_char,
    pub channel_layout: *const c_char,
    pub codec_extra: *const u8,
    pub codec_extra_size: usize,
}
extern "C" {
    pub fn getmedia_reader_options_init(options: *mut ReaderOptions);
    pub fn getmedia_reader_open(
        context: *mut ContextHandle,
        url: *const c_char,
        options: *const ReaderOptions,
        out: *mut *mut ReaderHandle,
    ) -> c_int;
    pub fn getmedia_reader_next(
        reader: *mut ReaderHandle,
        out: *mut *mut ReaderItemHandle,
    ) -> c_int;
    pub fn getmedia_reader_cancel(reader: *mut ReaderHandle);
    pub fn getmedia_reader_close(reader: *mut ReaderHandle);
    pub fn getmedia_item_get_info(item: *const ReaderItemHandle, out: *mut ReaderItemInfo)
        -> c_int;
    pub fn getmedia_item_plane(
        item: *const ReaderItemHandle,
        index: u32,
        size: *mut usize,
        stride: *mut c_int,
    ) -> *const u8;
    pub fn getmedia_item_release(item: *mut ReaderItemHandle);
}
