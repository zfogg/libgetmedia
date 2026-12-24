//! Pull-based encoded packet and decoded frame reader.
use crate::{Client, DownloadTransport, StreamError};
use libgetmedia_sys as sys;
use std::{
    ffi::{CStr, CString},
    ptr::NonNull,
    sync::Arc,
};

#[derive(Clone, Copy, Debug)]
pub enum ReaderMode {
    Disabled,
    Encoded,
    Decoded,
}
impl ReaderMode {
    fn raw(self) -> u32 {
        match self {
            Self::Disabled => 0,
            Self::Encoded => 1,
            Self::Decoded => 2,
        }
    }
}
fn transport(t: DownloadTransport) -> u32 {
    match t {
        DownloadTransport::Direct => 0,
        DownloadTransport::Hls => 1,
        DownloadTransport::Dash => 2,
    }
}

#[derive(Clone, Debug)]
pub struct ReaderOptions {
    pub transport: DownloadTransport,
    pub video: ReaderMode,
    pub audio: ReaderMode,
    pub timeout_ms: u32,
    pub parallelism: u32,
    pub max_segment_bytes: usize,
    pub representation_id: Option<String>,
    pub audio_url: Option<String>,
    pub audio_transport: DownloadTransport,
    pub audio_representation_id: Option<String>,
    pub video_track: Option<u32>,
    pub audio_track: Option<u32>,
}
impl Default for ReaderOptions {
    fn default() -> Self {
        Self {
            transport: DownloadTransport::Direct,
            video: ReaderMode::Encoded,
            audio: ReaderMode::Encoded,
            timeout_ms: 30000,
            parallelism: 2,
            max_segment_bytes: 4 * 1024 * 1024,
            representation_id: None,
            audio_url: None,
            audio_transport: DownloadTransport::Direct,
            audio_representation_id: None,
            video_track: None,
            audio_track: None,
        }
    }
}

/// The kind of media item returned by a reader.
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum ReaderItemKind {
    Format,
    Packet,
    VideoFrame,
    AudioFrame,
    Unknown(u32),
}

#[derive(Clone, Debug)]
pub struct ReaderPlane {
    pub data: Vec<u8>,
    pub stride: i32,
}
#[derive(Clone, Debug)]
pub struct ReaderItem {
    pub kind: ReaderItemKind,
    pub media_kind: u32,
    pub track_index: u32,
    pub source_index: u32,
    pub pts_us: Option<i64>,
    pub dts_us: Option<i64>,
    pub duration_us: Option<i64>,
    pub keyframe: bool,
    pub width: u32,
    pub height: u32,
    pub sample_rate: u32,
    pub channels: u32,
    pub samples: u32,
    pub codec: Option<String>,
    pub format: Option<String>,
    pub channel_layout: Option<String>,
    pub codec_extra: Vec<u8>,
    pub planes: Vec<ReaderPlane>,
}

struct Inner(NonNull<sys::ReaderHandle>);
// Only Reader owns the single-consumer next operation. Cancel is thread-safe.
unsafe impl Send for Inner {}
unsafe impl Sync for Inner {}
impl Drop for Inner {
    fn drop(&mut self) {
        unsafe { sys::getmedia_reader_close(self.0.as_ptr()) }
    }
}

/// A single-consumer iterator over owned copies of packets, frames and format events.
pub struct Reader {
    inner: Arc<Inner>,
    ended: bool,
}
impl Drop for Reader {
    fn drop(&mut self) {
        unsafe { sys::getmedia_reader_cancel(self.inner.0.as_ptr()) }
    }
}
/// A thread-safe cancellation handle that may outlive the Reader.
#[derive(Clone)]
pub struct ReaderCancel(Arc<Inner>);
impl ReaderCancel {
    pub fn cancel(&self) {
        unsafe { sys::getmedia_reader_cancel(self.0 .0.as_ptr()) }
    }
}
impl Reader {
    pub fn cancel_handle(&self) -> ReaderCancel {
        ReaderCancel(self.inner.clone())
    }
}

