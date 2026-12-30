#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/netlink.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/uio.h>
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
static int (*real_wait)(pthread_cond_t *, pthread_mutex_t *);
static int (*real_timedwait)(pthread_cond_t *, pthread_mutex_t *, const struct timespec *);
static int (*real_clockwait)(pthread_cond_t *, pthread_mutex_t *, clockid_t, const struct timespec *);
static int (*real_fcntl)(int, int, ...);
static int (*real_fcntl64)(int, int, ...);

#ifndef MAX_EXECUTABLE
#define MAX_EXECUTABLE "/app/opt/max/bin/max"
#endif

static int max_process;
static const ElfW(Phdr) *segments;
static size_t segment_count;
static uintptr_t load_base;

static int save_executable(struct dl_phdr_info *info, size_t size, void *data)
{
    (void)size;
    (void)data;
    if (*info->dlpi_name)
        return 0;
    segments = info->dlpi_phdr;
    segment_count = info->dlpi_phnum;
    load_base = info->dlpi_addr;
    return 1;
}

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
    resolve_sym(&real_wait, "pthread_cond_wait");
    resolve_sym(&real_timedwait, "pthread_cond_timedwait");
    resolve_sym(&real_clockwait, "pthread_cond_clockwait");
    resolve_sym(&real_fcntl, "fcntl");
    resolve_sym(&real_fcntl64, "fcntl64");

    struct stat expected, actual;
    max_process = !stat(MAX_EXECUTABLE, &expected) && !stat("/proc/self/exe", &actual)
        && expected.st_dev == actual.st_dev && expected.st_ino == actual.st_ino;
    if (max_process)
        dl_iterate_phdr(save_executable, NULL);
}

