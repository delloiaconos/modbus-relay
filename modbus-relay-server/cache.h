#ifndef __CACHE_H__
#define __CACHE_H__

#include <stdint.h>

// Initialize once before starting workers. Each transfer is atomic.
int cache_init(int count);
int cache_publish(const uint16_t *values, int count);
int cache_read(int start, int count, uint16_t *values);

#endif
