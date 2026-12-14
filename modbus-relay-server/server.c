#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <getopt.h>
#include <modbus.h>
#include <pthread.h>
#include <semaphore.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

enum { MAX_CLIENTS = 256, MBAP_LENGTH = 7 };

static sem_t slots;
static uint16_t *cache;
static int capacity;

static pthread_mutex_t cache_lock = PTHREAD_MUTEX_INITIALIZER;

struct upstream {
    const char *host, *port;
    int base, size, interval_ms;
    uint16_t *pending;
    modbus_t *ctx;
};

static int refresh(struct upstream *device)
{
    for (int offset = 0; offset < device->size; ) {
        int n = device->size - offset;
        if (n > MODBUS_MAX_READ_REGISTERS)
            n = MODBUS_MAX_READ_REGISTERS;
        if (modbus_read_registers(device->ctx, device->base + offset, n,
                                  device->pending + offset) != n)
            return -1;
        offset += n;
    }

    // Publish only after every chunk has arrived.
    pthread_mutex_lock(&cache_lock);
    memcpy(cache, device->pending, device->size * sizeof(uint16_t));
    pthread_mutex_unlock(&cache_lock);
    return 0;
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
                        device->host, device->port, modbus_strerror(errno));
            failed = 1;
            if (connected)
                modbus_close(device->ctx);
            connected = 0;
            clock_gettime(CLOCK_MONOTONIC, &next);
        } else if (failed) {
            fprintf(stderr, "Device polling resumed.\n");
            failed = 0;
        }
        next.tv_sec += device->interval_ms / 1000;
        next.tv_nsec += (device->interval_ms % 1000) * 1000000L;
        if (next.tv_nsec >= 1000000000L) {
            next.tv_sec++;
            next.tv_nsec -= 1000000000L;
        }
        while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL) == EINTR)
            continue;
    }
    return NULL;
}

static int start_polling(struct upstream *device)
{
    device->pending = calloc(device->size, sizeof(uint16_t));
    device->ctx = modbus_new_tcp_pi(device->host, device->port);
    if (!device->pending || !device->ctx) {
        perror("Upstream setup");
        return -1;
    }
    modbus_set_response_timeout(device->ctx, 5, 0);
    pthread_t thread;
    int error = pthread_create(&thread, NULL, poll_device, device);
    if (error) {
        fprintf(stderr, "Polling thread creation failed: %s\n", strerror(error));
        return -1;
    }
    pthread_detach(thread);
    return 0;
}

// Frame by MBAP length so even unsupported functions consume exactly one
// request and truncated read PDUs cannot consume the next pipelined header.
static int receive_request(int fd, uint8_t *request)
{
    if (recv(fd, request, MBAP_LENGTH, MSG_WAITALL) != MBAP_LENGTH)
        return -1;

    int pdu = MODBUS_GET_INT16_FROM_INT8(request, 4) - 1; // Exclude unit ID
    if (MODBUS_GET_INT16_FROM_INT8(request, 2) != 0 ||
        pdu < 1 || pdu > MODBUS_TCP_MAX_ADU_LENGTH - MBAP_LENGTH)
        return -1;
    if (recv(fd, request + MBAP_LENGTH, pdu, MSG_WAITALL) != pdu)
        return -1;
    return MBAP_LENGTH + pdu;
}

