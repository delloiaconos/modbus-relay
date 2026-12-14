#ifndef __CLIENT_H__
#define __CLIENT_H__

struct client_config {
    const char *host, *port;
    int base, size, interval_ms;
};

// Start the single upstream polling thread for the lifetime of the relay.
int client_start(const struct client_config *config);

#endif
