import socket
from pathlib import Path
import struct
import subprocess
import unittest

SERVER = "./modbus-realy-server"


def frame(tx, pdu):
    return struct.pack(">HHHB", tx, 0, len(pdu) + 1, 17) + pdu


def read(start, count, function=3):
    return struct.pack(">BHH", function, start, count)


def receive(sock, size):
    data = bytearray()
    while len(data) < size:
        part = sock.recv(size - len(data))
        if not part:
            raise EOFError("unexpected disconnect")
        data.extend(part)
    return bytes(data)


class ServerTests(unittest.TestCase):
    def setUp(self):
        with socket.socket() as probe:
            probe.bind(("127.0.0.1", 0))
            self.address = probe.getsockname()
        self.process = subprocess.Popen(
            [SERVER, "--host", self.address[0], "--port", str(self.address[1]),
             "--size", "130"], stderr=subprocess.PIPE)
        self.addCleanup(self.stop)
        self.assertIn(b"Listening", self.process.stderr.readline())

    def stop(self):
        self.process.terminate()
        self.process.wait(timeout=3)
        self.process.stderr.close()

    def connect(self):
        sock = socket.create_connection(self.address, timeout=2)
        self.addCleanup(sock.close)
        return sock

    def check_reply(self, sock, tx, pdu):
        expected = frame(tx, pdu)
        self.assertEqual(receive(sock, len(expected)), expected)

    def test_fragmented_and_pipelined(self):
        slow = self.connect()
        request = frame(513, read(129, 1))
        slow.sendall(request[:4])
        others = [self.connect() for _ in range(12)]
        for sock in others:
            sock.sendall(frame(1, read(5, 125)) + frame(2, read(0, 2, 4)))
        for sock in others:
            self.check_reply(sock, 1, bytes([3, 250]) + bytes(250))
            self.check_reply(sock, 2, bytes([4, 4]) + bytes(4))
        tasks = Path(f"/proc/{self.process.pid}/task")
        self.assertGreaterEqual(len(list(tasks.iterdir())), len(others) + 2)
        slow.sendall(request[4:])
        self.check_reply(slow, 513, bytes([3, 2, 0, 0]))

    def test_writes(self):
        writer, reader = self.connect(), self.connect()
        for tx, data in enumerate(["05 0000 ff00", "06 0000 ffff",
                                   "0f 0000 0001 01 01", "10 0000 0001 02 ffff",
                                   "16 0000 0000 ffff", "17 0000 0001 0000 0001 02 ffff"]):
            pdu = bytes.fromhex(data)
            writer.sendall(frame(tx, pdu))
            self.check_reply(writer, tx, bytes([pdu[0] | 128, 1]))
            reader.sendall(frame(tx, read(0, 1)))
            self.check_reply(reader, tx, bytes([3, 2, 0, 0]))

    def test_bad_reads(self):
        sock = self.connect()
        for request, code in [(read(129, 2), 2), (read(65535, 2), 2),
                              (read(0, 0), 3), (read(0, 126), 3), (bytes([3]), 3)]:
            sock.sendall(frame(7, request))
            self.check_reply(sock, 7, bytes([131, code]))

    def test_pipelined_error(self):
        sock = self.connect()
        sock.sendall(frame(1, read(0, 126)) + frame(2, read(0, 1)))
        self.check_reply(sock, 1, bytes([131, 3]))
        self.check_reply(sock, 2, bytes([3, 2, 0, 0]))

    def test_bad_headers(self):
        for protocol, length in [(1, 6), (0, 1), (0, 255)]:
            sock = self.connect()
            sock.sendall(struct.pack(">HHHB", 42, protocol, length, 1))
            self.assertEqual(sock.recv(1), b"")
        self.connect()


if __name__ == "__main__":
    unittest.main()
