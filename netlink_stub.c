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
 * MAX also keeps an active PipeWire/PulseAudio playback stream open after
 * calls or finished notification sounds: MediaPlayer::Context::stopNotificationSound
 * calls QMediaPlayer::pause() instead of stop(), and Qt 6.12's FFmpeg media
 * plugin does not reset or destroy QAudioSink on pause() or EndOfMedia.
 * Detaching QAudioOutput when QMediaPlayer enters StoppedState (and turning
 * notification pause() into stop()) causes AudioRenderer to reset/delete
 * QAudioSink immediately, while re-attaching it transparently before play().
 */

static int (*real_bind)(int, const struct sockaddr *, socklen_t);
static int (*real_settype)(pthread_mutexattr_t *, int);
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

static void flag_lock(atomic_flag *guard)
{
    while (atomic_flag_test_and_set_explicit(guard, memory_order_acquire))
        ;
}

static void flag_unlock(atomic_flag *guard)
{
    atomic_flag_clear_explicit(guard, memory_order_release);
}

static void record_extra_lock(pthread_mutex_t *mutex)
{
    pthread_t self = pthread_self();
    int free_idx = -1;
    int i;

    flag_lock(&deadlock_guard);
    for (i = 0; i < DEADLOCK_SLOTS; i++) {
        if (deadlock_table[i].extra_depth == 0) {
            if (free_idx < 0)
                free_idx = i;
            continue;
        }
        if (deadlock_table[i].mutex == mutex &&
            pthread_equal(deadlock_table[i].owner, self)) {
            deadlock_table[i].extra_depth++;
            flag_unlock(&deadlock_guard);
            return;
        }
    }
    if (free_idx >= 0) {
        deadlock_table[free_idx].mutex = mutex;
        deadlock_table[free_idx].owner = self;
        deadlock_table[free_idx].extra_depth = 1;
    }
    flag_unlock(&deadlock_guard);
}

