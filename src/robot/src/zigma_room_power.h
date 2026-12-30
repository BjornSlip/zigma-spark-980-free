#ifndef ZIGMA_ROOM_POWER_H
#define ZIGMA_ROOM_POWER_H
#include "zigma_room_plan.h"
#include <sys/stat.h>

static cJSON *rp_read(const char *file) {
    int fd = open(file, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return NULL;
    struct stat st;
    char *raw = NULL;
    cJSON *out = NULL;
    size_t used = 0;
    if (!fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_size > 0 && st.st_size <= 1024 * 1024) {
        raw = malloc((size_t)st.st_size + 1);
        while (raw && used < (size_t)st.st_size) {
            ssize_t n = read(fd, raw + used, (size_t)st.st_size - used);
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0)
                break;
            used += (size_t)n;
        }
        if (raw && used == (size_t)st.st_size) {
            raw[used] = 0;
            out = cJSON_ParseWithLengthOpts(raw, used + 1, NULL, 1);
        }
    }
    close(fd);
    free(raw);
    return out;
}

static long long rp_now(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t))
        return -1;
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static bool rp_before(long long end) {
    long long now = rp_now();
    return now >= 0 && now < end;
}

static bool rp_current(cJSON *o) {
    cJSON *h = rp_read("/tmp/zigma-core/health.json");
    bool ok = h && !strcmp(rp_str(h, "phase"), "receiving") &&
              cJSON_Compare(rp_get(h, "pid"), rp_get(o, "receiver_pid"), 1) &&
              cJSON_Compare(rp_get(h, "start_ticks"), rp_get(o, "receiver_start_ticks"), 1);
    cJSON_Delete(h);
    return ok;
}

struct rp_native {
    int aq;
};

static cJSON *rp_query(void *opaque, unsigned seq) {
    struct rp_native *native = opaque;
    int result;
    char tag[80];
    if (!rooms_request_tagged(native->aq, ROOMS_EDIT_REQUEST, "zone_info_rsp", seq, 5000, &result,
                              tag) ||
        result)
        return NULL;
    long long now = rp_now();
    if (now < 0)
        return NULL;
    long long end = now + 2000;
    do {
        cJSON *o = rp_read("/tmp/zigma-core/room-snapshot.json");
        if (o && rp_current(o) && !strcmp(rp_str(o, "zigma_request_id"), tag))
            return o;
        cJSON_Delete(o);
        nanosleep(&(struct timespec){0, 20000000}, NULL);
    } while (rp_before(end));
    return NULL;
}

static bool rp_save(void *opaque, const char *wire) {
    struct rp_native *native = opaque;
    int result;
    return rooms_request(native->aq, wire, "zone_save_rsp", 2, 8000, &result) && !result;
}

static bool rp_send(int aq, long type, const char *text) {
    struct {
        long type;
        char text[4096];
    } m = {0, {0}};

    m.type = type;
    if (strlen(text) >= sizeof m.text)
        return false;
    memcpy(m.text, text, strlen(text));
    return !msgsnd(aq, &m, sizeof m.text, IPC_NOWAIT);
}

static bool rp_mode(void *opaque) {
    struct rp_native *native = opaque;
    long long start = rp_now();
    if (start < 0)
        return false;
    if (!rp_send(native->aq, 4, "{\"ProtocolVersion\":\"1.0\",\"zone_policy_enable\":true}") ||
        !rp_send(native->aq, 8, "{\"ProtocolVersion\":\"1.0\"}"))
        return false;
    do {
        cJSON *o = rp_read("/tmp/zigma-core/settings.json"),
              *stamp = rp_get(o, "zone_policy_enable_at_ms");
        bool ok = rp_current(o) && cJSON_IsTrue(rp_get(o, "zone_policy_enable")) &&
                  cJSON_IsNumber(stamp) && stamp->valuedouble >= start;
        cJSON_Delete(o);
        if (ok)
            return true;
        nanosleep(&(struct timespec){0, 20000000}, NULL);
    } while (rp_before(start + 5000));
    return false;
}

static bool rp_ready(void *opaque) {
    (void)opaque;
    cJSON *s = rp_read("/tmp/zigma-free/observation/status.json");
    const char *w = rp_str(s, "working_status");
    cJSON *read_at = rp_get(s, "cache_read_at"), *link_at = rp_get(s, "local_link_received_at");
    double now = time(NULL);
    bool ok = (!strcmp(w, "Standby") || !strcmp(w, "Hibernating") || !strcmp(w, "PileCharging") ||
               !strcmp(w, "DirCharging") || !strcmp(w, "CleanDone")) &&
              !strcmp(rp_str(s, "error"), "NoError") && cJSON_IsNumber(read_at) &&
              now >= read_at->valuedouble && now - read_at->valuedouble <= 15 &&
              cJSON_IsNumber(link_at) && now >= link_at->valuedouble &&
              now - link_at->valuedouble <= 45;
    cJSON_Delete(s);
    return ok;
}

static bool rp_start(void *opaque, cJSON *rooms) {
    struct rp_native *native = opaque;
    cJSON *o = cJSON_CreateObject(), *a = cJSON_AddArrayToObject(o, "selected_zone");
    cJSON_AddStringToObject(o, "ProtocolVersion", "1.0");
    cJSON *r;
    cJSON_ArrayForEach(r, rooms) {
        cJSON *item = cJSON_CreateObject();
        cJSON_AddItemToObject(item, "room_id", cJSON_Duplicate(rp_get(r, "room_id"), 1));
        cJSON_AddItemToObject(item, "times", cJSON_Duplicate(rp_get(r, "times"), 1));
        cJSON_AddItemToArray(a, item);
    }
    char *text = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    bool ok = text && rp_send(native->aq, 1, text);
    free(text);
    return ok;
}

static int rooms_power_plan(int aq, const char *file) {
    cJSON *plan = rp_read(file);
    if (!plan)
        return 1;
    int lock = open("/tmp/zigma-core/room-command.lock", O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (lock < 0 || flock(lock, LOCK_EX | LOCK_NB)) {
        if (lock >= 0)
            close(lock);
        cJSON_Delete(plan);
        return 1;
    }
    int navigation = open("/tmp/zigma-navigation.lock", O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (navigation < 0 || flock(navigation, LOCK_EX | LOCK_NB)) {
        if (navigation >= 0)
            close(navigation);
        close(lock);
        cJSON_Delete(plan);
        return 1;
    }
    struct rp_native native = {aq};
    const struct room_power_ops ops = {rp_query, rp_save, rp_mode, rp_ready, rp_start};
    int rc = room_power_execute(plan, &ops, &native);
    close(navigation);
    close(lock);
    cJSON_Delete(plan);
    if (rc)
        fputs("Room policy setup failed or is uncertain; cleaning was not dispatched. Do not retry "
              "automatically.\n",
              stderr);
    return rc;
}
#endif
