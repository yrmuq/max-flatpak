#include <pthread.h>

int normal_lock(pthread_mutex_t *mutex)
{
    volatile int rc = pthread_mutex_lock(mutex);
    return rc;
}

int tail_lock(pthread_mutex_t *mutex)
{
    return pthread_mutex_lock(mutex);
}
