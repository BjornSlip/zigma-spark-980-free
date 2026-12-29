#ifndef ZIGMA_TELEGRAM_TEMP_H
#define ZIGMA_TELEGRAM_TEMP_H

/* A held directory lock protects both the agent and its HTTPS child. Legacy
 * directories have no lock marker: only reclaim those when no peer is alive. */
static const char tg_tmp_marker[] = "zigma-telegram-temp-v1\n";

static bool tg_tmp_name(const char *name) {
    const char *prefix = "zigma-telegram-";
    size_t n = strlen(prefix);
    if (strncmp(name, prefix, n) || strlen(name + n) != 6)
        return false;
    for (const char *p = name + n; *p; p++)
        if (!isalnum((unsigned char)*p))
            return false;
    return true;
}

static bool tg_tmp_file(const char *name) {
    if (!strcmp(name, ".owner") || !strcmp(name, "body.json") || !strcmp(name, "response.json") ||
        !strcmp(name, "caption.txt"))
        return true;
    if (strlen(name) != 36 || strcmp(name + 32, ".png"))
        return false;
    for (int i = 0; i < 32; i++)
        if (!isdigit((unsigned char)name[i]) && (name[i] < 'a' || name[i] > 'f'))
            return false;
    return true;
}

static bool tg_tmp_legacy_idle(const char *proc) {
    DIR *dir = opendir(proc);
    if (!dir)
        return false;
    bool idle = true;
    size_t checked = 0;
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        if (++checked > 4096) {
            idle = false;
            break;
        }
        const char *name = entry->d_name;
        if (!*name || strspn(name, "0123456789") != strlen(name) ||
            strtol(name, NULL, 10) == getpid())
            continue;
        char path[512], exe[512];
        if (snprintf(path, sizeof path, "%s/%s/exe", proc, name) >= (int)sizeof path) {
            idle = false;
            break;
        }
        ssize_t n = readlink(path, exe, sizeof exe - 1);
        if (n < 0) {
            if (errno != ENOENT) {
                idle = false;
                break;
            }
            continue;
        }
        if (n == (ssize_t)sizeof exe - 1) {
            idle = false;
            break;
        }
        exe[n] = 0;
        const char *base = strrchr(exe, '/');
        base = base ? base + 1 : exe;
        const char *peers[] = {"free-zigma-agent-arm", "zigma-curl-arm"};
        for (size_t i = 0; i < sizeof peers / sizeof *peers; i++) {
            size_t len = strlen(peers[i]);
            if (!strncmp(base, peers[i], len) && (!base[len] || !strcmp(base + len, " (deleted)")))
                idle = false;
        }
        if (!idle)
            break;
    }
    closedir(dir);
    return idle;
}

static bool tg_tmp_contents(int fd) {
    int copy = dup(fd);
    DIR *dir = copy < 0 ? NULL : fdopendir(copy);
    if (!dir) {
        if (copy >= 0)
            close(copy);
        return false;
    }
    bool safe = true;
    unsigned count = 0;
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        const char *name = entry->d_name;
        if (!strcmp(name, ".") || !strcmp(name, ".."))
            continue;
        struct stat st;
        if (++count > 64 || !tg_tmp_file(name) || fstatat(fd, name, &st, AT_SYMLINK_NOFOLLOW) ||
            !S_ISREG(st.st_mode) || st.st_uid != geteuid() || st.st_nlink != 1) {
            safe = false;
            break;
        }
    }
    closedir(dir);
    return safe;
}

static unsigned tg_tmp_sweep(const char *root, const char *proc) {
    DIR *dir = opendir(root);
    if (!dir)
        return 0;
    bool legacy_idle = tg_tmp_legacy_idle(proc);
    unsigned removed = 0, checked = 0, candidates = 0;
    struct dirent *entry;
    while ((entry = readdir(dir)) && ++checked <= 4096 && candidates < 128) {
        const char *name = entry->d_name;
        if (!tg_tmp_name(name))
            continue;
        candidates++;
        int fd = openat(dirfd(dir), name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (fd < 0)
            continue;
        struct stat st, marker, current;
        bool safe = !fstat(fd, &st) && st.st_uid == geteuid() && !(st.st_mode & 077) &&
                    !flock(fd, LOCK_EX | LOCK_NB);
        if (safe) {
            if (fstatat(fd, ".owner", &marker, AT_SYMLINK_NOFOLLOW))
                safe = errno == ENOENT && legacy_idle;
            else if (!S_ISREG(marker.st_mode) || marker.st_uid != geteuid() ||
                     marker.st_nlink != 1) {
                safe = false;
            } else {
                int owner = openat(fd, ".owner", O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
                char text[sizeof tg_tmp_marker];
                ssize_t n = owner < 0 ? -1 : read(owner, text, sizeof text);
                if (owner >= 0)
                    close(owner);
                safe = S_ISREG(marker.st_mode) && marker.st_uid == geteuid() &&
                       marker.st_nlink == 1 && n == (ssize_t)sizeof tg_tmp_marker - 1 &&
                       !memcmp(text, tg_tmp_marker, sizeof tg_tmp_marker - 1);
            }
        }
        if (safe && tg_tmp_contents(fd)) {
            int copy = dup(fd);
            DIR *files = copy < 0 ? NULL : fdopendir(copy);
            if (files) {
                rewinddir(files);
                struct dirent *file;
                while ((file = readdir(files)))
                    if (tg_tmp_file(file->d_name))
                        unlinkat(fd, file->d_name, 0);
                closedir(files);
                if (!fstatat(dirfd(dir), name, &current, AT_SYMLINK_NOFOLLOW) &&
                    current.st_dev == st.st_dev && current.st_ino == st.st_ino &&
                    !unlinkat(dirfd(dir), name, AT_REMOVEDIR))
                    removed++;
            } else if (copy >= 0)
                close(copy);
        }
        close(fd);
    }
    closedir(dir);
    return removed;
}

static bool tg_tmp_create(const char *root, char *out, size_t capacity, int *lockfd) {
    if (snprintf(out, capacity, "%s/zigma-telegram-XXXXXX", root) >= (int)capacity ||
        !mkdtemp(out)) {
        *out = 0;
        return false;
    }
    int fd = open(out, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    int owner = -1;
    bool ok = fd >= 0 && !flock(fd, LOCK_EX | LOCK_NB);
    if (ok) {
        owner = openat(fd, ".owner", O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
        ok = owner >= 0 && write(owner, tg_tmp_marker, sizeof tg_tmp_marker - 1) ==
                               (ssize_t)sizeof tg_tmp_marker - 1;
    }
    if (owner >= 0)
        close(owner);
    if (!ok) {
        if (fd >= 0) {
            unlinkat(fd, ".owner", 0);
            close(fd);
        }
        rmdir(out);
        *out = 0;
        return false;
    }
    *lockfd = fd;
    return true;
}
#endif
