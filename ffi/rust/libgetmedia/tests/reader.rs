use libgetmedia::{Client, ReaderItemKind, ReaderMode, ReaderOptions, StreamError};
use std::{
    io::{Read, Write},
    net::TcpListener,
    sync::{
        atomic::{AtomicBool, Ordering},
        Arc,
    },
    thread,
    time::Duration,
};

fn silent_wav() -> Vec<u8> {
    let mut bytes = Vec::new();
    bytes.extend_from_slice(b"RIFF");
    bytes.extend_from_slice(&(1636u32).to_le_bytes());
    bytes.extend_from_slice(b"WAVEfmt ");
    bytes.extend_from_slice(&(16u32).to_le_bytes());
    bytes.extend_from_slice(&(1u16).to_le_bytes());
    bytes.extend_from_slice(&(1u16).to_le_bytes());
    bytes.extend_from_slice(&(8000u32).to_le_bytes());
    bytes.extend_from_slice(&(16000u32).to_le_bytes());
    bytes.extend_from_slice(&(2u16).to_le_bytes());
    bytes.extend_from_slice(&(16u16).to_le_bytes());
    bytes.extend_from_slice(b"data");
    bytes.extend_from_slice(&(1600u32).to_le_bytes());
    bytes.resize(1644, 0);
    bytes
}

#[test]
fn reader_decodes_silent_audio() {
    let listener = TcpListener::bind("127.0.0.1:0").unwrap();
    listener.set_nonblocking(true).unwrap();
    let addr = listener.local_addr().unwrap();
    let stop = Arc::new(AtomicBool::new(false));
    let flag = stop.clone();
    let worker = thread::spawn(move || {
        while !flag.load(Ordering::Relaxed) {
            match listener.accept() {
                Ok((mut stream, _)) => {
                    let mut request = [0u8; 2048];
                    let _ = stream.read(&mut request);
                    let body = silent_wav();
                    let header = format!(
                        "HTTP/1.1 200 OK\r\nContent-Length: {}\r\nConnection: close\r\n\r\n",
                        body.len()
                    );
                    let _ = stream.write_all(header.as_bytes());
                    let _ = stream.write_all(&body);
                }
                Err(e) if e.kind() == std::io::ErrorKind::WouldBlock => {
                    thread::sleep(Duration::from_millis(5))
                }
                Err(_) => break,
            }
        }
    });
    let client = Client::new(true).unwrap();
    let options = ReaderOptions {
        video: ReaderMode::Disabled,
        audio: ReaderMode::Decoded,
        ..Default::default()
    };
    match client.open_reader(&format!("http://{addr}/audio.wav"), &options) {
        Ok(mut reader) => {
            let mut formats = 0;
            let mut samples = 0;
            for item in &mut reader {
                let item = item.unwrap();
                if item.kind == ReaderItemKind::Format {
                    formats += 1;
                    assert_eq!(item.sample_rate, 8000);
                    assert_eq!(item.channels, 1);
                }
                if item.kind == ReaderItemKind::AudioFrame {
                    samples += item.samples;
                    assert!(!item.planes.is_empty());
                    assert!(!item.planes[0].data.is_empty());
                }
            }
            assert_eq!(formats, 1);
            assert_eq!(samples, 800);
        }
        Err(StreamError(7)) => eprintln!("FFmpeg reader unavailable"),
        Err(error) => panic!("reader failed: {error}"),
    }
    stop.store(true, Ordering::Relaxed);
    worker.join().unwrap();
}