static int consume_extra_unlock(pthread_mutex_t *mutex)
{
    pthread_t self = pthread_self();
    int i;

    flag_lock(&deadlock_guard);
    for (i = 0; i < DEADLOCK_SLOTS; i++) {
        if (deadlock_table[i].extra_depth > 0 &&
            deadlock_table[i].mutex == mutex &&
            pthread_equal(deadlock_table[i].owner, self)) {
            deadlock_table[i].extra_depth--;
            if (deadlock_table[i].extra_depth == 0)
                deadlock_table[i].mutex = NULL;
            flag_unlock(&deadlock_guard);
            return 1;
        }
    }
    flag_unlock(&deadlock_guard);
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

#define PLAYER_SLOTS 128

struct player_entry {
    void *player;
    void *saved_output;
    int is_notification;
    int detached;
    unsigned long seq;
};

static atomic_flag player_guard = ATOMIC_FLAG_INIT;
static struct player_entry player_table[PLAYER_SLOTS];
static unsigned long player_seq;
static int tracked_players_active;
static __thread int in_qt_hook;

static void (*real_mp_ctor_c1)(void *, void *);
static void (*real_mp_ctor_c2)(void *, void *);
static void (*real_mp_dtor_d1)(void *);
static void (*real_mp_dtor_d2)(void *);
static void (*real_mp_set_audio_output)(void *, void *);
static void *(*real_mp_audio_output)(const void *);
static void (*real_mp_set_loops)(void *, int);
static void (*real_mp_play)(void *);
static void (*real_mp_pause)(void *);
static void (*real_mp_stop)(void *);
static void (*real_qao_dtor_d1)(void *);
static void (*real_qao_dtor_d2)(void *);
static void (*real_qmeta_activate)(void *, const void *, int, void **);
static const void *cached_mp_meta;

static int find_player_idx_locked(const void *player)
{
    int i;

    for (i = 0; i < PLAYER_SLOTS; i++) {
        if (player_table[i].player == player)
            return i;
    }
    return -1;
}

static struct player_entry *ensure_player_slot_locked(void *player)
{
    int idx = find_player_idx_locked(player);
    int evict_idx = 0;
    int i;

    if (idx >= 0) {
        player_table[idx].seq = ++player_seq;
        return &player_table[idx];
    }

    for (i = 0; i < PLAYER_SLOTS; i++) {
        if (player_table[i].player == NULL) {
            idx = i;
            break;
        }
        if (player_table[i].seq < player_table[evict_idx].seq)
            evict_idx = i;
    }
    if (idx < 0)
        idx = evict_idx;
    else
        __atomic_add_fetch(&tracked_players_active, 1, __ATOMIC_RELAXED);

    memset(&player_table[idx], 0, sizeof(player_table[idx]));
    player_table[idx].player = player;
    player_table[idx].seq = ++player_seq;
    return &player_table[idx];
}

static void reset_player_slot(void *player)
{
    struct player_entry *entry;

    flag_lock(&player_guard);
    entry = ensure_player_slot_locked(player);
    entry->saved_output = NULL;
    entry->is_notification = 0;
    entry->detached = 0;
    flag_unlock(&player_guard);
}

static void remove_player_slot(void *player)
{
    int idx;

    flag_lock(&player_guard);
    idx = find_player_idx_locked(player);
    if (idx >= 0) {
        memset(&player_table[idx], 0, sizeof(player_table[idx]));
        __atomic_sub_fetch(&tracked_players_active, 1, __ATOMIC_RELAXED);
    }
    flag_unlock(&player_guard);
}

static void drop_saved_output(void *output)
{
    int i;

    if (!output)
        return;
    flag_lock(&player_guard);
    for (i = 0; i < PLAYER_SLOTS; i++) {
        if (player_table[i].player && player_table[i].saved_output == output) {
            player_table[i].saved_output = NULL;
            player_table[i].detached = 0;
        }
    }
    flag_unlock(&player_guard);
}

static void reattach_audio_output(void *player)
{
    void (*set_out)(void *, void *) =
        resolve_sym(&real_mp_set_audio_output, "_ZN12QMediaPlayer14setAudioOutputEP12QAudioOutput");
    void *out = NULL;
    int idx;

    if (!set_out)
        return;

    flag_lock(&player_guard);
    idx = find_player_idx_locked(player);
    if (idx >= 0 && player_table[idx].detached && player_table[idx].saved_output) {
        out = player_table[idx].saved_output;
        player_table[idx].detached = 0;
        player_table[idx].seq = ++player_seq;
    }
    flag_unlock(&player_guard);

    if (out) {
        in_qt_hook++;
        set_out(player, out);
        in_qt_hook--;
    }
}

static void detach_audio_output(void *player)
{
    static int printed_detach;
    void (*set_out)(void *, void *) =
        resolve_sym(&real_mp_set_audio_output, "_ZN12QMediaPlayer14setAudioOutputEP12QAudioOutput");
    int idx;
    int should_detach = 0;

    if (!set_out || in_qt_hook > 0)
        return;

    flag_lock(&player_guard);
    idx = find_player_idx_locked(player);
    if (idx >= 0 && !player_table[idx].detached && player_table[idx].saved_output) {
        player_table[idx].detached = 1;
        player_table[idx].seq = ++player_seq;
        should_detach = 1;
    }
    flag_unlock(&player_guard);

    if (should_detach) {
        note_once(&printed_detach, "max-stub: ",
                  "detached QAudioOutput on stopped QMediaPlayer to release audio stream");
        in_qt_hook++;
        set_out(player, NULL);
        in_qt_hook--;
    }
}

void _ZN12QMediaPlayerC1EP7QObject(void *self, void *parent)
{
    void (*fn)(void *, void *) =
        resolve_sym(&real_mp_ctor_c1, "_ZN12QMediaPlayerC1EP7QObject");

    fn(self, parent);
    reset_player_slot(self);
}

void _ZN12QMediaPlayerC2EP7QObject(void *self, void *parent)
{
    void (*fn)(void *, void *) =
        resolve_sym(&real_mp_ctor_c2, "_ZN12QMediaPlayerC2EP7QObject");

    fn(self, parent);
    reset_player_slot(self);
}

void _ZN12QMediaPlayerD1Ev(void *self)
{
    void (*fn)(void *) = resolve_sym(&real_mp_dtor_d1, "_ZN12QMediaPlayerD1Ev");

    remove_player_slot(self);
    fn(self);
}

void _ZN12QMediaPlayerD2Ev(void *self)
{
    void (*fn)(void *) = resolve_sym(&real_mp_dtor_d2, "_ZN12QMediaPlayerD2Ev");

    remove_player_slot(self);
    fn(self);
}

void _ZN12QAudioOutputD1Ev(void *self)
{
    void (*fn)(void *) = resolve_sym(&real_qao_dtor_d1, "_ZN12QAudioOutputD1Ev");

    drop_saved_output(self);
    fn(self);
}

void _ZN12QAudioOutputD2Ev(void *self)
{
    void (*fn)(void *) = resolve_sym(&real_qao_dtor_d2, "_ZN12QAudioOutputD2Ev");

    drop_saved_output(self);
    fn(self);
}

void _ZN12QMediaPlayer14setAudioOutputEP12QAudioOutput(void *self, void *output)
{
    void (*fn)(void *, void *) =
        resolve_sym(&real_mp_set_audio_output, "_ZN12QMediaPlayer14setAudioOutputEP12QAudioOutput");

    if (in_qt_hook == 0) {
        struct player_entry *entry;

        flag_lock(&player_guard);
        entry = ensure_player_slot_locked(self);
        entry->saved_output = output;
        entry->detached = 0;
        flag_unlock(&player_guard);
    }
    fn(self, output);
}

void *_ZNK12QMediaPlayer11audioOutputEv(const void *self)
{
    void *(*fn)(const void *) =
        resolve_sym(&real_mp_audio_output, "_ZNK12QMediaPlayer11audioOutputEv");
    void *saved = NULL;
    int idx;

    flag_lock(&player_guard);
    idx = find_player_idx_locked(self);
    if (idx >= 0 && player_table[idx].detached)
        saved = player_table[idx].saved_output;
    flag_unlock(&player_guard);

    if (saved)
        return saved;
    return fn(self);
}

void _ZN12QMediaPlayer8setLoopsEi(void *self, int loops)
{
    void (*fn)(void *, int) =
        resolve_sym(&real_mp_set_loops, "_ZN12QMediaPlayer8setLoopsEi");
    struct player_entry *entry;

    flag_lock(&player_guard);
    entry = ensure_player_slot_locked(self);
    entry->is_notification = 1;
    flag_unlock(&player_guard);

    fn(self, loops);
}

void _ZN12QMediaPlayer4playEv(void *self)
{
    void (*fn)(void *) = resolve_sym(&real_mp_play, "_ZN12QMediaPlayer4playEv");

    reattach_audio_output(self);
    fn(self);
}

void _ZN12QMediaPlayer5pauseEv(void *self)
{
    static int printed_notif_stop;
    void (*pause_fn)(void *) = resolve_sym(&real_mp_pause, "_ZN12QMediaPlayer5pauseEv");
    void (*stop_fn)(void *) = resolve_sym(&real_mp_stop, "_ZN12QMediaPlayer4stopEv");
    int is_notif = 0;
    int idx;

    flag_lock(&player_guard);
    idx = find_player_idx_locked(self);
    if (idx >= 0)
        is_notif = player_table[idx].is_notification;
    flag_unlock(&player_guard);

    if (is_notif && stop_fn) {
        note_once(&printed_notif_stop, "max-stub: ",
                  "stopped call notification QMediaPlayer instead of pausing");
        stop_fn(self);
        detach_audio_output(self);
        return;
    }
    pause_fn(self);
}

void _ZN12QMediaPlayer4stopEv(void *self)
{
    void (*fn)(void *) = resolve_sym(&real_mp_stop, "_ZN12QMediaPlayer4stopEv");

    fn(self);
    detach_audio_output(self);
}

void _ZN11QMetaObject8activateEP7QObjectPKS_iPPv(void *sender, const void *m,
                                                  int local_signal_index, void **argv)
{
    void (*fn)(void *, const void *, int, void **) =
        resolve_sym(&real_qmeta_activate, "_ZN11QMetaObject8activateEP7QObjectPKS_iPPv");

    fn(sender, m, local_signal_index, argv);

    if (in_qt_hook == 0 &&
        local_signal_index == 1 &&
        m != NULL &&
        __atomic_load_n(&tracked_players_active, __ATOMIC_RELAXED) > 0) {
        const void *mp_meta =
            resolve_sym_in(&cached_mp_meta, RTLD_DEFAULT, "_ZN12QMediaPlayer16staticMetaObjectE");

        if (m == mp_meta && argv && argv[1] && *(const int *)argv[1] == 0)
            detach_audio_output(sender);
    }
}
