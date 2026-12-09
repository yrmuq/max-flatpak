#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/netlink.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

/*
 * MAX aborts at startup unless its network watcher binds a NETLINK_ROUTE
 * socket. Joining the multicast groups needs CAP_NET_ADMIN, which the
 * sandbox does not have. Bind the same socket with no groups so init
 * succeeds. Interface-change notifications do not arrive.
 *
 * MAX also aborts when the same thread locks a mutex it already holds
 * (std::system_error, EDEADLK, "resource deadlock avoided"). Error-checking
 * mutexes are turned into recursive ones so the second lock is counted and
 * the matching unlock still releases it. Any remaining EDEADLK is tracked per
 * (mutex, thread) so nested unlocks do not release the mutex prematurely.
 * File locks that hit EDEADLK are retried briefly instead.
 */

static int (*real_bind)(int, const struct sockaddr *, socklen_t);
static int (*real_settype)(pthread_mutexattr_t *, int);
static int (*real_lock)(pthread_mutex_t *);
static int (*real_timedlock)(pthread_mutex_t *, const struct timespec *);
static int (*real_clocklock)(pthread_mutex_t *, clockid_t, const struct timespec *);
static int (*real_unlock)(pthread_mutex_t *);
static int (*real_fcntl)(int, int, ...);
static int (*real_fcntl64)(int, int, ...);

static void *resolve_sym(void *slot, const char *name)
{
    void *fn = __atomic_load_n((void **)slot, __ATOMIC_ACQUIRE);

    if (!fn) {
        fn = dlsym(RTLD_NEXT, name);
        if (fn)
            __atomic_store_n((void **)slot, fn, __ATOMIC_RELEASE);
    }
    return fn;
}

__attribute__((constructor)) static void init_syms(void)
{
    resolve_sym(&real_bind, "bind");
    resolve_sym(&real_settype, "pthread_mutexattr_settype");
    resolve_sym(&real_lock, "pthread_mutex_lock");
    resolve_sym(&real_timedlock, "pthread_mutex_timedlock");
    resolve_sym(&real_clocklock, "pthread_mutex_clocklock");
    resolve_sym(&real_unlock, "pthread_mutex_unlock");
    resolve_sym(&real_fcntl, "fcntl");
    resolve_sym(&real_fcntl64, "fcntl64");
}

static void note(const char *prefix, const char *msg)
{
    ssize_t unused;

    unused = write(2, prefix, strlen(prefix));
    unused += write(2, msg, strlen(msg));
    unused += write(2, "\n", 1);
    (void)unused;
}

static void note_once(int *flag, const char *prefix, const char *msg)
{
    if (__atomic_exchange_n(flag, 1, __ATOMIC_RELAXED) == 0)
        note(prefix, msg);
}

int bind(int fd, const struct sockaddr *addr, socklen_t len)
{
    static int printed_nogroups;
    static int printed_fallback;
    int (*fn)(int, const struct sockaddr *, socklen_t) = resolve_sym(&real_bind, "bind");

    if (addr && addr->sa_family == AF_NETLINK &&
        len >= (socklen_t)sizeof(struct sockaddr_nl)) {
        int proto = 0;
        socklen_t plen = sizeof(proto);

        if (getsockopt(fd, SOL_SOCKET, SO_PROTOCOL, &proto, &plen) == 0 &&
            proto == NETLINK_ROUTE) {
            struct sockaddr_nl nl;

            memset(&nl, 0, sizeof(nl));
            memcpy(&nl, addr, sizeof(nl) < len ? sizeof(nl) : len);
            nl.nl_family = AF_NETLINK;
            nl.nl_groups = 0;
            nl.nl_pid = 0;

            if (fn(fd, (struct sockaddr *)&nl, sizeof(nl)) == 0) {
                note_once(&printed_nogroups, "netlink-stub: ",
                          "NETLINK_ROUTE bound without multicast groups");
                return 0;
            }
            note_once(&printed_fallback, "netlink-stub: ",
                      "NETLINK_ROUTE bind failed, reporting success so MAX can start");
            errno = 0;
            return 0;
        }
    }

    return fn(fd, addr, len);
}

static int errorcheck_type(int type)
{
#ifdef PTHREAD_MUTEX_ERRORCHECK_NP
    if (type == PTHREAD_MUTEX_ERRORCHECK_NP)
        return 1;
#endif
    return type == PTHREAD_MUTEX_ERRORCHECK;
}

int pthread_mutexattr_settype(pthread_mutexattr_t *attr, int type)
{
    static int printed;
    int (*fn)(pthread_mutexattr_t *, int) = resolve_sym(&real_settype, "pthread_mutexattr_settype");

    if (errorcheck_type(type)) {
        note_once(&printed, "max-stub: ",
                  "error-checking mutexes are recursive, so a second lock does not abort");
        type = PTHREAD_MUTEX_RECURSIVE;
    }
    return fn(attr, type);
}

#define DEADLOCK_SLOTS 64

struct deadlock_entry {
    pthread_mutex_t *mutex;
    pthread_t owner;
    unsigned extra_depth;
};

static atomic_flag deadlock_guard = ATOMIC_FLAG_INIT;
static struct deadlock_entry deadlock_table[DEADLOCK_SLOTS];

static void spin_lock(void)
{
    while (atomic_flag_test_and_set_explicit(&deadlock_guard, memory_order_acquire))
        ;
}

static void spin_unlock(void)
{
    atomic_flag_clear_explicit(&deadlock_guard, memory_order_release);
}

