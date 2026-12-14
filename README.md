# modbus-realy

A Modbus TCP relay for slow devices. The relay uses a single connection to
read a block of data from the device and caches the result. Multiple clients
can read the cached block concurrently without waiting for the device to
respond to each request.

## How the relay works

```mermaid
flowchart TB
    device["Slow device<br/>CLIENT_HOST:CLIENT_PORT"]
    subgraph Relay
        client["Polling client"] -->|Publishes complete blocks| cache[("Shared register cache")]
        server["Modbus TCP server<br/>SERVER_HOST:SERVER_PORT"] -->|Reads| cache
    end
    client -->|Polls over one connection| device
    readers["Multiple Modbus clients"] -->|Read requests| server
```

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
./modbus-realy-server --server-host 127.0.0.1 --server-port 1502 --server-size 1024
```

The example shows the defaults. `--server-host` sets the local bind address,
`--server-port` accepts 1–65535, and `--server-size` sets the number of 16-bit registers
(1–65536). With the defaults, register addresses run from 0 to 1023.

The server reads `SERVER_HOST`, `SERVER_PORT`, `SERVER_SIZE` and the
`CLIENT_` environment variables below both on Linux and in Docker.
Use lowercase command-line options and uppercase environment variables.
For each setting, a command-line argument takes priority over a nonempty
environment variable. Unset or empty variables use the default. For example,
`SERVER_SIZE=100 ./modbus-realy-server --server-size 200` serves 200 registers.

For existing Docker deployments, rename `HOST`, `PORT` and `SIZE` to their
`SERVER_` equivalents.

Each connection has a dedicated worker thread and libmodbus context.
Up to 256 clients can read the same block using function 03 (holding
registers) or 04 (input registers), up to 125 registers per request.
All unit IDs share the block. Writes and other unsupported functions
return exception 01 (Illegal Function) and leave the block unchanged.

Run `make test` in the server directory to run the TCP tests with Python 3.

## Device polling

Set `--client-host` to enable polling. This example reads holding registers
400–599 from the device every two seconds and serves them at local addresses
0–199. Addresses are zero-based.

```sh
./modbus-realy-server --server-size 200 --client-host 192.0.2.10 --client-port 502 \
  --client-baseaddr 400 --client-size 200 --client-interval-ms 2000
```

| CLI option | Docker variable | Default |
| --- | --- | --- |
| `--client-host` | `CLIENT_HOST` | Empty, polling disabled |
| `--client-port` | `CLIENT_PORT` | 502 |
| `--client-baseaddr` | `CLIENT_BASEADDR` | 0 |
| `--client-size` | `CLIENT_SIZE` | Server size |
| `--client-interval-ms` | `CLIENT_INTERVAL_MS` | 1000 ms |

The device block must fit in the local server and end at or before address 65535. The interval
accepts 1–86400000 ms and measures time between poll starts. Polls never overlap.

One worker reuses a single TCP connection and reads up to 125 registers per
FC03 request. The cache starts at zero and updates only after a complete poll.
Unused local registers stay zero. On failure, the relay logs the error, keeps
serving the last complete block and retries after one interval. Downstream
reads do not indicate whether the data is stale.

## Docker

Build the image from the repository root and publish the server on localhost.

```sh
docker build -t modbus-realy-server:local .
docker run --rm -p 127.0.0.1:502:502 modbus-realy-server:local
```

The Ubuntu 22.04 LTS image uses the following server defaults and accepts all
`CLIENT_` settings listed above.

| Variable | Default | Description |
| --- | --- | --- |
| `SERVER_HOST` | `0.0.0.0` | Bind address inside the container |
| `SERVER_PORT` | `502` | TCP port inside the container |
| `SERVER_SIZE` | `1024` | Number of 16-bit registers |

When changing `SERVER_PORT`, match the container port in the publish option.
For example, to serve 2048 registers on port 1502, run

```sh
docker run --rm -p 127.0.0.1:1502:1502 -e SERVER_PORT=1502 -e SERVER_SIZE=2048 modbus-realy-server:local
```

## Author

Salvatore Dello Iacono

## License

Licensed under the [GNU General Public License, version 3](LICENSE).