static int respond(modbus_t *ctx, const uint8_t *request, int length)
{
    // Only read functions may access the shared mapping through libmodbus.
    uint8_t function = request[MBAP_LENGTH];
    if (function != MODBUS_FC_READ_HOLDING_REGISTERS &&
        function != MODBUS_FC_READ_INPUT_REGISTERS)
        return modbus_reply_exception(ctx, request, MODBUS_EXCEPTION_ILLEGAL_FUNCTION);
    if (length != MBAP_LENGTH + 5)
        return modbus_reply_exception(ctx, request, MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);

    // libmodbus 3.1.6 can flush queued requests on invalid quantities.
    int count = MODBUS_GET_INT16_FROM_INT8(request, MBAP_LENGTH + 3);
    if (count < 1 || count > MODBUS_MAX_READ_REGISTERS)
        return modbus_reply_exception(ctx, request, MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE);
    int start = MODBUS_GET_INT16_FROM_INT8(request, MBAP_LENGTH + 1);
    if (start + count > capacity)
        return modbus_reply_exception(ctx, request, MODBUS_EXCEPTION_ILLEGAL_DATA_ADDRESS);

    // Never hold the cache lock while sending to a potentially slow reader.
    uint16_t values[MODBUS_MAX_READ_REGISTERS];
    pthread_mutex_lock(&cache_lock);
    memcpy(values, cache + start, count * sizeof(uint16_t));
    pthread_mutex_unlock(&cache_lock);
    modbus_mapping_t snapshot = {
        .start_registers = start, .nb_registers = count, .tab_registers = values,
        .start_input_registers = start, .nb_input_registers = count,
        .tab_input_registers = values
    };
    return modbus_reply(ctx, request, length, &snapshot);
}

static void *serve_client(void *arg)
{
    modbus_t *ctx = arg;
    int fd = modbus_get_socket(ctx);
    uint8_t request[MODBUS_TCP_MAX_ADU_LENGTH];
    int length;

    while ((length = receive_request(fd, request)) > 0) {
        if (respond(ctx, request, length) < 0)
            break;
    }
    modbus_close(ctx);
    modbus_free(ctx);
    sem_post(&slots);
    return NULL;
}

static void serve(int listener, const char *host, const char *port)
{
    pthread_attr_t attr;
    int error = pthread_attr_init(&attr);
    if (!error)
        error = pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (error) {
        fprintf(stderr, "Thread setup failed: %s\n", strerror(error));
        return;
    }

    for (;;) {
        if (sem_wait(&slots) < 0) {
            if (errno == EINTR)
                continue;
            perror("sem_wait");
            break;
        }

        modbus_t *ctx = modbus_new_tcp_pi(host, port);
        if (!ctx) {
            perror("modbus_new_tcp_pi");
            break;
        }
        if (modbus_tcp_pi_accept(ctx, &listener) < 0) {
            int saved = errno;
            modbus_free(ctx);
            sem_post(&slots);
            if (saved == EINTR || saved == ECONNABORTED)
                continue;
            fprintf(stderr, "Accept failed: %s\n", modbus_strerror(saved));
            break;
        }

        pthread_t thread;
        error = pthread_create(&thread, &attr, serve_client, ctx);
        if (error) {
            fprintf(stderr, "Thread creation failed: %s\n", strerror(error));
            modbus_close(ctx);
            modbus_free(ctx);
            sem_post(&slots);
        }
    }
    pthread_attr_destroy(&attr);
}

static int number(const char *s, int limit)
{
    if (!*s || s[strspn(s, "0123456789")])
        return -1;
    unsigned long value = strtoul(s, NULL, 10);
    return value <= (unsigned long)limit ? (int)value : -1;
}

static const char *setting(const char *name, const char *fallback)
{
    const char *value = getenv(name);
    return value && *value ? value : fallback;
}

