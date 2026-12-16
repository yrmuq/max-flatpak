#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/netlink.h>
#include <pthread.h>
#include <stdarg.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include <limits.h>
#include <link.h>
#include <stdlib.h>

static int (*real_bind)(int, const struct sockaddr *, socklen_t);
static int (*real_lock)(pthread_mutex_t *);
static int (*real_timedlock)(pthread_mutex_t *, const struct timespec *);
static int (*real_clocklock)(pthread_mutex_t *, clockid_t, const struct timespec *);
static int (*real_unlock)(pthread_mutex_t *);
static int (*real_fcntl)(int, int, ...);
static int (*real_fcntl64)(int, int, ...);

static void *resolve_sym_in(void *slot, void *handle, const char *name)
{
    void *fn = __atomic_load_n((void **)slot, __ATOMIC_ACQUIRE);

    if (!fn) {
        fn = dlsym(handle, name);
        if (fn)
            __atomic_store_n((void **)slot, fn, __ATOMIC_RELEASE);
    }
    return fn;
}

static void *resolve_sym(void *slot, const char *name)
{
    return resolve_sym_in(slot, RTLD_NEXT, name);
}

__attribute__((constructor)) static void init_syms(void)
{
    resolve_sym(&real_bind, "bind");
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
    static int printed;
    int (*fn)(int, const struct sockaddr *, socklen_t) = resolve_sym(&real_bind, "bind");
    int rc = fn(fd, addr, len);
    if (rc == 0 || (errno != EACCES && errno != EPERM) ||
        len < sizeof(struct sockaddr_nl) || !addr || addr->sa_family != AF_NETLINK)
        return rc;

    int original_error = errno;
    int protocol;
    socklen_t size = sizeof(protocol);
    struct sockaddr_nl nl;
    memcpy(&nl, addr, sizeof(nl));
    if (!nl.nl_groups || getsockopt(fd, SOL_SOCKET, SO_PROTOCOL, &protocol, &size) ||
        protocol != NETLINK_ROUTE) {
        errno = original_error;
        return -1;
    }

    nl.nl_groups = 0;
    rc = fn(fd, (struct sockaddr *)&nl, sizeof(nl));
    if (rc == 0)
        note_once(&printed, "MAX-N01: ", "route multicast denied, interface changes unavailable");
    return rc;
}

// Track only recursive acquisitions rejected by libc in the main executable.
struct nested_lock {
    pthread_mutex_t *mutex;
    unsigned depth;
    struct nested_lock *next;
};

static __thread struct nested_lock *nested;

static int in_executable(struct dl_phdr_info *info, size_t size, void *pc)
{
    (void)size;
    if (*info->dlpi_name)
        return 0;
    for (int i = 0; i < info->dlpi_phnum; ++i) {
        const ElfW(Phdr) *ph = &info->dlpi_phdr[i];
        if (ph->p_type == PT_LOAD && (ph->p_flags & PF_X) &&
            (uintptr_t)pc - info->dlpi_addr - ph->p_vaddr < ph->p_memsz)
            return 1;
    }
    return 0;
}

static int account_lock(pthread_mutex_t *mutex, int rc, void *caller)
{
    if (rc != EDEADLK || !dl_iterate_phdr(in_executable, caller))
        return rc;
    for (struct nested_lock *it = nested; it; it = it->next) {
        if (it->mutex == mutex) {
            if (it->depth == UINT_MAX)
                return EAGAIN;
            ++it->depth;
            return 0;
        }
    }
    struct nested_lock *entry = malloc(sizeof(*entry));
    if (!entry)
        return rc;
    *entry = (struct nested_lock){mutex, 1, nested};
    nested = entry;
    return 0;
}

int pthread_mutex_lock(pthread_mutex_t *mutex)
{
    int (*fn)(pthread_mutex_t *) = resolve_sym(&real_lock, "pthread_mutex_lock");

    return account_lock(mutex, fn(mutex), __builtin_return_address(0));
}

int pthread_mutex_timedlock(pthread_mutex_t *mutex, const struct timespec *abstime)
{
    int (*fn)(pthread_mutex_t *, const struct timespec *) =
        resolve_sym(&real_timedlock, "pthread_mutex_timedlock");

    if (!fn)
        return pthread_mutex_lock(mutex);
    return account_lock(mutex, fn(mutex, abstime), __builtin_return_address(0));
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
    return account_lock(mutex, fn(mutex, clockid, abstime), __builtin_return_address(0));
}

int pthread_mutex_unlock(pthread_mutex_t *mutex)
{
    int (*fn)(pthread_mutex_t *) = resolve_sym(&real_unlock, "pthread_mutex_unlock");

    for (struct nested_lock **slot = &nested; *slot; slot = &(*slot)->next) {
        struct nested_lock *entry = *slot;
        if (entry->mutex != mutex)
            continue;
        if (!--entry->depth) {
            *slot = entry->next;
            free(entry);
        }
        return 0;
    }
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
    note("MAX-L01: ", "file lock stayed deadlocked after retries");
    errno = EDEADLK;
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

// Resolve Qt only in processes that actually use multimedia.
typedef void (*output_setter)(void *, void *);
static output_setter real_set_output;
static void (*watch_audio)(void *, void *, output_setter);
static pthread_once_t audio_once = PTHREAD_ONCE_INIT;

static void load_audio(void)
{
    void *lib = dlopen("$ORIGIN/libmax-audio.so", RTLD_NOW | RTLD_LOCAL);
    if (lib)
        watch_audio = dlsym(lib, "max_watch_audio");
    if (!watch_audio)
        note("MAX-A01: ", dlerror());
}

void _ZN12QMediaPlayer14setAudioOutputEP12QAudioOutput(void *player, void *output)
{
    output_setter set = resolve_sym(&real_set_output,
        "_ZN12QMediaPlayer14setAudioOutputEP12QAudioOutput");
    pthread_once(&audio_once, load_audio);
    if (watch_audio)
        watch_audio(player, output, set);
    else
        set(player, output);
}
