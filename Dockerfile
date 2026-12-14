FROM ubuntu:22.04 AS build

RUN apt-get update && apt-get install -y --no-install-recommends \
        gcc libc6-dev make pkg-config libmodbus-dev \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /build
COPY modbus-relay-server/Makefile modbus-relay-server/server.c ./
RUN make

FROM ubuntu:22.04

RUN apt-get update && apt-get install -y --no-install-recommends libmodbus5 tini \
    && rm -rf /var/lib/apt/lists/*

COPY --from=build /build/modbus-realy-server /usr/local/bin/modbus-realy-server

ENV HOST=0.0.0.0 PORT=502 SIZE=1024
ENV CLIENT_HOST="" CLIENT_PORT=502 CLIENT_BASEADDR=0 CLIENT_SIZE="" CLIENT_INTERVAL_MS=1000
EXPOSE 502/tcp

USER nobody
ENTRYPOINT ["/usr/bin/tini", "--"]
CMD ["sh", "-c", "exec modbus-realy-server --host \"$HOST\" --port \"$PORT\" --size \"$SIZE\" --client-host \"$CLIENT_HOST\" --client-port \"$CLIENT_PORT\" --client-baseaddr \"$CLIENT_BASEADDR\" --client-size \"${CLIENT_SIZE:-$SIZE}\" --client-interval-ms \"$CLIENT_INTERVAL_MS\""]
