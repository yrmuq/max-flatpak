#define _GNU_SOURCE
#include <assert.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <link.h>
#include <linux/rtnetlink.h>
#include <pthread.h>
#include <signal.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static pthread_barrier_t ready;
extern int normal_lock(pthread_mutex_t *);
extern int tail_lock(pthread_mutex_t *);

static int contend(struct dl_phdr_info *info, size_t size, void *data)
{
    (void)info;
    (void)size;
    pthread_barrier_wait(&ready);
    assert(!pthread_mutex_lock(data));
    assert(!pthread_mutex_unlock(data));
    return 1;
}

static void *hold_loader(void *lock)
{
    assert(dl_iterate_phdr(contend, lock) == 1);
    return NULL;
}

static void *check_owner(void *lock)
{
    assert(pthread_mutex_trylock(lock) == EBUSY);
    return NULL;
}

static void test_locks(int native)
{
    pthread_mutex_t locks[130];
    pthread_mutexattr_t attr;
    int type;
    assert(!pthread_mutexattr_init(&attr));
    assert(!pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_ERRORCHECK));
    assert(!pthread_mutexattr_gettype(&attr, &type) && type == PTHREAD_MUTEX_ERRORCHECK);
    pthread_mutex_t m;
    assert(!pthread_mutex_init(&m, &attr));
    assert(!pthread_mutex_lock(&m));
    if (native) {
        assert(pthread_mutex_lock(&m) == EDEADLK);
        assert(!pthread_mutex_unlock(&m));
        assert(!pthread_mutex_destroy(&m));
        assert(!pthread_mutexattr_destroy(&attr));
        return;
    }

    pthread_t thread;
    assert(!pthread_barrier_init(&ready, NULL, 2));
    assert(!pthread_create(&thread, NULL, hold_loader, &m));
    pthread_barrier_wait(&ready);
    struct timespec deadline = {0};
    assert(!pthread_mutex_timedlock(&m, &deadline));
    assert(!pthread_mutex_unlock(&m));
    assert(!pthread_mutex_unlock(&m));
    assert(!pthread_join(thread, NULL));
    assert(!pthread_barrier_destroy(&ready));

    assert(!pthread_mutex_lock(&m));
    assert(!pthread_mutex_clocklock(&m, CLOCK_MONOTONIC, &deadline));
    pthread_cond_t cond = PTHREAD_COND_INITIALIZER;
    assert(pthread_cond_wait(&cond, &m) == EINVAL);
    assert(pthread_cond_timedwait(&cond, &m, &deadline) == EINVAL);
    assert(pthread_cond_clockwait(&cond, &m, CLOCK_MONOTONIC, &deadline) == EINVAL);
    assert(!pthread_create(&thread, NULL, check_owner, &m));
    assert(!pthread_join(thread, NULL));
    assert(!pthread_mutex_unlock(&m));
    assert(pthread_cond_timedwait(&cond, &m, &deadline) == ETIMEDOUT);
    assert(!pthread_cond_destroy(&cond));
    assert(!pthread_mutex_unlock(&m));
    assert(!pthread_mutex_destroy(&m));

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
}

static void test_socket(void)
{
    int fd = socket(AF_NETLINK, SOCK_RAW, NETLINK_ROUTE);
    assert(fd >= 0);
    struct sockaddr_nl nl = {.nl_family = AF_NETLINK};
    socklen_t len = sizeof(nl);
    assert(!bind(fd, (void *)&nl, len));
    assert(!getsockname(fd, (void *)&nl, &len));
    assert(nl.nl_pid);
    ++nl.nl_pid;
    assert(bind(fd, (void *)&nl, len) < 0 && errno == EINVAL);
    close(fd);
}

