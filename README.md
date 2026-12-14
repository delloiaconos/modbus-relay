# modbus-realy

A Modbus TCP relay for slow devices. The relay uses a single connection to
read a block of data from the device and caches the result. Multiple clients
can read the cached block concurrently without waiting for the device to
respond to each request.

## Modbus TCP server

The Linux server uses libmodbus and POSIX threads. Install the build
dependencies on Debian or Ubuntu with the following command.

```sh
sudo apt install build-essential pkg-config libmodbus-dev
```

Build and run the server from the repository root.

```sh
cd modbus-relay-server
make
./modbus-realy-server --host 127.0.0.1 --port 1502 --size 1024
```

The example shows the defaults. `--host` sets the local bind address,
`--port` accepts 1–65535, and `--size` sets the number of 16-bit registers
(1–65536). With the defaults, register addresses run from 0 to 1023.

Each connection has a dedicated worker thread and libmodbus context.
Up to 256 clients can read the same block using function 03 (holding
registers) or 04 (input registers), up to 125 registers per request.
All unit IDs share the block. The standalone server initializes it to zero
and does not yet poll a device. Writes and other unsupported functions
return exception 01 (Illegal Function) and leave the block unchanged.

Run `make test` in the server directory to run the TCP tests with Python 3.

## Author

Salvatore Dello Iacono

## License

Licensed under the [GNU General Public License, version 3](LICENSE).
