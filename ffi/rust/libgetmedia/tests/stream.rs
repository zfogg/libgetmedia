#![cfg(feature = "experimental-http")]

use libgetmedia::{Client, DownloadOptions, DownloadTransport};
use std::{
    io::{Read, Seek, SeekFrom, Write},
    net::TcpListener,
    sync::mpsc,
    thread,
    time::Duration,
};

fn server(body: Vec<u8>, delay: Duration) -> (String, thread::JoinHandle<()>, mpsc::Receiver<()>) {
    let listener = TcpListener::bind("127.0.0.1:0").unwrap();
    let address = listener.local_addr().unwrap();
    let (started, receiver) = mpsc::channel();
    let worker = thread::spawn(move || {
        let (mut socket, _) = listener.accept().unwrap();
        started.send(()).unwrap();
        let mut request = [0; 1024];
        let _ = socket.read(&mut request);
        thread::sleep(delay);
        let header = format!(
            "HTTP/1.1 200 OK\r\nContent-Length: {}\r\nConnection: close\r\n\r\n",
            body.len()
        );
        let _ = socket.write_all(header.as_bytes());
        let _ = socket.write_all(&body);
    });
    (format!("http://{address}/"), worker, receiver)
}

#[test]
fn reads_bounded_stream_and_closes() {
    let bytes: Vec<u8> = (0..300_000).map(|i| (i % 251) as u8).collect();
    let (url, server, _started) = server(bytes.clone(), Duration::ZERO);
    let client = Client::new(true).unwrap();
    let mut stream = client.open_stream(&url, 5000, 16384).unwrap();
    let mut output = Vec::new();
    stream.read_to_end(&mut output).unwrap();
    assert_eq!(output, bytes);
    drop(stream);
    drop(client);
    server.join().unwrap();
}

#[test]
fn atomic_download_reports_progress_and_cleans_up_on_cancel_or_panic() {
    let directory = std::env::temp_dir().join(format!(
        "getmedia-rust-download-{}-{}",
        std::process::id(),
        std::time::SystemTime::now()
            .duration_since(std::time::UNIX_EPOCH)
            .unwrap()
            .as_nanos()
    ));
    std::fs::create_dir(&directory).unwrap();
    let output = directory.join("output");
    let client = Client::new(true).unwrap();
    let options = DownloadOptions::default();
    let (url, worker, _started) = server(b"complete".to_vec(), Duration::ZERO);
    let mut progress = Vec::new();
    client
        .download_file(
            &url,
            &output,
            &options,
            Some(&mut |n| {
                progress.push(n);
                true
            }),
        )
        .unwrap();
    worker.join().unwrap();
    assert_eq!(std::fs::read(&output).unwrap(), b"complete");
    assert_eq!(progress.last(), Some(&8));

    let (url, worker, _started) = server(b"replacement".to_vec(), Duration::ZERO);
    assert_eq!(
        client
            .download_file(&url, &output, &options, Some(&mut |_| false))
            .unwrap_err()
            .0,
        3
    );
    worker.join().unwrap();
    assert_eq!(std::fs::read(&output).unwrap(), b"complete");

    let (url, worker, _started) = server(b"replacement".to_vec(), Duration::ZERO);
    let result = std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| {
        let _ = client.download_file(
            &url,
            &output,
            &options,
            Some(&mut |_| panic!("progress panic")),
        );
    }));
    worker.join().unwrap();
    assert!(result.is_err());
    assert_eq!(std::fs::read(&output).unwrap(), b"complete");
    assert_eq!(std::fs::read_dir(&directory).unwrap().count(), 1);
    std::fs::remove_file(output).unwrap();
    std::fs::remove_dir(directory).unwrap();
}

fn resume_server(etag: &'static str) -> (String, thread::JoinHandle<()>) {
    let listener = TcpListener::bind("127.0.0.1:0").unwrap();
    let address = listener.local_addr().unwrap();
    let worker = thread::spawn(move || {
        let (mut socket, _) = listener.accept().unwrap();
        let mut request = [0; 4096];
        let count = socket.read(&mut request).unwrap();
        let request = String::from_utf8_lossy(&request[..count]).to_ascii_lowercase();
        assert!(request.contains("range: bytes=3-7"));
        assert!(request.contains("if-range: \"v1\""));
        let _ = write!(socket, "HTTP/1.1 206 Partial Content\r\nContent-Length: 5\r\nContent-Range: bytes 3-7/8\r\nETag: {etag}\r\nConnection: close\r\n\r\nplete");
    });
    (format!("http://{address}/"), worker)
}

