import os
import socket
from pathlib import Path
import struct
import subprocess
import time
import unittest

SERVER = "./modbus-realy-server"
ENV = {key: val for key, val in os.environ.items()
       if not key.startswith(("SERVER_", "CLIENT_"))}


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


class ServerCase(unittest.TestCase):
    def start(self, *options, settings=None):
        with socket.socket() as probe:
            probe.bind(("127.0.0.1", 0))
            self.address = probe.getsockname()
        env = ENV.copy()
        args = [SERVER]
        if settings is None:
            args.extend(["--server-host", self.address[0], "--server-port",
                         str(self.address[1]), "--server-size", "130"])
        else:
            env.update(SERVER_HOST=self.address[0], SERVER_PORT=str(self.address[1]),
                       SERVER_SIZE="130")
            env.update(settings)
        self.process = subprocess.Popen([*args, *options], env=env, stderr=subprocess.PIPE)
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


class PollingTests(ServerCase):
    def test_polling(self):
        listener = socket.socket()
        self.addCleanup(listener.close)
        listener.bind(("127.0.0.1", 0))
        listener.listen()
        listener.settimeout(3)
        self.start("--client-host", "127.0.0.1", "--client-port",
                   str(listener.getsockname()[1]), "--client-baseaddr", "400",
                   "--client-size", "127", "--client-interval-ms", "150",
                   settings={"CLIENT_HOST": "invalid.invalid", "CLIENT_PORT": "0",
                             "CLIENT_BASEADDR": "0", "CLIENT_SIZE": "1",
                             "CLIENT_INTERVAL_MS": "0"})
        reader = self.connect()
        other = self.connect()

        def accept():
            conn, _ = listener.accept()
            self.addCleanup(conn.close)
            conn.settimeout(3)
            return conn

        def request(start, count):
            data = receive(device, 12)
            self.assertEqual(data[7:], read(start, count))
            return data[:4] + struct.pack(">HBBB", 3 + count * 2, data[6], 3, count * 2)

        def check_cache(value):
            for sock, fc in [(reader, 3), (other, 4)]:
                sock.sendall(frame(8, read(124, 4, fc)))
                self.check_reply(sock, 8, bytes([fc, 8]) + struct.pack(">4H", value, value, value, 0))

        device = accept()
        first = request(400, 125)
        started = time.monotonic()
        device.sendall(first + b"\x12\x34" * 125)
        last = request(525, 2)
        check_cache(0)
        device.sendall(last + b"\x12\x34" * 2)
        first = request(400, 125)
        self.assertGreater(time.monotonic() - started, 0.09)
        device.sendall(first + b"\xab\xcd" * 125)
        request(525, 2)
        check_cache(0x1234)
        device.close()
        device = accept()
        check_cache(0x1234)
        device.sendall(request(400, 125) + b"\xab\xcd" * 125)
        device.sendall(request(525, 2) + b"\xab\xcd" * 2)
        request(400, 125)
        check_cache(0xabcd)

    def test_environment_and_cli_precedence(self):
        self.start("--server-size", "2", settings={"CLIENT_HOST": "", "SERVER_SIZE": "1"})
        reader = self.connect()
        reader.sendall(frame(1, read(1, 1)) + frame(2, read(2, 1)))
        self.check_reply(reader, 1, bytes([3, 2, 0, 0]))
        self.check_reply(reader, 2, bytes([131, 2]))

    def test_short_server_options(self):
        self.start("-s", "2", settings={"SERVER_SIZE": "1"})
        reader = self.connect()
        reader.sendall(frame(1, read(1, 1)))
        self.check_reply(reader, 1, bytes([3, 2, 0, 0]))

        # An invalid CLI port must override the valid environment value.
        result = subprocess.run([SERVER, "-p", "0"], env={**ENV, "SERVER_PORT": "1502"},
                                capture_output=True, timeout=2)
        self.assertEqual(result.returncode, 2)

    def test_empty_environment_uses_defaults(self):
        self.start(settings={"SERVER_SIZE": "", "CLIENT_SIZE": "", "CLIENT_HOST": ""})
        reader = self.connect()
        reader.sendall(frame(1, read(1023, 1)) + frame(2, read(1024, 1)))
        self.check_reply(reader, 1, bytes([3, 2, 0, 0]))
        self.check_reply(reader, 2, bytes([131, 2]))

    def test_removed_options_rejected(self):
        for option in ("--host", "--port", "--size",
                       "-H", "--SERVER_HOST", "--SERVER_PORT", "--SERVER_SIZE",
                       "--CLIENT_HOST", "--CLIENT_PORT", "--CLIENT_BASEADDR",
                       "--CLIENT_SIZE", "--CLIENT_INTERVAL_MS"):
            with self.subTest(option=option):
                result = subprocess.run([SERVER, option, "1", "--help"], env=ENV,
                                        capture_output=True, timeout=2)
                self.assertEqual(result.returncode, 2)

    def test_invalid_options(self):
        for options in [("--client-baseaddr", "65535", "--client-size", "2"),
                        ("--client-size", "131"), ("--client-port", "0"),
                        ("--client-interval-ms", "0"), ("--client-baseaddr", "-1")]:
            result = subprocess.run([SERVER, "--server-size", "130", *options], env=ENV,
                                    stderr=subprocess.PIPE, timeout=2)
            self.assertEqual(result.returncode, 2)


class ServerTests(ServerCase):
    def setUp(self):
        self.start()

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