static void record_extra_lock(pthread_mutex_t *mutex)
{
    pthread_t self = pthread_self();
    int free_idx = -1;
    int i;

    spin_lock();
    for (i = 0; i < DEADLOCK_SLOTS; i++) {
        if (deadlock_table[i].extra_depth == 0) {
            if (free_idx < 0)
                free_idx = i;
            continue;
        }
        if (deadlock_table[i].mutex == mutex &&
            pthread_equal(deadlock_table[i].owner, self)) {
            deadlock_table[i].extra_depth++;
            spin_unlock();
            return;
        }
    }
    if (free_idx >= 0) {
        deadlock_table[free_idx].mutex = mutex;
        deadlock_table[free_idx].owner = self;
        deadlock_table[free_idx].extra_depth = 1;
    }
    spin_unlock();
}

static int consume_extra_unlock(pthread_mutex_t *mutex)
{
    pthread_t self = pthread_self();
    int i;

    spin_lock();
    for (i = 0; i < DEADLOCK_SLOTS; i++) {
        if (deadlock_table[i].extra_depth > 0 &&
            deadlock_table[i].mutex == mutex &&
            pthread_equal(deadlock_table[i].owner, self)) {
            deadlock_table[i].extra_depth--;
            if (deadlock_table[i].extra_depth == 0)
                deadlock_table[i].mutex = NULL;
            spin_unlock();
            return 1;
        }
    }
    spin_unlock();
    return 0;
}

static int ignore_deadlock(pthread_mutex_t *mutex, int rc)
{
    static int printed;

    if (rc != EDEADLK)
        return rc;
    record_extra_lock(mutex);
    note_once(&printed, "max-stub: ", "ignored a same-thread mutex deadlock");
    return 0;
}

int pthread_mutex_lock(pthread_mutex_t *mutex)
{
    int (*fn)(pthread_mutex_t *) = resolve_sym(&real_lock, "pthread_mutex_lock");

    return ignore_deadlock(mutex, fn(mutex));
}

int pthread_mutex_timedlock(pthread_mutex_t *mutex, const struct timespec *abstime)
{
    int (*fn)(pthread_mutex_t *, const struct timespec *) =
        resolve_sym(&real_timedlock, "pthread_mutex_timedlock");

    if (!fn)
        return pthread_mutex_lock(mutex);
    return ignore_deadlock(mutex, fn(mutex, abstime));
}

int pthread_mutex_clocklock(pthread_mutex_t *mutex, clockid_t clockid,
                            const struct timespec *abstime)
{
    int (*fn)(pthread_mutex_t *, clockid_t, const struct timespec *) =
        resolve_sym(&real_clocklock, "pthread_mutex_clocklock");

    if (!fn) {
        if (clockid == CLOCK_REALTIME)
            return pthread_mutex_timedlock(mutex, abstime);
        return EINVAL;
    }
    return ignore_deadlock(mutex, fn(mutex, clockid, abstime));
}

int pthread_mutex_unlock(pthread_mutex_t *mutex)
{
    int (*fn)(pthread_mutex_t *) = resolve_sym(&real_unlock, "pthread_mutex_unlock");

    if (consume_extra_unlock(mutex))
        return 0;
    return fn(mutex);
}

static int fcntl_has_arg(int cmd)
{
    switch (cmd) {
    case F_GETFD:
    case F_GETFL:
    case F_GETOWN:
#ifdef F_GETSIG
    case F_GETSIG:
#endif
#ifdef F_GETLEASE
    case F_GETLEASE:
#endif
#ifdef F_GETPIPE_SZ
    case F_GETPIPE_SZ:
#endif
#ifdef F_GET_SEALS
    case F_GET_SEALS:
#endif
        return 0;
    default:
        return 1;
    }
}

static int is_blocking_lock_cmd(int cmd)
{
    return cmd == F_SETLKW || cmd == F_OFD_SETLKW
#ifdef F_SETLKW64
           || cmd == F_SETLKW64
#endif
        ;
}

static int call_fcntl_fn(int (*fn)(int, int, ...), int fd, int cmd, int has_arg, long arg)
{
    int rc;
    int i;

    rc = has_arg ? fn(fd, cmd, arg) : fn(fd, cmd);
    if (rc >= 0 || errno != EDEADLK || !is_blocking_lock_cmd(cmd))
        return rc;

    for (i = 0; i < 30; i++) {
        usleep(20000);
        rc = fn(fd, cmd, arg);
        if (rc >= 0 || errno != EDEADLK)
            return rc;
    }
    note("max-stub: ", "file lock stayed deadlocked after retries");
    return rc;
}

int fcntl(int fd, int cmd, ...)
{
    int (*fn)(int, int, ...) = resolve_sym(&real_fcntl, "fcntl");
    int has_arg = fcntl_has_arg(cmd);
    long arg = 0;

    if (has_arg) {
        va_list ap;
        va_start(ap, cmd);
        arg = va_arg(ap, long);
        va_end(ap);
    }
    return call_fcntl_fn(fn, fd, cmd, has_arg, arg);
}

int fcntl64(int fd, int cmd, ...)
{
    int (*fn)(int, int, ...) = resolve_sym(&real_fcntl64, "fcntl64");
    int has_arg = fcntl_has_arg(cmd);
    long arg = 0;

    if (has_arg) {
        va_list ap;
        va_start(ap, cmd);
        arg = va_arg(ap, long);
        va_end(ap);
    }
    if (!fn)
        fn = resolve_sym(&real_fcntl, "fcntl");
    return call_fcntl_fn(fn, fd, cmd, has_arg, arg);
}