#[test]
fn seekable_stream_reads_validated_ranges() {
    let listener = TcpListener::bind("127.0.0.1:0").unwrap();
    let address = listener.local_addr().unwrap();
    let worker = thread::spawn(move || {
        for _ in 0..3 {
            let (mut socket, _) = listener.accept().unwrap();
            let mut request = [0; 4096];
            let count = socket.read(&mut request).unwrap();
            let headers = String::from_utf8_lossy(&request[..count]).to_ascii_lowercase();
            let (start, end) = if headers.contains("range: bytes=0-0") {
                (0, 0)
            } else if headers.contains("range: bytes=0-7") {
                (0, 7)
            } else if headers.contains("range: bytes=5-7") {
                (5, 7)
            } else {
                panic!("unexpected range: {headers}")
            };
            let body = &b"complete"[start..=end];
            let header = format!("HTTP/1.1 206 Partial Content\r\nContent-Length: {}\r\nContent-Range: bytes {start}-{end}/8\r\nETag: \"v1\"\r\nConnection: close\r\n\r\n", body.len());
            let _ = socket.write_all(header.as_bytes());
            let _ = socket.write_all(body);
        }
    });
    let client = Client::new(true).unwrap();
    let mut stream = client
        .open_seekable_stream(&format!("http://{address}/"), 5000, 16384)
        .unwrap();
    let mut bytes = [0; 3];
    stream.read_exact(&mut bytes).unwrap();
    assert_eq!(&bytes, b"com");
    assert_eq!(stream.seek(SeekFrom::End(-3)).unwrap(), 5);
    stream.read_exact(&mut bytes).unwrap();
    assert_eq!(&bytes, b"ete");
    assert!(stream.seek(SeekFrom::Start(9)).is_err());
    worker.join().unwrap();
}

#[test]
fn probes_resume_metadata_as_opaque_bytes() {
    let listener = TcpListener::bind("127.0.0.1:0").unwrap();
    let address = listener.local_addr().unwrap();
    let worker = thread::spawn(move || {
        let (mut socket, _) = listener.accept().unwrap();
        let mut request = [0; 4096];
        let count = socket.read(&mut request).unwrap();
        assert!(String::from_utf8_lossy(&request[..count])
            .to_ascii_lowercase()
            .contains("range: bytes=0-0"));
        socket.write_all(b"HTTP/1.1 206 Partial Content\r\nContent-Length: 1\r\nContent-Range: bytes 0-0/8\r\nETag: \"\x80\"\r\nConnection: close\r\n\r\nc").unwrap();
    });
    let client = Client::new(true).unwrap();
    let metadata = client
        .probe_download(&format!("http://{address}/"), 5000)
        .unwrap();
    assert_eq!(metadata.total_bytes, 8);
    assert_eq!(metadata.strong_etag, b"\"\x80\"");
    worker.join().unwrap();
}

#[test]
fn resume_checks_validator_and_preserves_prefix_on_failure() {
    let directory = std::env::temp_dir().join(format!(
        "getmedia-resume-{}-{}",
        std::process::id(),
        std::time::SystemTime::now()
            .duration_since(std::time::UNIX_EPOCH)
            .unwrap()
            .as_nanos()
    ));
    std::fs::create_dir(&directory).unwrap();
    let output = directory.join("media");
    std::fs::write(&output, b"com").unwrap();
    let client = Client::new(true).unwrap();
    let options = DownloadOptions::default();
    let (url, worker) = resume_server("\"other\"");
    assert!(client
        .resume_file(&url, &output, &output, 8, "\"v1\"", &options, None)
        .is_err());
    worker.join().unwrap();
    assert_eq!(std::fs::read(&output).unwrap(), b"com");
    let (url, worker) = resume_server("\"v1\"");
    let mut last = 0;
    client
        .resume_file(
            &url,
            &output,
            &output,
            8,
            b"\"v1\"",
            &options,
            Some(&mut |n| {
                last = n;
                true
            }),
        )
        .unwrap();
    worker.join().unwrap();
    assert_eq!(std::fs::read(&output).unwrap(), b"complete");
    assert_eq!(last, 8);
    std::fs::remove_file(output).unwrap();
    std::fs::remove_dir(directory).unwrap();
}

