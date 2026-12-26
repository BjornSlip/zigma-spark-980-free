/* Opt-in durable, content-addressed records. No raw IPC or credentials. */
#include "mbedtls/sha256.h"
#include <sys/statvfs.h>
static const char *data_dir;
static int data_lock = -1;
static unsigned long long store_bytes, store_removed_maps, store_expired, store_rejected;
static unsigned store_files;
static const char *store_state = "ready";
static time_t store_last_rejected;
static unsigned long store_revision;

static bool durable_write(const char *name, const cJSON *o) {
    char path[1200], tmp[1220];
    if (snprintf(path, sizeof path, "%s/%s", data_dir, name) >= (int)sizeof path)
        return false;
    if (snprintf(tmp, sizeof tmp, "%s.new", path) >= (int)sizeof tmp)
        return false;
    char *raw = cJSON_PrintUnformatted(o);
    if (!raw)
        return false;
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0600);
    bool ok = false;
    if (fd >= 0) {
        size_t n = strlen(raw), off = 0;
        while (off < n) {
            ssize_t r = write(fd, raw + off, n - off);
            if (r < 0 && errno == EINTR)
                continue;
            if (r <= 0)
                break;
            off += (size_t)r;
        }
        ok = off == n && !fsync(fd);
        if (close(fd))
            ok = false;
    }
    free(raw);
    if (ok && rename(tmp, path) == 0) {
        int dir = open(data_dir, O_RDONLY | O_DIRECTORY);
        if (dir < 0)
            return false;
        ok = fsync(dir) == 0;
        close(dir);
        return ok;
    }
    unlink(tmp);
    return false;
}

static cJSON *store_health(void) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "state", store_state);
    cJSON_AddNumberToObject(o, "bytes", (double)store_bytes);
    cJSON_AddNumberToObject(o, "limit_bytes", ZREPORT_STORE_BYTES);
    cJSON_AddNumberToObject(o, "files", store_files);
    cJSON_AddNumberToObject(o, "retention_days", 365);
    cJSON_AddNumberToObject(o, "maps_removed", (double)store_removed_maps);
    cJSON_AddNumberToObject(o, "expired_removed", (double)store_expired);
    cJSON_AddNumberToObject(o, "rejected", (double)store_rejected);
    cJSON_AddNumberToObject(o, "last_rejected_at", (double)store_last_rejected);
    return o;
}

/* Persist diagnostics independently of receiver health/process restarts. Archive
 * failures must not stop live IPC consumption or trigger supervisor restart loops. */
static void store_status(void) {
    if (!data_dir)
        return;
    cJSON *o = store_health();
    if (!durable_write("storage-status.json", o))
        store_state = "io_error";
    cJSON_Delete(o);
}

struct store_entry {
    char name[100];
    unsigned long long bytes;
    double received;
    bool spatial;
    bool valid;
};

static int store_order(const void *a, const void *b) {
    const struct store_entry *x = a, *y = b;
    if (x->received != y->received)
        return x->received < y->received ? -1 : 1;
    return strcmp(x->name, y->name);
}

static bool store_remove(int dir, struct store_entry *e, bool expired) {
    if (unlinkat(dir, e->name, 0) || fsync(dir))
        return false;
    store_bytes -= e->bytes;
    store_files--;
    e->bytes = 0;
    if (expired)
        store_expired++;
    else
        store_removed_maps++;
    store_revision++;
    return true;
}

/* Reserve space for the complete event envelope. Expire valid events after a
 * year; under pressure evict only oldest validated maps, retaining summaries.
 * Unrecognized/corrupt files and symlinks are never retention candidates. */
static bool store_reserve(size_t incoming, time_t now) {
    DIR *d = opendir(data_dir);
    if (!d) {
        store_state = "io_error";
        return false;
    }
    struct store_entry *entries = NULL;
    size_t count = 0, capacity = 0;
    bool ok = true;
    store_bytes = 0;
    store_files = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        bool spatial = !strncmp(e->d_name, "spatial-", 8);
        size_t prefix = spatial ? 8 : 7;
        if ((!spatial && strncmp(e->d_name, "record-", 7)) || strlen(e->d_name) != prefix + 69 ||
            strcmp(e->d_name + prefix + 64, ".json"))
            continue;
        char id[65];
        memcpy(id, e->d_name + prefix, 64);
        id[64] = 0;
        if (!zs_hex(id))
            continue;
        struct stat st;
        if (fstatat(dirfd(d), e->d_name, &st, AT_SYMLINK_NOFOLLOW) || !S_ISREG(st.st_mode) ||
            count >= ZREPORT_EVENT_LIMIT) {
            ok = false;
            break;
        }
        if (count == capacity) {
            size_t next = capacity ? capacity * 2 : 64;
            struct store_entry *grown = realloc(entries, next * sizeof *entries);
            if (!grown) {
                ok = false;
                break;
            }
            entries = grown;
            capacity = next;
        }
        struct store_entry *item = &entries[count++];
        memset(item, 0, sizeof *item);
        memcpy(item->name, e->d_name, strlen(e->d_name) + 1);
        item->bytes = (unsigned long long)st.st_size;
        item->spatial = spatial;
        cJSON *event = zs_event(data_dir, spatial ? "spatial" : "record", id);
        item->valid = event != NULL;
        const cJSON *at = zs_get(event, "received_at");
        if (cJSON_IsNumber(at) && isfinite(at->valuedouble) && at->valuedouble >= 0)
            item->received = at->valuedouble;
        cJSON_Delete(event);
        store_bytes += item->bytes;
        store_files++;
    }
    if (ok) {
        if (count > 1)
            qsort(entries, count, sizeof *entries, store_order);
        for (size_t i = 0; i < count && ok; i++)
            if (entries[i].valid && zr_expired(entries[i].received, now))
                ok = store_remove(dirfd(d), &entries[i], true);
    }
    struct statvfs space;
    if (ok && statvfs(data_dir, &space))
        ok = false;
    unsigned long long available = ok ? (unsigned long long)space.f_bavail * space.f_frsize : 0;
    bool possible = incoming <= ZREPORT_STORE_BYTES;
    /* Do not discard maps when even removing every eligible map cannot admit
     * this event (for example, summaries alone fill the budget). */
    unsigned long long removable = 0;
    unsigned removable_files = 0;
    for (size_t i = 0; i < count; i++)
        if (entries[i].bytes && entries[i].valid && entries[i].spatial) {
            removable += entries[i].bytes;
            removable_files++;
        }
    if (store_bytes - removable + incoming > ZREPORT_STORE_BYTES ||
        store_files - removable_files + (incoming != 0) > ZREPORT_EVENT_LIMIT ||
        available + removable < incoming + 1024u * 1024u)
        possible = false;
    for (size_t i = 0; ok && possible; i++) {
        bool fits = store_bytes + incoming <= ZREPORT_STORE_BYTES &&
                    store_files + (incoming != 0) <= ZREPORT_EVENT_LIMIT &&
                    available >= incoming + 1024u * 1024u;
        if (fits)
            break;
        if (i == count) {
            possible = false;
            break;
        }
        struct store_entry *item = &entries[i];
        if (item->bytes && item->valid && item->spatial) {
            ok = store_remove(dirfd(d), item, false);
            if (ok && statvfs(data_dir, &space))
                ok = false;
            if (ok)
                available = (unsigned long long)space.f_bavail * space.f_frsize;
        }
    }
    free(entries);
    closedir(d);
    store_state = !ok ? "io_error" : !possible ? "full" : "ready";
    return ok && possible;
}

