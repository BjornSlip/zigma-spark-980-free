#ifndef ZIGMA_LOCAL_REPORT_MAPS_H
#define ZIGMA_LOCAL_REPORT_MAPS_H
#include "zigma_sessions.h"
#include <sys/statvfs.h>

/* Independent, bounded local snapshots; never fabricate native IPC events.
 * RLE cells keep JSON compact without losing the floor grid or recorded path. */
#define LM_BUDGET (1024u * 1024u)
#define LM_FILE_MAX 262144u

static bool lm_path(char file[1200], const char *id) {
    return zs_hex(id) && snprintf(file, 1200, "%s/report-maps/%s.json", data_dir, id) < 1200;
}

static bool lm_id(const cJSON *report, char id[65]) {
    double start = num((cJSON *)report, "session_id", 0);
    if (start <= 0)
        return false;
    cJSON *key = cJSON_CreateObject();
    setnum(key, "local_session", start);
    bool ok = zs_digest(key, id);
    cJSON_Delete(key);
    return ok;
}

static cJSON *lm_load(const char *id) {
    char file[1200];
    if (!lm_path(file, id))
        return NULL;
    char folder[1200];
    snprintf(folder, sizeof folder, "%s/report-maps", data_dir);
    struct stat st;
    if (lstat(folder, &st) || !S_ISDIR(st.st_mode) || st.st_uid != geteuid() || (st.st_mode & 0077))
        return NULL;
    char name[80];
    snprintf(name, sizeof name, "%s.json", id);
    return zs_load(folder, name, LM_FILE_MAX);
}

static cJSON *lm_decode(cJSON *raw) {
    int w = num(raw, "width", 0), h = num(raw, "height", 0);
    if (num(raw, "schema", 0) != 1 || w < 1 || h < 1 || w > 2048 || h > 2048 || w * h > 262144 ||
        !cJSON_IsArray(get(raw, "cells_rle")) || !cJSON_IsArray(get(raw, "path")) ||
        cJSON_GetArraySize(get(raw, "path")) > 20000)
        return NULL;
    cJSON *cells = cJSON_CreateArray(), *run;
    int count = 0;
    cJSON_ArrayForEach(run, get(raw, "cells_rle")) {
        cJSON *v = cJSON_GetArrayItem(run, 0), *n = cJSON_GetArrayItem(run, 1);
        if (cJSON_GetArraySize(run) != 2 || !cJSON_IsNumber(v) || !cJSON_IsNumber(n) ||
            v->valuedouble != v->valueint || v->valueint < 0 || v->valueint > 3 ||
            n->valuedouble != n->valueint || n->valueint <= 0 || n->valueint > w * h - count) {
            cJSON_Delete(cells);
            return NULL;
        }
        count += n->valueint;
        for (int i = 0; i < n->valueint; i++)
            cJSON_AddItemToArray(cells, cJSON_CreateNumber(v->valueint));
    }
    if (count != w * h) {
        cJSON_Delete(cells);
        return NULL;
    }
    cJSON *point;
    cJSON_ArrayForEach(point, get(raw, "path")) {
        cJSON *px = get(point, "x"), *py = get(point, "y");
        double x = cJSON_IsNumber(px) ? px->valuedouble : NAN;
        double y = cJSON_IsNumber(py) ? py->valuedouble : NAN;
        if (!isfinite(x) || !isfinite(y) || x < 0 || y < 0 || x >= w || y >= h) {
            cJSON_Delete(cells);
            return NULL;
        }
    }
    cJSON *out = cJSON_Duplicate(raw, 1);
    cJSON_DeleteItemFromObjectCaseSensitive(out, "cells_rle");
    cJSON_AddItemToObject(out, "cells", cells);
    setbool(out, "available", true);
    setstr(out, "source", "local_report_snapshot");
    setstr(out, "freshness", "historical");
    return out;
}

struct lm_entry {
    char name[80];
    off_t bytes;
    double created;
};

static int lm_order(const void *a, const void *b) {
    const struct lm_entry *x = a, *y = b;
    if (x->created != y->created)
        return x->created < y->created ? -1 : 1;
    return strcmp(x->name, y->name);
}

