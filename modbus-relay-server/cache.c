#include "cache.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static uint16_t *registers;
static int capacity;

int cache_init(int count)
{
    registers = calloc(count, sizeof(*registers));
    if (!registers)
        return -1;
    capacity = count;
    return 0;
}

int cache_publish(const uint16_t *values, int count)
{
    if (count < 1 || count > capacity)
        return -1;
    pthread_mutex_lock(&lock);
    memcpy(registers, values, count * sizeof(*values));
    pthread_mutex_unlock(&lock);
    return 0;
}

int cache_read(int start, int count, uint16_t *values)
{
    if (start < 0 || count < 1 || start > capacity - count)
        return -1;
    pthread_mutex_lock(&lock);
    memcpy(values, registers + start, count * sizeof(*values));
    pthread_mutex_unlock(&lock);
    return 0;
}