static void note(const char *prefix, const char *msg)
{
    int saved = errno;
    sigset_t pipe, previous, pending;
    sigemptyset(&pipe);
    sigaddset(&pipe, SIGPIPE);
    if (pthread_sigmask(SIG_BLOCK, &pipe, &previous) == 0) {
        if (sigpending(&pending) == 0) {
            struct iovec parts[] = {
                {(void *)prefix, strlen(prefix)},
                {(void *)msg, msg ? strlen(msg) : 0},
                {(void *)"\n", 1}
            };
            // Consume only a new signal from our own failed diagnostic.
            if (writev(STDERR_FILENO, parts, 3) < 0 && errno == EPIPE &&
                !sigismember(&pending, SIGPIPE)) {
                const struct timespec zero = {0};
                while (sigtimedwait(&pipe, NULL, &zero) < 0 && errno == EINTR) {}
            }
        }
        pthread_sigmask(SIG_SETMASK, &previous, NULL);
    }
    errno = saved;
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
    if (!max_process || rc == 0 || (errno != EACCES && errno != EPERM) ||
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

static int in_executable(uintptr_t address, size_t bytes, unsigned flags)
{
    for (size_t i = 0; i < segment_count; ++i) {
        const ElfW(Phdr) *ph = &segments[i];
        if (ph->p_type == PT_LOAD && (ph->p_flags & flags) == flags &&
            ph->p_memsz >= bytes && address - load_base - ph->p_vaddr <= ph->p_memsz - bytes)
            return 1;
    }
    return 0;
}

static uintptr_t relative_target(uintptr_t end)
{
    int32_t displacement;
    memcpy(&displacement, (const void *)(end - sizeof(displacement)), sizeof(displacement));
    return end + displacement;
}

// x86_64: a tail call from a library leaves a misleading return address in MAX.
static int calls_lock(uintptr_t pc, uintptr_t wrapper)
{
    if (!in_executable(pc - 6, 6, PF_R | PF_X))
        return 0;
    const unsigned char *call = (const unsigned char *)(pc - 6);
    uintptr_t slot;
    if (call[0] == 0xff && call[1] == 0x15) { // direct GOT call
        slot = relative_target(pc);
    } else if (call[1] == 0xe8) { // call via PLT
        uintptr_t entry = relative_target(pc);
        if (!in_executable(entry, 11, PF_R | PF_X))
            return 0;
        const unsigned char *jump = (const unsigned char *)entry;
        if (!memcmp(jump, "\xf3\x0f\x1e\xfa", 4))
            jump += 4;
        if (*jump == 0xf2)
            ++jump;
        if (jump[0] != 0xff || jump[1] != 0x25)
            return 0;
        slot = relative_target((uintptr_t)jump + 6);
    } else {
        return 0;
    }
    if (!in_executable(slot, sizeof(uintptr_t), PF_R))
        return 0;
    uintptr_t target;
    memcpy(&target, (const void *)slot, sizeof(target));
    return target == wrapper;
}

static int account_lock(pthread_mutex_t *mutex, int rc, void *caller, uintptr_t wrapper)
{
    if (rc != EDEADLK || !max_process || !calls_lock((uintptr_t)caller, wrapper))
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

    return account_lock(mutex, fn(mutex), __builtin_return_address(0), (uintptr_t)pthread_mutex_lock);
}

int pthread_mutex_timedlock(pthread_mutex_t *mutex, const struct timespec *abstime)
{
    int (*fn)(pthread_mutex_t *, const struct timespec *) =
        resolve_sym(&real_timedlock, "pthread_mutex_timedlock");

    if (!fn)
        return ENOTSUP;
    return account_lock(mutex, fn(mutex, abstime), __builtin_return_address(0),
                        (uintptr_t)pthread_mutex_timedlock);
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
    return account_lock(mutex, fn(mutex, clockid, abstime), __builtin_return_address(0),
                        (uintptr_t)pthread_mutex_clocklock);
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

static int nested_wait(pthread_mutex_t *mutex)
{
    static int printed;
    for (struct nested_lock *it = nested; it; it = it->next) {
        if (it->mutex == mutex) {
            note_once(&printed, "MAX-L02: ", "cannot wait on a multiply acquired mutex");
            return 1;
        }
    }
    return 0;
}

// libc would release the underlying mutex even though another acquisition is active.
int pthread_cond_wait(pthread_cond_t *cond, pthread_mutex_t *mutex)
{
    if (nested_wait(mutex))
        return EINVAL;
    __typeof__(real_wait) fn = resolve_sym(&real_wait, "pthread_cond_wait");
    return fn(cond, mutex);
}

int pthread_cond_timedwait(pthread_cond_t *cond, pthread_mutex_t *mutex,
                           const struct timespec *abstime)
{
    if (nested_wait(mutex))
        return EINVAL;
    __typeof__(real_timedwait) fn = resolve_sym(&real_timedwait, "pthread_cond_timedwait");
    return fn(cond, mutex, abstime);
}

int pthread_cond_clockwait(pthread_cond_t *cond, pthread_mutex_t *mutex,
                           clockid_t clockid, const struct timespec *abstime)
{
    if (nested_wait(mutex))
        return EINVAL;
    __typeof__(real_clockwait) fn = resolve_sym(&real_clockwait, "pthread_cond_clockwait");
    return fn ? fn(cond, mutex, clockid, abstime) : ENOTSUP;
}

typedef int (*fcntl_fn)(int, int, ...);

static int file_lock(fcntl_fn fn, int fd, int cmd, void *lock, int large)
{
    int rc = large ? fn(fd, cmd, (struct flock64 *)lock) : fn(fd, cmd, (struct flock *)lock);
    if (!max_process || rc >= 0 || errno != EDEADLK ||
        (cmd != F_SETLKW && cmd != F_OFD_SETLKW))
        return rc;

    // One blocking request, then only nonblocking retries within 600 ms.
    const int retry = cmd == F_SETLKW ? F_SETLK : F_OFD_SETLK;
    struct timespec start, now;
    if (clock_gettime(CLOCK_MONOTONIC, &start)) {
        errno = EDEADLK;
        return -1;
    }
    for (int i = 0; i < 30; ++i) {
        if (nanosleep(&(struct timespec){.tv_nsec = 20000000}, NULL))
            return -1;
        if (clock_gettime(CLOCK_MONOTONIC, &now) ||
            (now.tv_sec - start.tv_sec) * 1000000000L + now.tv_nsec - start.tv_nsec > 600000000L)
            break;
        rc = large ? fn(fd, retry, (struct flock64 *)lock) : fn(fd, retry, (struct flock *)lock);
        if (rc >= 0 || (errno != EACCES && errno != EAGAIN && errno != EDEADLK))
            return rc;
    }
    note("MAX-L01: ", "file lock stayed deadlocked after retries");
    errno = EDEADLK;
    return -1;
}

static int call_fcntl(fcntl_fn fn, int fd, int cmd, va_list args, int large)
{
    switch (cmd) {
    case F_GETLK:
    case F_SETLK:
    case F_SETLKW:
    case F_OFD_GETLK:
    case F_OFD_SETLK:
    case F_OFD_SETLKW:
        return large ? file_lock(fn, fd, cmd, va_arg(args, struct flock64 *), 1)
                     : file_lock(fn, fd, cmd, va_arg(args, struct flock *), 0);
    case F_GETOWN_EX:
    case F_SETOWN_EX:
        return fn(fd, cmd, va_arg(args, struct f_owner_ex *));
    case F_GET_RW_HINT:
    case F_SET_RW_HINT:
    case F_GET_FILE_RW_HINT:
    case F_SET_FILE_RW_HINT:
        return fn(fd, cmd, va_arg(args, uint64_t *));
    case F_DUPFD:
    case F_DUPFD_CLOEXEC:
#ifdef F_DUPFD_QUERY
    case F_DUPFD_QUERY:
#endif
    case F_SETFD:
    case F_SETFL:
    case F_SETOWN:
    case F_SETSIG:
    case F_SETLEASE:
    case F_SETPIPE_SZ:
    case F_ADD_SEALS:
    case F_NOTIFY:
        return fn(fd, cmd, va_arg(args, int));
    default:
        // Includes F_CREATED_QUERY. Never read a nonexistent variadic argument.
        return fn(fd, cmd);
    }
}

int fcntl(int fd, int cmd, ...)
{
    fcntl_fn fn = resolve_sym(&real_fcntl, "fcntl");
    va_list args;
    va_start(args, cmd);
    int rc = call_fcntl(fn, fd, cmd, args, 0);
    va_end(args);
    return rc;
}

int fcntl64(int fd, int cmd, ...)
{
    fcntl_fn fn = resolve_sym(&real_fcntl64, "fcntl64");
    if (!fn)
        fn = resolve_sym(&real_fcntl, "fcntl");
    va_list args;
    va_start(args, cmd);
    int rc = call_fcntl(fn, fd, cmd, args, 1);
    va_end(args);
    return rc;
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
    static int printed;
    const char *name = "_ZN12QMediaPlayer14setAudioOutputEP12QAudioOutput";
    output_setter set = resolve_sym(&real_set_output, name);
    if (!set) {
        // A plugin can load Qt in a local scope inaccessible to our observer.
        void *lib = dlopen("libQt6Multimedia.so.6", RTLD_NOLOAD | RTLD_LAZY);
        if (lib)
            set = dlsym(lib, name);
        if (set && set != _ZN12QMediaPlayer14setAudioOutputEP12QAudioOutput)
            set(player, output);
        else
            note_once(&printed, "MAX-A02: ", "original Qt audio output setter unavailable");
        if (lib)
            dlclose(lib);
        return;
    }
    pthread_once(&audio_once, load_audio);
    if (watch_audio)
        watch_audio(player, output, set);
    else
        set(player, output);
}
