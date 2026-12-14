FROM ubuntu:22.04 AS build

RUN apt-get update && apt-get install -y --no-install-recommends \
        gcc libc6-dev make pkg-config libmodbus-dev \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /build
COPY modbus-relay-server/Makefile ./
COPY modbus-relay-server/include/ ./include/
COPY modbus-relay-server/src/ ./src/
RUN make

FROM build AS test
RUN apt-get update && apt-get install -y --no-install-recommends python3 \
    && rm -rf /var/lib/apt/lists/*
COPY modbus-relay-server/test_server.py ./
RUN make test

FROM ubuntu:22.04

RUN apt-get update && apt-get install -y --no-install-recommends libmodbus5 tini \
    && rm -rf /var/lib/apt/lists/*

COPY --from=test /build/modbus-realy-server /usr/local/bin/modbus-realy-server

ENV SERVER_HOST=0.0.0.0 SERVER_PORT=502 SERVER_SIZE=1024
ENV CLIENT_HOST="" CLIENT_PORT=502 CLIENT_BASEADDR=0 CLIENT_SIZE="" CLIENT_INTERVAL_MS=1000
EXPOSE 502/tcp

USER nobody
ENTRYPOINT ["/usr/bin/tini", "--", "/usr/local/bin/modbus-realy-server"]
