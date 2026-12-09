#!/usr/bin/env python3
"""Exercise the CLI with bounded subprocesses, including a closed pipe."""

import subprocess
import sys
import threading
import queue

cli = sys.argv[1]


def run(*args: str) -> subprocess.CompletedProcess:
    return subprocess.run([cli, *args], capture_output=True, text=True, timeout=15)


assert run("--nth", "10").stdout == "29\n"
assert run("--to-nth", "5").stdout == "2\n3\n5\n7\n11\n"

# The first output must arrive while a much larger bounded traversal is still
# running, including when stdout is a pipe rather than a terminal.
stream = subprocess.Popen([cli, "--to-nth", "1000000000"], stdout=subprocess.PIPE)
lines = queue.Queue()
assert stream.stdout is not None
threading.Thread(
    target=lambda: lines.put(stream.stdout.readline()), daemon=True
).start()
try:
    assert lines.get(timeout=15).rstrip(b"\r\n") == b"2"
    assert stream.poll() is None
finally:
    stream.terminate()
    stream.wait(timeout=15)
    stream.stdout.close()
assert "Usage:" in run("--help").stdout
version = run("--version")
assert (
    version.returncode == 0
    and version.stdout.strip()
    and len(version.stdout.splitlines()) == 1
)
for args in [
    ("--nth", "0"),
    ("--nth", "-1"),
    ("--nth", "1x"),
    ("--nth", "18446744073709551616"),
    ("--nth", "2", "--to-nth", "3"),
]:
    result = run(*args)
    assert result.returncode != 0 and result.stderr, args

process = subprocess.Popen([cli], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
assert process.stdout is not None
consumer = subprocess.Popen(
    [
        sys.executable,
        "-c",
        "import sys; [sys.stdout.buffer.write(sys.stdin.buffer.readline()) for _ in range(10)]",
    ],
    stdin=process.stdout,
    stdout=subprocess.PIPE,
    stderr=subprocess.PIPE,
)
process.stdout.close()
try:
    actual, errors = consumer.communicate(timeout=15)
    assert consumer.returncode == 0, errors
    assert actual.decode().splitlines() == [
        str(p) for p in (2, 3, 5, 7, 11, 13, 17, 19, 23, 29)
    ]
    process.wait(timeout=15)
finally:
    if consumer.poll() is None:
        consumer.kill()
        consumer.wait()
    if process.poll() is None:
        process.kill()
        process.wait()
