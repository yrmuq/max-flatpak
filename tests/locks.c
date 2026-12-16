#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <linux/rtnetlink.h>
#include <pthread.h>
#include <sys/socket.h>
#include <unistd.h>

int main(void)
{
    pthread_mutex_t locks[130];
    pthread_mutexattr_t attr;
    int type;
    assert(!pthread_mutexattr_init(&attr));
    assert(!pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_ERRORCHECK));
    assert(!pthread_mutexattr_gettype(&attr, &type) && type == PTHREAD_MUTEX_ERRORCHECK);
    for (int i = 0; i < 130; ++i) {
        assert(!pthread_mutex_init(&locks[i], &attr));
        assert(!pthread_mutex_lock(&locks[i]));
        assert(!pthread_mutex_lock(&locks[i]));
    }
    for (int i = 0; i < 130; ++i) {
        assert(!pthread_mutex_unlock(&locks[i]));
        assert(pthread_mutex_trylock(&locks[i]) == EBUSY);
        assert(!pthread_mutex_unlock(&locks[i]));
        assert(!pthread_mutex_destroy(&locks[i]));
    }
    pthread_mutexattr_destroy(&attr);
    int fd = socket(AF_NETLINK, SOCK_RAW, NETLINK_ROUTE);
    assert(fd >= 0);
    struct sockaddr_nl nl = {.nl_family = AF_NETLINK, .nl_pid = getpid()+10000};
    socklen_t len = sizeof(nl);
    assert(!bind(fd, (void *)&nl, len));
    assert(!getsockname(fd, (void *)&nl, &len));
    assert(nl.nl_pid == (unsigned)getpid()+10000);
    ++nl.nl_pid;
    assert(bind(fd, (void *)&nl, len) < 0 && errno == EINVAL);
    close(fd);
}