static bool lm_prune(size_t incoming, const char *keep) {
    char folder[1200];
    snprintf(folder, sizeof folder, "%s/report-maps", data_dir);
    DIR *d = opendir(folder);
    if (!d)
        return errno == ENOENT && !incoming;
    struct lm_entry entries[512];
    unsigned n = 0;
    size_t bytes = 0;
    bool ok = true;
    struct dirent *entry;
    while ((entry = readdir(d))) {
        if (strlen(entry->d_name) != 69 || strcmp(entry->d_name + 64, ".json"))
            continue;
        char id[65];
        memcpy(id, entry->d_name, 64);
        id[64] = 0;
        if (!zs_hex(id))
            continue;
        struct stat st;
        if (n == 512 || fstatat(dirfd(d), entry->d_name, &st, AT_SYMLINK_NOFOLLOW) ||
            !S_ISREG(st.st_mode)) {
            ok = false;
            break;
        }
        if (keep && !strcmp(keep, entry->d_name))
            continue;
        cJSON *raw = lm_load(id);
        double at = num(raw, "captured_at", 0);
        cJSON_Delete(raw);
        if (zr_expired(at, time(NULL))) {
            if (unlinkat(dirfd(d), entry->d_name, 0)) {
                ok = false;
                break;
            }
            continue;
        }
        memcpy(entries[n].name, entry->d_name, 70);
        entries[n].bytes = st.st_size;
        entries[n++].created = at;
        bytes += (size_t)st.st_size;
    }
    if (n > 1)
        qsort(entries, n, sizeof entries[0], lm_order);
    struct statvfs space;
    if (statvfs(folder, &space))
        ok = false;
    if (ok &&
        (unsigned long long)space.f_bavail * space.f_frsize + bytes < incoming + 1024u * 1024u)
        ok = false; /* Do not discard maps if their removal cannot admit the write. */
    for (unsigned i = 0;
         ok && (bytes + incoming > LM_BUDGET || n - i + (incoming != 0) > 512 ||
                (unsigned long long)space.f_bavail * space.f_frsize < incoming + 1024u * 1024u);
         i++) {
        if (i == n || unlinkat(dirfd(d), entries[i].name, 0)) {
            ok = false;
            break;
        }
        bytes -= (size_t)entries[i].bytes;
        if (statvfs(folder, &space))
            ok = false;
    }
    if (fsync(dirfd(d)))
        ok = false;
    closedir(d);
    return ok;
}

static bool lm_capture(cJSON *report) {
    if (!map_file || reset_waiting())
        return false;
    cJSON *map = tg_read(map_file, 2 * 1024 * 1024);
    int w = num(map, "width", 0), h = num(map, "height", 0);
    double start = num(report, "session_id", 0), changed = num(map, "path_changed_at", 0);
    time_t now = time(NULL);
    if (start <= 0 || changed < start || changed > now || w < 1 || h < 1 || w > 2048 || h > 2048 ||
        w * h > 262144 || cJSON_GetArraySize(get(map, "cells")) != w * h ||
        !cJSON_IsString(get(map, "map_id")) || !cJSON_IsArray(get(map, "path"))) {
        cJSON_Delete(map);
        return false;
    }
    cJSON *raw = cJSON_CreateObject(), *runs = cJSON_CreateArray();
    setnum(raw, "schema", 1);
    setnum(raw, "session_id", start);
    setnum(raw, "captured_at", now);
    setnum(raw, "width", w);
    setnum(raw, "height", h);
    setstr(raw, "map_id", str(map, "map_id", ""));
    for (const char **k = (const char *[]){"map_origin", "dock", "path", NULL}; *k; k++)
        if (get(map, *k))
            cJSON_AddItemToObject(raw, *k, cJSON_Duplicate(get(map, *k), 1));
    int previous = -1, count = 0, run_count = 0;
    cJSON *cell;
    cJSON_ArrayForEach(cell, get(map, "cells")) {
        if (!cJSON_IsNumber(cell) || cell->valuedouble != cell->valueint || cell->valueint < 0 ||
            cell->valueint > 3) {
            cJSON_Delete(map);
            cJSON_Delete(raw);
            cJSON_Delete(runs);
            return false;
        }
        if (previous != cell->valueint && count) {
            if (run_count++ >= 32768) {
                cJSON_Delete(map);
                cJSON_Delete(raw);
                cJSON_Delete(runs);
                return false;
            }
            cJSON *run = cJSON_CreateArray();
            cJSON_AddItemToArray(run, cJSON_CreateNumber(previous));
            cJSON_AddItemToArray(run, cJSON_CreateNumber(count));
            cJSON_AddItemToArray(runs, run);
            count = 0;
        }
        previous = cell->valueint;
        count++;
    }
    cJSON *run = cJSON_CreateArray();
    cJSON_AddItemToArray(run, cJSON_CreateNumber(previous));
    cJSON_AddItemToArray(run, cJSON_CreateNumber(count));
    cJSON_AddItemToArray(runs, run);
    cJSON_AddItemToObject(raw, "cells_rle", runs);
    char *text = cJSON_PrintUnformatted(raw);
    cJSON *checked = text && strlen(text) <= LM_FILE_MAX ? lm_decode(raw) : NULL;
    char id[65], file[1200], folder[1200], name[80];
    bool ok = checked && lm_id(report, id) && lm_path(file, id);
    if (checked)
        setstr(report, "map_id", str(map, "map_id", ""));
    snprintf(folder, sizeof folder, "%s/report-maps", data_dir);
    if (ok && mkdir(folder, 0700) && errno != EEXIST)
        ok = false;
    struct stat st;
    if (ok && (lstat(folder, &st) || !S_ISDIR(st.st_mode) || st.st_uid != geteuid() ||
               (st.st_mode & 0077)))
        ok = false;
    if (ok) {
        snprintf(name, sizeof name, "%s.json", id);
        ok = lm_prune(strlen(text), name) && atomic_write(file, text);
    }
    if (ok) {
        setstr(report, "local_map_id", id);
        setstr(report, "map_id", str(map, "map_id", ""));
    }
    free(text);
    cJSON_Delete(checked);
    cJSON_Delete(raw);
    cJSON_Delete(map);
    return ok;
}
#endif
