# SPDX-License-Identifier: Apache-2.0
"""Run the standalone SDK demo against an independent wire-format fixture."""
import socket
import struct
import subprocess
import sys
import time


class Reader:
    def __init__(self, sock):
        sock.settimeout(0.1)
        self.sock = sock
        self.buf = bytearray()
        self.threads = set()
        self.sites = set()
        self.events = set()
        self.kinds = set()
        self.drops = 0
        self.last_tick = {}

    def next(self):
        while True:
            if len(self.buf) >= 12:
                magic, version, kind, nbytes = struct.unpack_from("<4sHHI", self.buf)
                assert (magic, version) == (b"FSCP", 1) and nbytes <= 65536
                if len(self.buf) >= 12 + nbytes:
                    payload = bytes(self.buf[12:12 + nbytes])
                    del self.buf[:12 + nbytes]
                    return kind, payload
            try:
                data = self.sock.recv(8192)
            except socket.timeout:
                return None, b""
            assert data, "unexpected disconnect"
            self.buf.extend(data)

    def hello(self):
        until = time.monotonic() + 1
        while time.monotonic() < until:
            kind, p = self.next()
            if kind is not None:
                assert kind == 1 and p[16:] == b"sdk integration"
                hz, origin = struct.unpack_from("<QQ", p)
                assert hz == 1_000_000_000 and origin > 0
                return origin
        raise AssertionError("missing HELLO")

    def collect(self, seconds):
        until = time.monotonic() + seconds
        count = 0
        while time.monotonic() < until:
            kind, p = self.next()
            if kind == 2:
                self.threads.add(struct.unpack_from("<I", p)[0])
            elif kind == 3:
                site_id, line, name_len = struct.unpack_from("<HIH", p)
                assert site_id and line and name_len <= 255 and p[8 + name_len:]
                self.sites.add(site_id)
            elif kind == 4:
                tid = struct.unpack_from("<I", p)[0]
                assert tid in self.threads
                for tick, arg, site, event, padding in struct.iter_unpack("<QiHBB", p[4:]):
                    assert tick >= self.last_tick.get(tid, 0) and padding == 0
                    assert event in (1, 2, 3, 4, 5) and (site in self.sites if event in (1, 4, 5) else site == 0)
                    if event == 4:
                        assert arg == -7
                    self.last_tick[tid] = tick
                    self.kinds.add(event)
                    self.events.add(tid)
                    count += 1
            elif kind == 5:
                tid, drops = struct.unpack("<IQ", p)
                assert (tid == 0 or tid in self.threads) and drops > 0
                self.drops += drops
            else:
                assert kind is None
        return count


def control(sock, enabled):
    packet = struct.pack("<4sHHIB", b"FSCP", 1, 6, 1, enabled)
    sock.sendall(packet[:7])
    sock.sendall(packet[7:])


def main(executable):
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        listener.listen(2)
        listener.settimeout(3)
        port = listener.getsockname()[1]
        with subprocess.Popen([executable, str(port)], stdin=subprocess.PIPE) as app:
            try:
                sock, _ = listener.accept()
                with sock:
                    reader = Reader(sock)
                    origin = reader.hello()
                    assert reader.collect(0.15) > 0
                    assert len(reader.events) == 3 and reader.kinds == {1, 2, 3, 4, 5}
                    assert reader.drops > 0, "overflow did not increment drop counts"
                    control(sock, 0)
                    reader.collect(0.10)  # allow in-flight event packets
                    assert reader.collect(0.12) == 0
                    control(sock, 1)
                    assert reader.collect(0.12) > 0
                sock, _ = listener.accept()
                with sock:
                    reader = Reader(sock)
                    assert reader.hello() == origin
                    assert reader.collect(0.15) > 0
                    assert len(reader.events) == 3 and reader.sites
                    # Request shutdown only after the reconnect assertions. Keep
                    # the peer open and drain to EOF so a final flush won't stall.
                    app.stdin.write(b"q")
                    app.stdin.flush()
                    until = time.monotonic() + 3
                    while True:
                        remaining = until - time.monotonic()
                        if remaining <= 0:
                            raise AssertionError("SDK did not close the connection on shutdown")
                        sock.settimeout(remaining)
                        if not sock.recv(8192):
                            break
                    until = time.monotonic() + 3
                    while app.poll() is None and time.monotonic() < until:
                        time.sleep(0.01)
                    assert app.returncode == 0, "SDK fixture did not exit cleanly"
            finally:
                if app.poll() is None:
                    app.kill()


if __name__ == "__main__":
    main(sys.argv[1])
