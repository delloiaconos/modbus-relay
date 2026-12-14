#define _POSIX_C_SOURCE 200809L
#include "cache.h"
#include "client.h"
#include "server.h"

#include <getopt.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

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
    struct client_config device;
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

    if (cache_init(count) < 0) {
        perror("cache_init");
        return 1;
    }
    signal(SIGPIPE, SIG_IGN);
    int listener = server_listen(host, port);
    if (listener < 0)
        return 1;
    if (*device.host && client_start(&device) < 0) {
        close(listener);
        return 1;
    }
    fprintf(stderr, "Listening on %s port %s (%d registers)\n", host, port, count);
    server_run(listener, host, port);
    close(listener);
    return 1;
}