#[test]
fn context_shutdown_cancels_stream() {
    let (url, server, started) = server(vec![1], Duration::from_millis(300));
    let client = Client::new(true).unwrap();
    let mut stream = client.open_stream(&url, 5000, 16384).unwrap();
    started.recv_timeout(Duration::from_secs(5)).unwrap();
    drop(client);
    assert_eq!(
        stream.read(&mut [0; 1]).unwrap_err().kind(),
        std::io::ErrorKind::Interrupted
    );
    drop(stream);
    server.join().unwrap();
}

fn segmented_server(dash: bool) -> (String, thread::JoinHandle<()>) {
    let listener = TcpListener::bind("127.0.0.1:0").unwrap();
    let address = listener.local_addr().unwrap();
    let worker = thread::spawn(move || {
        for _ in 0..3 {
            let (mut socket, _) = listener.accept().unwrap();
            let mut request = [0; 2048];
            let count = socket.read(&mut request).unwrap();
            let request = String::from_utf8_lossy(&request[..count]);
            let body = if request.starts_with("GET /manifest ") {
                if dash {
                    "<MPD xmlns='urn:mpeg:dash:schema:mpd:2011'><Period><AdaptationSet><Representation id='video'><SegmentList><Initialization sourceURL='one'/><SegmentURL media='two'/></SegmentList></Representation></AdaptationSet></Period></MPD>"
                } else {
                    "#EXTM3U\n#EXT-X-TARGETDURATION:2\n#EXTINF:1,\none\n#EXTINF:1,\ntwo\n#EXT-X-ENDLIST\n"
                }
            } else if request.starts_with("GET /one ") {
                "first-"
            } else {
                "second"
            };
            write!(
                socket,
                "HTTP/1.1 200 OK\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{}",
                body.len(),
                body
            )
            .unwrap();
        }
    });
    (format!("http://{address}/manifest"), worker)
}

#[test]
fn reads_hls_and_dash_representations() {
    for dash in [false, true] {
        let (url, server) = segmented_server(dash);
        let client = Client::new(true).unwrap();
        let mut stream = if dash {
            client
                .open_dash(&url, Some("video"), 5000, 2, 1024)
                .unwrap()
        } else {
            client.open_hls(&url, 5000, 2, 1024).unwrap()
        };
        let mut output = Vec::new();
        stream.read_to_end(&mut output).unwrap();
        assert_eq!(output, b"first-second");
        drop(stream);
        drop(client);
        server.join().unwrap();
    }
}

#[test]
fn downloads_hls_and_dash() {
    let directory = std::env::temp_dir().join(format!(
        "getmedia-rust-segments-{}-{}",
        std::process::id(),
        std::time::SystemTime::now()
            .duration_since(std::time::UNIX_EPOCH)
            .unwrap()
            .as_nanos()
    ));
    std::fs::create_dir(&directory).unwrap();
    let path = directory.join("media");
    let client = Client::new(true).unwrap();
    for dash in [false, true] {
        let (url, worker) = segmented_server(dash);
        let options = DownloadOptions {
            transport: if dash {
                DownloadTransport::Dash
            } else {
                DownloadTransport::Hls
            },
            representation_id: dash.then(|| "video".to_owned()),
            timeout_ms: 5000,
            parallelism: 2,
            max_segment_bytes: 1024,
        };
        client.download_file(&url, &path, &options, None).unwrap();
        worker.join().unwrap();
        assert_eq!(std::fs::read(&path).unwrap(), b"first-second");
    }
    std::fs::remove_file(path).unwrap();
    std::fs::remove_dir(directory).unwrap();
}
