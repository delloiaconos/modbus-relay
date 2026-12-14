#ifndef RELAY_SERVER_H
#define RELAY_SERVER_H

int server_listen(const char *host, const char *port);
void server_run(int listener, const char *host, const char *port);

#endif