int main(int argc, char **argv)
{
    const char *host = setting("SERVER_HOST", "127.0.0.1");
    const char *port = setting("SERVER_PORT", "1502");
    const char *size = setting("SERVER_SIZE", "1024");
    const char *client_size = setting("CLIENT_SIZE", NULL);
    static struct upstream device;
    device.host = setting("CLIENT_HOST", "");
    device.port = setting("CLIENT_PORT", "502");
    device.base = number(setting("CLIENT_BASEADDR", "0"), 65535);
    device.interval_ms = number(setting("CLIENT_INTERVAL_MS", "1000"), 86400000);
    enum { CLIENT_HOST = 256, CLIENT_PORT, CLIENT_BASEADDR, CLIENT_SIZE, CLIENT_INTERVAL_MS };
    static const struct option options[] = {
        {"server-host", required_argument, NULL, 'H'},
        {"SERVER_HOST", required_argument, NULL, 'H'},
        {"host", required_argument, NULL, 'H'},
        {"server-port", required_argument, NULL, 'p'},
        {"SERVER_PORT", required_argument, NULL, 'p'},
        {"port", required_argument, NULL, 'p'},
        {"server-size", required_argument, NULL, 's'},
        {"SERVER_SIZE", required_argument, NULL, 's'},
        {"size", required_argument, NULL, 's'},
        {"client-host", required_argument, NULL, CLIENT_HOST},
        {"CLIENT_HOST", required_argument, NULL, CLIENT_HOST},
        {"client-port", required_argument, NULL, CLIENT_PORT},
        {"CLIENT_PORT", required_argument, NULL, CLIENT_PORT},
        {"client-baseaddr", required_argument, NULL, CLIENT_BASEADDR},
        {"CLIENT_BASEADDR", required_argument, NULL, CLIENT_BASEADDR},
        {"client-size", required_argument, NULL, CLIENT_SIZE},
        {"CLIENT_SIZE", required_argument, NULL, CLIENT_SIZE},
        {"client-interval-ms", required_argument, NULL, CLIENT_INTERVAL_MS},
        {"CLIENT_INTERVAL_MS", required_argument, NULL, CLIENT_INTERVAL_MS},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    int opt;
    while ((opt = getopt_long(argc, argv, "H:p:s:h", options, NULL)) != -1) {
        switch (opt) {
        case 'H': host = optarg; break;
        case 'p': port = optarg; break;
        case 's': size = optarg; break;
        case CLIENT_HOST: device.host = optarg; break;
        case CLIENT_PORT: device.port = optarg; break;
        case CLIENT_BASEADDR: device.base = number(optarg, 65535); break;
        case CLIENT_SIZE: client_size = optarg; break;
        case CLIENT_INTERVAL_MS: device.interval_ms = number(optarg, 86400000); break;
        default: goto usage;
        }
    }
    int count = number(size, 65536);
    device.size = client_size ? number(client_size, 65536) : count;
    if (optind != argc || !*host || number(port, 65535) < 1 || count < 1 ||
        number(device.port, 65535) < 1 || device.base < 0 || device.interval_ms < 1 ||
        device.size < 1 || device.size > count || device.base + device.size > 65536) {
usage:
        fprintf(opt == 'h' ? stdout : stderr,
                "Usage: %s [-H|--server-host HOST] [-p|--server-port 1..65535] "
                "[-s|--server-size 1..65536]\n"
                "  [--client-host HOST] [--client-port 502] [--client-baseaddr 0]\n"
                "  [--client-size SIZE] [--client-interval-ms 1000]\n"
                "Polling requires a client host. Client size defaults to server size.\n"
                "Environment: SERVER_HOST, SERVER_PORT, SERVER_SIZE, CLIENT_HOST,\n"
                "  CLIENT_PORT, CLIENT_BASEADDR, CLIENT_SIZE, CLIENT_INTERVAL_MS\n"
                "Defaults: 127.0.0.1, port 1502, 1024 registers\n", argv[0]);
        return opt == 'h' ? 0 : 2;
    }

    if (sem_init(&slots, 0, MAX_CLIENTS) < 0) {
        perror("sem_init");
        return 1;
    }
    // Both function codes read the same process-lifetime storage.
    cache = calloc(count, sizeof(uint16_t));
    if (!cache) {
        perror("calloc");
        return 1;
    }
    capacity = count;

    signal(SIGPIPE, SIG_IGN);
    modbus_t *ctx = modbus_new_tcp_pi(host, port);
    if (!ctx) {
        perror("modbus_new_tcp_pi");
        return 1;
    }
    int listener = modbus_tcp_pi_listen(ctx, MAX_CLIENTS);
    if (listener < 0) {
        fprintf(stderr, "Cannot listen: %s\n", modbus_strerror(errno));
        modbus_free(ctx);
        return 1;
    }
    modbus_free(ctx);
    if (*device.host && start_polling(&device) < 0) {
        close(listener);
        return 1;
    }
    fprintf(stderr, "Listening on %s port %s (%d registers)\n", host, port, count);
    serve(listener, host, port);
    close(listener);
    return 1;
}
