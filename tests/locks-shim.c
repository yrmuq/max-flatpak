#define _GNU_SOURCE
#include <assert.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/netlink.h>
#include <stdarg.h>
#include <sys/socket.h>

int bind(int fd, const struct sockaddr *addr, socklen_t len)
{
    if (((const struct sockaddr_nl *)addr)->nl_groups) {
        errno = EACCES;
        return -1;
    }
    __typeof__(&bind) real = dlsym(RTLD_NEXT, "bind");
    return real(fd, addr, len);
}

static int lock(int fd, int cmd, int blocking, int retry, int *calls)
{
    if (cmd == blocking) {
        assert(!*calls);
        ++*calls;
        errno = EDEADLK;
        return -1;
    }
    assert(cmd == retry);
    if (fd == -1 && ++*calls == 3)
        return 0;
    errno = EAGAIN;
    return -1;
}

int fcntl(int fd, int cmd, ...)
{
    static int calls[2];
    assert(fd == -1 || fd == -2);
    va_list ap;
    va_start(ap, cmd);
    assert(va_arg(ap, struct flock *)->l_type == F_WRLCK);
    va_end(ap);
    return lock(fd, cmd, F_SETLKW, F_SETLK, &calls[-1 - fd]);
}

int fcntl64(int fd, int cmd, ...)
{
    static int calls[2];
    assert(fd == -1 || fd == -2);
    va_list ap;
    va_start(ap, cmd);
    assert(va_arg(ap, struct flock64 *)->l_type == F_WRLCK);
    va_end(ap);
    return lock(fd, cmd, F_OFD_SETLKW, F_OFD_SETLK, &calls[-1 - fd]);
}
