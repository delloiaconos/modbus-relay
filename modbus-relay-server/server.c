#define _POSIX_C_SOURCE 200809L
#include "server.h"
#include "cache.h"

#include <errno.h>
#include <modbus.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>

enum { MAX_CLIENTS = 256, MBAP_LENGTH = 7 };

static sem_t slots;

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
    uint16_t values[MODBUS_MAX_READ_REGISTERS];
    if (cache_read(start, count, values) < 0)
        return modbus_reply_exception(ctx, request, MODBUS_EXCEPTION_ILLEGAL_DATA_ADDRESS);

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

int server_listen(const char *host, const char *port)
{
    if (sem_init(&slots, 0, MAX_CLIENTS) < 0) {
        perror("sem_init");
        return -1;
    }
    modbus_t *ctx = modbus_new_tcp_pi(host, port);
    if (!ctx) {
        perror("modbus_new_tcp_pi");
        return -1;
    }
    int listener = modbus_tcp_pi_listen(ctx, MAX_CLIENTS);
    if (listener < 0)
        fprintf(stderr, "Cannot listen: %s\n", modbus_strerror(errno));
    modbus_free(ctx);
    return listener;
}

void server_run(int listener, const char *host, const char *port)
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
