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
