#define _POSIX_C_SOURCE 200809L
#include "client.h"
#include "cache.h"

#include <errno.h>
#include <modbus.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

struct upstream {
    struct client_config config;
    uint16_t *pending;
    modbus_t *ctx;
};

static int refresh(struct upstream *device)
{
    for (int offset = 0; offset < device->config.size; ) {
        int n = device->config.size - offset;
        if (n > MODBUS_MAX_READ_REGISTERS)
            n = MODBUS_MAX_READ_REGISTERS;
        if (modbus_read_registers(device->ctx, device->config.base + offset, n,
                                  device->pending + offset) != n)
            return -1;
        offset += n;
    }

    // Publish only after every chunk has arrived.
    return cache_publish(device->pending, device->config.size);
}

static void *poll_device(void *arg)
{
    struct upstream *device = arg;
    int connected = 0, failed = 0;
    for (;;) {
        struct timespec next;
        clock_gettime(CLOCK_MONOTONIC, &next);
        if (!connected)
            connected = modbus_connect(device->ctx) == 0;
        if (!connected || refresh(device) < 0) {
            if (!failed)
                fprintf(stderr, "Polling %s:%s failed: %s. Retrying.\n",
                        device->config.host, device->config.port, modbus_strerror(errno));
            failed = 1;
            if (connected)
                modbus_close(device->ctx);
            connected = 0;
            clock_gettime(CLOCK_MONOTONIC, &next);
        } else if (failed) {
            fprintf(stderr, "Device polling resumed.\n");
            failed = 0;
        }
        next.tv_sec += device->config.interval_ms / 1000;
        next.tv_nsec += (device->config.interval_ms % 1000) * 1000000L;
        if (next.tv_nsec >= 1000000000L) {
            next.tv_sec++;
            next.tv_nsec -= 1000000000L;
        }
        while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL) == EINTR)
            continue;
    }
    return NULL;
}

int client_start(const struct client_config *config)
{
    static struct upstream device;
    device.config = *config;
    device.pending = calloc(config->size, sizeof(uint16_t));
    device.ctx = modbus_new_tcp_pi(config->host, config->port);
    if (!device.pending || !device.ctx) {
        perror("Upstream setup");
        return -1;
    }
    modbus_set_response_timeout(device.ctx, 5, 0);
    pthread_t thread;
    int error = pthread_create(&thread, NULL, poll_device, &device);
    if (error) {
        fprintf(stderr, "Polling thread creation failed: %s\n", strerror(error));
        return -1;
    }
    pthread_detach(thread);
    return 0;
}
