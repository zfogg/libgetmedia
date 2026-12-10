//! Optional local FFmpeg operations. Paths must be valid UTF-8.
use crate::StreamError;
use libgetmedia_sys as sys;
use std::{ffi::CString, path::Path};

struct Progress<'a> {
    callback: &'a mut dyn FnMut(u64) -> bool,
    panic: Option<Box<dyn std::any::Any + Send>>,
}
unsafe extern "C" fn report(count: u64, user: *mut std::ffi::c_void) -> i32 {
    let state = &mut *(user as *mut Progress<'_>);
    match std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| (state.callback)(count))) {
        Ok(keep) => i32::from(keep),
        Err(payload) => {
            state.panic = Some(payload);
            0
        }
    }
}
fn path(value: &Path) -> Result<CString, StreamError> {
    CString::new(value.to_str().ok_or(StreamError(2))?).map_err(|_| StreamError(2))
}
fn run(
    input: &Path,
    second: Option<&Path>,
    output: &Path,
    container: Option<&str>,
    callback: Option<&mut dyn FnMut(u64) -> bool>,
) -> Result<(), StreamError> {
    let input = path(input)?;
    let second = second.map(path).transpose()?;
    let output = path(output)?;
    let container = container
        .map(CString::new)
        .transpose()
        .map_err(|_| StreamError(2))?;
    let mut state = callback.map(|callback| Progress {
        callback,
        panic: None,
    });
    let (function, userdata) = match state.as_mut() {
        Some(state) => (
            Some(report as unsafe extern "C" fn(u64, *mut std::ffi::c_void) -> i32),
            (state as *mut Progress<'_>).cast(),
        ),
        None => (None, std::ptr::null_mut()),
    };
    let status = unsafe {
        match (second, container) {
            (Some(second), Some(container)) => sys::getmedia_merge_files(
                input.as_ptr(),
                second.as_ptr(),
                output.as_ptr(),
                container.as_ptr(),
                function,
                userdata,
            ),
            (None, Some(container)) => sys::getmedia_remux_file(
                input.as_ptr(),
                output.as_ptr(),
                container.as_ptr(),
                function,
                userdata,
            ),
            (None, None) => sys::getmedia_convert_audio_to_wav(
                input.as_ptr(),
                output.as_ptr(),
                function,
                userdata,
            ),
            (Some(_), None) => unreachable!(),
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

/// Remux a local file without transcoding; output is replaced only on success.
/// Progress runs synchronously and returning false cancels the operation.
pub fn remux_file(
    input: &Path,
    output: &Path,
    container: &str,
    progress: Option<&mut dyn FnMut(u64) -> bool>,
) -> Result<(), StreamError> {
    run(input, None, output, Some(container), progress)
}

/// Merge the selected video and audio tracks of two local files atomically.
pub fn merge_files(
    video: &Path,
    audio: &Path,
    output: &Path,
    container: &str,
    progress: Option<&mut dyn FnMut(u64) -> bool>,
) -> Result<(), StreamError> {
    run(video, Some(audio), output, Some(container), progress)
}

/// Decode a local audio track to 16-bit PCM WAV atomically.
pub fn convert_audio_to_wav(
    input: &Path,
    output: &Path,
    progress: Option<&mut dyn FnMut(u64) -> bool>,
) -> Result<(), StreamError> {
    run(input, None, output, None, progress)
}
