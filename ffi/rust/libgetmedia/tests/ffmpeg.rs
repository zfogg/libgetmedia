#![cfg(feature = "ffmpeg")]

use libgetmedia::{convert_audio_to_wav, merge_files};
use std::{path::Path, process::Command};

#[test]
fn merges_local_tracks_and_preserves_cancelled_output() {
    if Command::new("ffmpeg").arg("-version").output().is_err() {
        return;
    }
    let dir = std::env::temp_dir().join(format!(
        "getmedia-merge-{}-{}",
        std::process::id(),
        std::time::SystemTime::now()
            .duration_since(std::time::UNIX_EPOCH)
            .unwrap()
            .as_nanos()
    ));
    std::fs::create_dir(&dir).unwrap();
    let video = dir.join("video.mp4");
    let audio = dir.join("audio.m4a");
    let output = dir.join("out.mp4");
    let converted = dir.join("converted.wav");
    fn generate(source: &str, codec: &str, output: &Path) {
        assert!(Command::new("ffmpeg")
            .args([
                "-nostdin",
                "-hide_banner",
                "-loglevel",
                "error",
                "-f",
                "lavfi",
                "-i",
                source,
                "-t",
                "1",
                "-c",
                codec
            ])
            .arg(output)
            .status()
            .unwrap()
            .success());
    }
    generate("testsrc=size=32x32:rate=5", "mpeg4", &video);
    generate("sine=frequency=440:sample_rate=8000", "aac", &audio);
    std::fs::write(&output, b"keep").unwrap();
    assert!(merge_files(&video, &audio, &output, "mp4", Some(&mut |_| false)).is_err());
    assert_eq!(std::fs::read(&output).unwrap(), b"keep");
    merge_files(&video, &audio, &output, "mp4", None).unwrap();
    assert!(std::fs::metadata(&output).unwrap().len() > 4);
    convert_audio_to_wav(&audio, &converted, None).unwrap();
    assert!(std::fs::metadata(&converted).unwrap().len() > 44);
    std::fs::remove_file(video).unwrap();
    std::fs::remove_file(audio).unwrap();
    std::fs::remove_file(output).unwrap();
    std::fs::remove_file(converted).unwrap();
    std::fs::remove_dir(dir).unwrap();
}
