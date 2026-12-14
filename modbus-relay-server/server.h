#ifndef __SERVER_H__
#define __SERVER_H__

int server_listen(const char *host, const char *port);
void server_run(int listener, const char *host, const char *port);

#endif