fn optional_cstring(s: &Option<String>) -> Result<Option<CString>, StreamError> {
    s.as_ref()
        .map(|v| CString::new(v.as_str()).map_err(|_| StreamError(2)))
        .transpose()
}
impl Client {
    /// Open selected transport URLs. A separate audio source may be provided in options.
    pub fn open_reader(&self, url: &str, options: &ReaderOptions) -> Result<Reader, StreamError> {
        let url = CString::new(url).map_err(|_| StreamError(2))?;
        let repr = optional_cstring(&options.representation_id)?;
        let audio = optional_cstring(&options.audio_url)?;
        let audio_repr = optional_cstring(&options.audio_representation_id)?;
        let mut raw = std::mem::MaybeUninit::<sys::ReaderOptions>::uninit();
        unsafe { sys::getmedia_reader_options_init(raw.as_mut_ptr()) };
        let mut raw = unsafe { raw.assume_init() };
        raw.transport = transport(options.transport);
        raw.video = options.video.raw();
        raw.audio = options.audio.raw();
        raw.timeout_ms = options.timeout_ms;
        raw.parallelism = options.parallelism;
        raw.max_segment_bytes = options.max_segment_bytes;
        raw.representation_id = repr.as_ref().map_or(std::ptr::null(), |v| v.as_ptr());
        raw.audio_url = audio.as_ref().map_or(std::ptr::null(), |v| v.as_ptr());
        raw.video_track = options
            .video_track
            .map(i32::try_from)
            .transpose()
            .map_err(|_| StreamError(2))?
            .unwrap_or(-1);
        raw.audio_track = options
            .audio_track
            .map(i32::try_from)
            .transpose()
            .map_err(|_| StreamError(2))?
            .unwrap_or(-1);
        raw.audio_transport = transport(options.audio_transport);
        raw.audio_representation_id = audio_repr.as_ref().map_or(std::ptr::null(), |v| v.as_ptr());
        let mut ptr = std::ptr::null_mut();
        let status =
            unsafe { sys::getmedia_reader_open(self.0.as_ptr(), url.as_ptr(), &raw, &mut ptr) };
        if status != 0 {
            return Err(StreamError(status));
        }
        let ptr = NonNull::new(ptr).ok_or(StreamError(6))?;
        Ok(Reader {
            inner: Arc::new(Inner(ptr)),
            ended: false,
        })
    }
}

unsafe fn text(ptr: *const std::ffi::c_char) -> Option<String> {
    if ptr.is_null() {
        None
    } else {
        Some(CStr::from_ptr(ptr).to_string_lossy().into_owned())
    }
}
struct ItemGuard(NonNull<sys::ReaderItemHandle>);
impl Drop for ItemGuard {
    fn drop(&mut self) {
        unsafe { sys::getmedia_item_release(self.0.as_ptr()) }
    }
}

impl Iterator for Reader {
    type Item = Result<ReaderItem, StreamError>;
    fn next(&mut self) -> Option<Self::Item> {
        if self.ended {
            return None;
        }
        let mut ptr = std::ptr::null_mut();
        let status = unsafe { sys::getmedia_reader_next(self.inner.0.as_ptr(), &mut ptr) };
        if status == 1 {
            self.ended = true;
            return None;
        }
        if status != 0 {
            self.ended = true;
            return Some(Err(StreamError(status)));
        }
        Some(unsafe { copy_item(ptr) })
    }
}
unsafe fn copy_item(ptr: *mut sys::ReaderItemHandle) -> Result<ReaderItem, StreamError> {
    let guard = ItemGuard(NonNull::new(ptr).ok_or(StreamError(6))?);
    let mut info: sys::ReaderItemInfo = std::mem::zeroed();
    info.struct_size = std::mem::size_of::<sys::ReaderItemInfo>() as u32;
    let status = sys::getmedia_item_get_info(guard.0.as_ptr(), &mut info);
    if status != 0 {
        return Err(StreamError(status));
    }
    if info.codec_extra_size > isize::MAX as usize {
        return Err(StreamError(8));
    }
    let extra = if info.codec_extra_size == 0 {
        vec![]
    } else {
        if info.codec_extra.is_null() {
            return Err(StreamError(6));
        }
        std::slice::from_raw_parts(info.codec_extra, info.codec_extra_size).to_vec()
    };
    let mut planes = Vec::new();
    for index in 0..info.plane_count {
        let mut size = 0usize;
        let mut stride = 0;
        let data = sys::getmedia_item_plane(guard.0.as_ptr(), index, &mut size, &mut stride);
        if data.is_null() || size > isize::MAX as usize {
            return Err(StreamError(7));
        }
        let (bytes, out_stride) = if stride < 0 {
            let row = stride.checked_neg().ok_or(StreamError(8))? as usize;
            if size % row != 0 {
                return Err(StreamError(7));
            }
            let mut bytes = Vec::with_capacity(size);
            for i in 0..size / row {
                bytes.extend_from_slice(std::slice::from_raw_parts(
                    data.offset(-((i * row) as isize)),
                    row,
                ));
            }
            (bytes, row as i32)
        } else {
            (std::slice::from_raw_parts(data, size).to_vec(), stride)
        };
        planes.push(ReaderPlane {
            data: bytes,
            stride: out_stride,
        });
    }
    Ok(ReaderItem {
        kind: match info.kind {
            1 => ReaderItemKind::Format,
            2 => ReaderItemKind::Packet,
            3 => ReaderItemKind::VideoFrame,
            4 => ReaderItemKind::AudioFrame,
            other => ReaderItemKind::Unknown(other),
        },
        media_kind: info.media_kind,
        track_index: info.track_index,
        source_index: info.source_index,
        pts_us: (info.has_pts != 0).then_some(info.pts_us),
        dts_us: (info.has_dts != 0).then_some(info.dts_us),
        duration_us: (info.has_duration != 0).then_some(info.duration_us),
        keyframe: info.keyframe != 0,
        width: info.width,
        height: info.height,
        sample_rate: info.sample_rate,
        channels: info.channels,
        samples: info.samples,
        codec: text(info.codec),
        format: text(info.format),
        channel_layout: text(info.channel_layout),
        codec_extra: extra,
        planes,
    })
}
