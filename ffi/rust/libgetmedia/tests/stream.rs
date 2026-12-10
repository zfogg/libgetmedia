#![cfg(feature = "experimental-http")]

use libgetmedia::Client;
use std::{
    io::{Read, Write},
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