static void test_fcntl(void)
{
    int pair[2];
    assert(!pipe(pair));
    assert(!fcntl(pair[0], F_GETFD));
    assert(!fcntl64(pair[0], F_SETFD, FD_CLOEXEC));
    assert(fcntl64(pair[0], F_GETFD) == FD_CLOEXEC);
    int copy = fcntl(pair[0], F_DUPFD, 3);
    assert(copy >= 3);
    close(copy);
    struct flock lock = {.l_type = F_RDLCK};
    assert(!fcntl(pair[0], F_GETLK, &lock) && lock.l_type == F_UNLCK);
    struct flock64 wide = {.l_type = F_RDLCK};
    assert(!fcntl64(pair[0], F_GETLK64, &wide) && wide.l_type == F_UNLCK);
#ifdef F_CREATED_QUERY
    assert(fcntl(-1, F_CREATED_QUERY) == -1 && errno == EBADF);
#endif
    close(pair[0]);
    close(pair[1]);
}

static void test_library(void)
{
    pthread_mutex_t m = PTHREAD_ERRORCHECK_MUTEX_INITIALIZER_NP;
    assert(!pthread_mutex_lock(&m));
    assert(normal_lock(&m) == EDEADLK);
    assert(tail_lock(&m) == EDEADLK);
    assert(!pthread_mutex_unlock(&m));
    assert(!pthread_mutex_destroy(&m));
}

static void test_denial(void)
{
    int fd = socket(AF_NETLINK, SOCK_RAW, NETLINK_ROUTE);
    assert(fd >= 0);
    struct sockaddr_nl nl = {.nl_family = AF_NETLINK, .nl_groups = 1, .nl_pid = getpid()};
    socklen_t len = sizeof(nl);
    int pair[2], saved = dup(STDERR_FILENO);
    assert(saved >= 0 && !pipe(pair));
    close(pair[0]);
    assert(dup2(pair[1], STDERR_FILENO) == STDERR_FILENO);
    close(pair[1]);
    assert(signal(SIGPIPE, SIG_DFL) != SIG_ERR);
    int rc = bind(fd, (void *)&nl, len);
    assert(dup2(saved, STDERR_FILENO) == STDERR_FILENO);
    close(saved);
    assert(!rc);
    assert(!getsockname(fd, (void *)&nl, &len));
    assert(nl.nl_pid == (unsigned)getpid() && nl.nl_groups == 0);
    close(fd);

    fd = socket(AF_NETLINK, SOCK_RAW, NETLINK_USERSOCK);
    assert(fd >= 0);
    nl.nl_groups = 1;
    assert(bind(fd, (void *)&nl, len) < 0 && errno == EACCES);
    close(fd);
}

static void test_retries(void)
{
    struct flock lock = {.l_type = F_WRLCK};
    struct flock64 wide = {.l_type = F_WRLCK};
    assert(!fcntl(-1, F_SETLKW, &lock));
    assert(!fcntl64(-1, F_OFD_SETLKW, &wide));
    assert(fcntl(-2, F_SETLKW, &lock) < 0 && errno == EDEADLK);
    assert(fcntl64(-2, F_OFD_SETLK, &wide) < 0 && errno == EAGAIN);
}

static void test_audio(int scope, int expected)
{
    void *lib = NULL;
    if (expected) {
        lib = dlopen("libQt6Multimedia.so.6", RTLD_NOW | scope);
        assert(lib);
    }
    typedef void (*setter)(void *, void *);
    setter set = dlsym(RTLD_DEFAULT, "_ZN12QMediaPlayer14setAudioOutputEP12QAudioOutput");
    assert(set);
    int called = 0;
    set(&called, &called);
    assert(called == expected);
    if (lib)
        dlclose(lib);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    if (!strcmp(argv[1], "native")) {
        test_locks(1);
    } else if (!strcmp(argv[1], "max")) {
        test_locks(0);
        test_socket();
        test_fcntl();
    } else if (!strcmp(argv[1], "errors")) {
        test_library();
        test_denial();
        test_retries();
    } else if (!strcmp(argv[1], "missing")) {
        test_audio(RTLD_LOCAL, 0);
    } else if (!strcmp(argv[1], "local")) {
        test_audio(RTLD_LOCAL, 1);
    } else {
        assert(!strcmp(argv[1], "global"));
        test_audio(RTLD_GLOBAL, 1);
    }
}