static void store_maintenance(time_t now) {
    if (!data_dir)
        return;
    store_reserve(0, now);
    store_status();
}

static bool store_open(void) {
    if (!data_dir)
        return true;
    if (mkdir(data_dir, 0700) && errno != EEXIST)
        return false;
    struct stat st;
    if (lstat(data_dir, &st) || !S_ISDIR(st.st_mode) || st.st_uid != geteuid() ||
        (st.st_mode & 0077))
        return false;
    char path[1200];
    if (snprintf(path, sizeof path, "%s/store.lock", data_dir) >= (int)sizeof path)
        return false;
    data_lock = open(path, O_RDWR | O_CREAT | O_NOFOLLOW, 0600);
    if (data_lock < 0 || flock(data_lock, LOCK_EX | LOCK_NB))
        return false;
    cJSON *prior = zs_load(data_dir, "storage-status.json", 4096);
    const char *fields[] = {"maps_removed", "expired_removed", "rejected", NULL};
    unsigned long long *values[] = {&store_removed_maps, &store_expired, &store_rejected};
    for (unsigned i = 0; fields[i]; i++) {
        const cJSON *v = zs_get(prior, fields[i]);
        if (cJSON_IsNumber(v) && isfinite(v->valuedouble) && v->valuedouble >= 0 &&
            v->valuedouble < 9007199254740992.0)
            *values[i] = (unsigned long long)v->valuedouble;
    }
    const cJSON *at = zs_get(prior, "last_rejected_at");
    if (cJSON_IsNumber(at) && at->valuedouble > 0 && at->valuedouble <= 2147483647.0)
        store_last_rejected = (time_t)at->valuedouble;
    cJSON_Delete(prior);
    store_maintenance(time(NULL));
    return true;
}

static void archive_record(const char *kind, const cJSON *in) {
    if (!data_dir)
        return;
    char *raw = cJSON_PrintUnformatted(in);
    if (!raw) {
        store_state = "io_error";
        return;
    }
    unsigned char digest[32];
    int result = mbedtls_sha256((unsigned char *)raw, strlen(raw), digest, 0);
    free(raw);
    if (result) {
        store_state = "io_error";
        return;
    }
    char name[100], hex[65];
    for (unsigned i = 0; i < 32; i++)
        snprintf(hex + 2 * i, 3, "%02x", digest[i]);
    snprintf(name, sizeof name, "%s-%s.json", kind, hex);
    char path[1200];
    if (snprintf(path, sizeof path, "%s/%s", data_dir, name) >= (int)sizeof path) {
        store_state = "io_error";
        return;
    }
    struct stat st;
    if (!lstat(path, &st)) {
        if (!S_ISREG(st.st_mode))
            store_state = "io_error";
        return;
    }
    if (errno != ENOENT) {
        store_state = "io_error";
        return;
    }
    cJSON *o = stamp();
    cJSON_AddStringToObject(o, "event_id", hex);
    cJSON_AddStringToObject(o, "kind", kind);
    cJSON_AddItemToObject(o, "payload", cJSON_Duplicate(in, 1));
    char *envelope = cJSON_PrintUnformatted(o);
    size_t bytes = envelope ? strlen(envelope) : 0;
    free(envelope);
    /* Reject an unarchivable event before evicting any existing map. */
    if (!bytes || bytes > 262144) {
        store_state = "event_too_large";
        store_rejected++;
        store_last_rejected = time(NULL);
    } else if (!store_reserve(bytes, time(NULL)) || !durable_write(name, o)) {
        if (!strcmp(store_state, "ready"))
            store_state = "io_error";
        store_rejected++;
        store_last_rejected = time(NULL);
    } else {
        store_bytes += bytes;
        store_files++;
        store_revision++;
    }
    cJSON_Delete(o);
    store_status();
}
