#ifndef ZIGMA_HTTP_WORK_H
#define ZIGMA_HTTP_WORK_H
#include <sys/resource.h>

#define MAP_WIRE_MAX (4u * 1024u * 1024u)
#define MAP_WORKER_TIMEOUT_MS 15000
static struct stat map_previous;
static char *map_wire;
static double map_expires;
static unsigned map_revision;
static pid_t map_cache_owner, mw_pid;
static pid_t map_worker_pid;
static int map_worker_pipe = -1;
static int map_worker_spool = -1;
static long long map_worker_started;
static double map_worker_epoch;
static const char *http_route = "headers";
static void map_response_sync(int fd, const char *request);

static long long http_clock_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static long long http_cpu_ms(void) {
    struct rusage u;
    if (getrusage(RUSAGE_SELF, &u))
        return 0;
    return (long long)(u.ru_utime.tv_sec + u.ru_stime.tv_sec) * 1000 +
           (u.ru_utime.tv_usec + u.ru_stime.tv_usec) / 1000;
}

/* Fixed route names only: never record URLs, credentials, IDs or request bodies.
 * RAM journal: 16 KiB current + one previous, nonblocking and best effort. */
static void http_slow(const char *route, long long started, long long cpu) {
    long long elapsed = http_clock_ms() - started;
    if (elapsed < 500 || !status_file)
        return;
    char file[1024], old[1040], mutex[1040], line[256];
    if (snprintf(file, sizeof file, "%s", status_file) >= (int)sizeof file)
        return;
    char *slash = strrchr(file, '/');
    if (!slash)
        return;
    snprintf(slash + 1, sizeof file - (size_t)(slash + 1 - file), "http-slow.log");
    snprintf(old, sizeof old, "%s.1", file);
    snprintf(mutex, sizeof mutex, "%s.lock", file);
    int lockfd = open(mutex, O_CREAT | O_WRONLY | O_NOFOLLOW | O_NONBLOCK, 0600);
    if (lockfd < 0)
        return;
    struct stat st;
    if (fstat(lockfd, &st) || !S_ISREG(st.st_mode) || flock(lockfd, LOCK_EX | LOCK_NB)) {
        close(lockfd);
        return;
    }
    struct rusage u = {0};
    getrusage(RUSAGE_SELF, &u);
    int n = snprintf(
        line, sizeof line,
        "epoch=%ld uptime_ms=%lld pid=%ld route=%s wall_ms=%lld cpu_ms=%lld peak_rss_kib=%ld\n",
        (long)time(NULL), http_clock_ms(), (long)getpid(), route, elapsed, http_cpu_ms() - cpu,
        u.ru_maxrss);
    if (n > 0 && n < (int)sizeof line) {
        bool valid = lstat(file, &st) == 0;
        if ((!valid && errno == ENOENT) || (valid && S_ISREG(st.st_mode))) {
            bool ready = !valid || st.st_size + n <= 16384 || rename(file, old) == 0;
            if (ready) {
                int fd = open(file, O_WRONLY | O_APPEND | O_CREAT | O_NOFOLLOW | O_NONBLOCK, 0600);
                if (fd >= 0) {
                    ssize_t ignored = write(fd, line, (size_t)n);
                    (void)ignored;
                    close(fd);
                }
            }
        }
    }
    close(lockfd);
}

static bool map_wire_current(const struct stat *current, double now) {
    return map_wire && map_previous.st_ino == current->st_ino &&
           map_previous.st_size == current->st_size &&
           map_previous.st_mtim.tv_sec == current->st_mtim.tv_sec &&
           map_previous.st_mtim.tv_nsec == current->st_mtim.tv_nsec &&
           (!map_expires || (now < map_expires && now >= map_expires - 6));
}

struct map_worker_result {
    struct stat previous;
    double expires;
    unsigned revision;
    size_t bytes;
};

static void map_worker_stop(void) {
    if (map_worker_pid > 0) {
        kill(map_worker_pid, SIGKILL);
        while (waitpid(map_worker_pid, NULL, 0) < 0 && errno == EINTR) {
        }
        map_worker_pid = 0;
    }
    if (map_worker_pipe >= 0) {
        close(map_worker_pipe);
        map_worker_pipe = -1;
    }
}

static void map_worker_tick(void) {
    if (!map_worker_pid)
        return;
    if (mw_pid || reset_waiting()) {
        http_slow("map_cancelled", map_worker_started, http_cpu_ms());
        map_worker_stop();
        return;
    }
    int status;
    pid_t done = waitpid(map_worker_pid, &status, WNOHANG);
    if (!done) {
        /* A busy parent may return after the deadline. Keep an already completed
         * valid result; only cancel a worker that is still running. */
        if (http_clock_ms() - map_worker_started > MAP_WORKER_TIMEOUT_MS) {
            http_slow("map_cancelled", map_worker_started, http_cpu_ms());
            map_worker_stop();
        }
        return;
    }
    if (done < 0) {
        if (errno == EINTR)
            return;
        map_worker_pid = 0;
        map_worker_stop();
        return;
    }
    map_worker_pid = 0;
    struct map_worker_result result;
    ssize_t n = read(map_worker_pipe, &result, sizeof result);
    close(map_worker_pipe);
    map_worker_pipe = -1;
    double epoch = num(get(state, "map_reset_pending"), "at", 0);
    if (!WIFEXITED(status) || WEXITSTATUS(status) || n != (ssize_t)sizeof result ||
        result.bytes > MAP_WIRE_MAX || epoch != map_worker_epoch) {
        if (WIFSIGNALED(status) && WTERMSIG(status) == SIGALRM)
            http_slow("map_cancelled", map_worker_started, http_cpu_ms());
        return;
    }
    char *wire = malloc(result.bytes + 1);
    if (!wire || lseek(map_worker_spool, 0, SEEK_SET) < 0) {
        free(wire);
        return;
    }
    size_t used = 0;
    while (used < result.bytes) {
        ssize_t got = read(map_worker_spool, wire + used, result.bytes - used);
        if (got <= 0)
            break;
        used += (size_t)got;
    }
    wire[used] = 0;
    if (used != result.bytes || strlen(wire) != result.bytes) {
        free(wire);
        return;
    }
    free(map_wire);
    map_wire = wire;
    map_previous = result.previous;
    map_expires = result.expires;
    map_revision = result.revision;
}

static void map_worker_close_fds(int client, int output) {
    DIR *dir = opendir("/proc/self/fd");
    if (!dir)
        return;
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        char *end;
        long fd = strtol(entry->d_name, &end, 10);
        if (!*end && fd > 2 && fd != client && fd != output && fd != map_worker_spool &&
            fd != dirfd(dir))
            close((int)fd);
    }
    closedir(dir);
}

static void map_response(int fd, const char *request) {
    if (!map_cache_owner)
        map_cache_owner = getpid();
    map_worker_tick();
    if (reset_waiting()) {
        if (!update_map_reset()) {
            json_response(fd, 200, reset_placeholder());
            return;
        }
        free(map_wire);
        map_wire = NULL;
        map_expires = 0;
    }
    struct stat current;
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    double now = t.tv_sec + t.tv_nsec / 1e9;
    if (!map_file || stat(map_file, &current) || map_wire_current(&current, now)) {
        map_response_sync(fd, request);
        return;
    }
    if (map_worker_pid) {
        error_response(fd, 503, "map_refresh_pending");
        return;
    }
    if (map_worker_spool < 0) {
        /* An unlinked temporary file cannot accumulate across hard restarts. */
        FILE *spool = tmpfile();
        if (spool) {
            map_worker_spool = dup(fileno(spool));
            fclose(spool);
        }
        if (map_worker_spool < 0) {
            error_response(fd, 503, "map_refresh_pending");
            return;
        }
        fcntl(map_worker_spool, F_SETFD, FD_CLOEXEC);
    }
    int channel[2];
    if (pipe(channel)) {
        error_response(fd, 503, "map_refresh_pending");
        return;
    }
    pid_t parent = getpid(), child = fork();
    if (child < 0) {
        close(channel[0]);
        close(channel[1]);
        error_response(fd, 503, "map_refresh_pending");
        return;
    }
    if (!child) {
        if (prctl(PR_SET_PDEATHSIG, SIGKILL) || getppid() != parent)
            _exit(126);
        map_worker_close_fds(fd, channel[1]);
        struct rlimit memory = {32u * 1024u * 1024u, 32u * 1024u * 1024u}, cpu = {3, 3};
        if (setrlimit(RLIMIT_AS, &memory) || setrlimit(RLIMIT_CPU, &cpu))
            _exit(125);
        /* Enforce wall time even if the parent's loop is temporarily busy. */
        signal(SIGALRM, SIG_DFL);
        alarm((MAP_WORKER_TIMEOUT_MS + 999) / 1000);
        long long start = http_clock_ms(), used = http_cpu_ms();
        /* Never inherit an HTTP client's position in the main loop or its locks. */
        map_response_sync(fd, request);
        http_slow("map_worker", start, used);
        if (map_wire && strlen(map_wire) <= MAP_WIRE_MAX) {
            struct map_worker_result result = {map_previous, map_expires, map_revision,
                                               strlen(map_wire)};
            size_t at = 0;
            bool ready =
                ftruncate(map_worker_spool, 0) == 0 && lseek(map_worker_spool, 0, SEEK_SET) >= 0;
            while (ready && at < result.bytes) {
                ssize_t n = write(map_worker_spool, map_wire + at, result.bytes - at);
                if (n <= 0)
                    ready = false;
                else
                    at += (size_t)n;
            }
            if (ready) {
                ssize_t written = write(channel[1], &result, sizeof result);
                if (written == (ssize_t)sizeof result)
                    _exit(0);
            }
        }
        _exit(1);
    }
    close(channel[1]);
    fcntl(channel[0], F_SETFL, O_NONBLOCK);
    map_worker_pipe = channel[0];
    map_worker_pid = child;
    map_worker_started = http_clock_ms();
    map_worker_epoch = num(get(state, "map_reset_pending"), "at", 0);
}

static void map_worker_cleanup(void) {
    map_worker_stop();
    free(map_wire);
    map_wire = NULL;
    if (map_worker_spool >= 0) {
        close(map_worker_spool);
        map_worker_spool = -1;
    }
}
#endif
