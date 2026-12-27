/* Read-only authenticated API; never consumes IPC or sends notifications. */
#include "zigma_sessions.h"
#include "zigma_report_map.h"
static const char *core_records_dir;

static cJSON *sessions_catalog(void) {
    static unsigned long long previous;
    static cJSON *cached;
    if (!core_records_dir)
        return NULL;
    DIR *d = opendir(core_records_dir);
    if (!d)
        return NULL;
    struct dirent *entry;
    unsigned long long signature = 0;
    bool valid = true;
    while ((entry = readdir(d))) {
        if (strncmp(entry->d_name, "record-", 7) && strncmp(entry->d_name, "spatial-", 8))
            continue;
        struct stat st;
        if (fstatat(dirfd(d), entry->d_name, &st, AT_SYMLINK_NOFOLLOW)) {
            valid = false;
            break;
        }
        unsigned long long hash = 1469598103934665603ULL;
        for (const unsigned char *p = (unsigned char *)entry->d_name; *p; p++)
            hash = (hash ^ *p) * 1099511628211ULL;
        hash ^= (unsigned long long)st.st_ino;
        hash = hash * 1099511628211ULL ^ (unsigned long long)st.st_size;
        hash = hash * 1099511628211ULL ^ (unsigned long long)st.st_ctim.tv_sec;
        hash = hash * 1099511628211ULL ^ (unsigned long long)st.st_ctim.tv_nsec;
        signature += hash;
    }
    closedir(d);
    if (!valid)
        return NULL;
    if (!cached || signature != previous) {
        cJSON *next = zs_catalog(core_records_dir);
        if (!next)
            return NULL;
        cJSON_Delete(cached);
        cached = next;
        previous = signature;
    }
    return cJSON_Duplicate(cached, 1);
}

/* A vendor report has wall times without a zone, and some builds write UTC whatever TZ says. The
 * record is stored as the report arrives, so its file time shows which zone the end time used. */
static bool sessions_wall(const char *text, bool utc, time_t *at) {
    struct tm tm = {0};
    if (sscanf(text, "%d-%d-%d %d:%d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday, &tm.tm_hour,
               &tm.tm_min) != 5)
        return false;
    tm.tm_year -= 1900;
    tm.tm_mon--;
    tm.tm_isdst = -1;
    *at = utc ? timegm(&tm) : mktime(&tm);
    return *at != (time_t)-1;
}

static bool sessions_arrived(time_t end, time_t stored) {
    /* The end time has no seconds; delivery takes moments. Zones differ by at least 30 min. */
    return stored >= end - 60 && stored <= end + 600;
}

static void sessions_times(cJSON *catalog) {
    cJSON *row;
    cJSON_ArrayForEach(row, get(catalog, "items")) {
        if (strcmp(str(row, "time_basis", ""), "native_local_time_timezone_unknown"))
            continue;
        const char *id = cJSON_GetStringValue(cJSON_GetArrayItem(get(row, "record_events"), 0));
        char file[1200], a[32], b[32];
        struct stat st;
        if (!id || !core_records_dir ||
            snprintf(file, sizeof file, "%s/record-%s.json", core_records_dir, id) >=
                (int)sizeof file ||
            lstat(file, &st))
            continue;
        time_t start, end;
        if (sessions_wall(str(row, "ended", ""), false, &end) &&
            sessions_arrived(end, st.st_mtime)) {
            setstr(row, "time_basis", "robot_local_time");
            continue;
        }
        struct tm tm;
        if (!sessions_wall(str(row, "ended", ""), true, &end) ||
            !sessions_arrived(end, st.st_mtime) ||
            !sessions_wall(str(row, "started", ""), true, &start) || !localtime_r(&start, &tm) ||
            !strftime(a, sizeof a, "%Y-%m-%d %H:%M", &tm) || !localtime_r(&end, &tm) ||
            !strftime(b, sizeof b, "%Y-%m-%d %H:%M", &tm))
            continue; /* No proof: keep the vendor text and its unknown zone. */
        setstr(row, "started", a);
        setstr(row, "ended", b);
        setstr(row, "time_basis", "native_utc_converted");
    }
}

static bool sessions_has(cJSON *array, const char *id) {
    cJSON *v;
    cJSON_ArrayForEach(v, array) if (cJSON_IsString(v) && !strcmp(v->valuestring, id)) return true;
    return false;
}

static double sessions_number(cJSON *row, const char *key, double fallback) {
    cJSON *v = get(row, key);
    return cJSON_IsNumber(v) && isfinite(v->valuedouble) ? v->valuedouble : fallback;
}

static void sessions_refs(cJSON *row, const char *key, cJSON *refs) {
    cJSON *array = get(row, key), *v;
    if (!array)
        array = cJSON_AddArrayToObject(row, key);
    cJSON_ArrayForEach(v, refs) if (cJSON_IsString(v) && !sessions_has(array, v->valuestring))
        cJSON_AddItemToArray(array, cJSON_Duplicate(v, 1));
}

static bool sessions_overlap(cJSON *a, cJSON *b) {
    double as = sessions_number(a, "started_epoch", -1), ae = sessions_number(a, "ended_epoch", -1),
           bs = sessions_number(b, "started_epoch", -1), be = sessions_number(b, "ended_epoch", -1);
    if (as < 0 || bs < 0)
        return false;
    return (as < be && bs < ae) || (as == bs && ae == be);
}

static bool sessions_finished(cJSON *row) {
    const char *outcome = str(row, "outcome", "");
    return !strcmp(outcome, "finished_reported") || !strcmp(outcome, "local_finish_reported");
}

static void sessions_prepare(cJSON *row) {
    bool local = !strcmp(str(row, "source", ""), "local_report");
    if (!get(row, "source"))
        setstr(row, "source", "native_report");
    if (!get(row, "members")) {
        cJSON *members = cJSON_AddArrayToObject(row, "members");
        cJSON_AddItemToArray(members, cJSON_CreateString(str(row, "id", "")));
        setnum(row, "native_count", local ? 0 : 1);
        setnum(row, "local_count", local ? 1 : 0);
        cJSON_AddArrayToObject(row, "native_maps");
        cJSON_AddArrayToObject(row, "local_maps");
        sessions_refs(row, "native_maps", get(row, "map_events"));
        const char *id = str(row, "local_map_id", "");
        char file[1200];
        struct stat st;
        if (lm_path(file, id) && !lstat(file, &st) && S_ISREG(st.st_mode))
            cJSON_AddItemToArray(get(row, "local_maps"), cJSON_CreateString(id));
    }
    if (!get(row, "started_epoch")) {
        time_t start, end;
        const char *basis = str(row, "time_basis", "");
        if ((!strcmp(basis, "robot_local_time") || !strcmp(basis, "native_utc_converted")) &&
            sessions_wall(str(row, "started", ""), false, &start) &&
            sessions_wall(str(row, "ended", ""), false, &end) && end >= start) {
            setnum(row, "started_epoch", start);
            setnum(row, "ended_epoch", end);
        } else if (!strcmp(basis, "native_epoch") && cJSON_IsNumber(get(row, "started")) &&
                   cJSON_IsNumber(get(row, "ended"))) {
            setnum(row, "started_epoch", sessions_number(row, "started", 0));
            setnum(row, "ended_epoch", sessions_number(row, "ended", 0));
            time_t start = (time_t)sessions_number(row, "started", 0),
                   end = (time_t)sessions_number(row, "ended", 0);
            struct tm tm;
            char text[32];
            if (localtime_r(&start, &tm) && strftime(text, sizeof text, "%Y-%m-%d %H:%M", &tm))
                setstr(row, "started", text);
            if (localtime_r(&end, &tm) && strftime(text, sizeof text, "%Y-%m-%d %H:%M", &tm))
                setstr(row, "ended", text);
        }
    }
    if (!get(row, "statistics_at"))
        setnum(row, "statistics_at", sessions_number(row, "ended_epoch", 0));
}

static int sessions_order(const void *a, const void *b) {
    cJSON *x = *(cJSON *const *)a, *y = *(cJSON *const *)b;
    int map = strcmp(str(x, "map_id", ""), str(y, "map_id", ""));
    if (map)
        return map;
    double xs = sessions_number(x, "started_epoch", -1),
           ys = sessions_number(y, "started_epoch", -1);
    if (xs != ys)
        return xs < ys ? -1 : 1;
    return strcmp(str(x, "id", ""), str(y, "id", ""));
}

static void sessions_join(cJSON *row, cJSON *other) {
    bool rf = sessions_finished(row), of = sessions_finished(other);
    if (rf != of)
        setbool(row, "completion_disagreement", true);
    if (cJSON_IsTrue(get(other, "completion_disagreement")))
        setbool(row, "completion_disagreement", true);
    if ((of && !rf) || (of == rf && sessions_number(other, "statistics_at", 0) >
                                        sessions_number(row, "statistics_at", 0))) {
        for (const char **k = (const char *[]){"native_maps", "local_maps", NULL}; *k; k++) {
            cJSON *old = cJSON_DetachItemFromObjectCaseSensitive(row, *k);
            cJSON_AddItemToObject(row, *k, cJSON_Duplicate(get(other, *k), 1));
            sessions_refs(row, *k, old);
            cJSON_Delete(old);
        }
        for (const char **k = (const char *[]){"clean_area_m2", "clean_time_s", "outcome",
                                               "statistics_at", NULL};
             *k; k++) {
            cJSON_DeleteItemFromObjectCaseSensitive(row, *k);
            if (get(other, *k))
                cJSON_AddItemToObject(row, *k, cJSON_Duplicate(get(other, *k), 1));
        }
    }
    if (sessions_number(other, "started_epoch", 0) < sessions_number(row, "started_epoch", 0)) {
        setnum(row, "started_epoch", sessions_number(other, "started_epoch", 0));
        setstr(row, "started", str(other, "started", ""));
    }
    if (sessions_number(other, "ended_epoch", 0) > sessions_number(row, "ended_epoch", 0)) {
        setnum(row, "ended_epoch", sessions_number(other, "ended_epoch", 0));
        setstr(row, "ended", str(other, "ended", ""));
    }
    for (const char **k = (const char *[]){"members", "native_maps", "local_maps", NULL}; *k; k++)
        sessions_refs(row, *k, get(other, *k));
    setnum(row, "native_count", num(row, "native_count", 0) + num(other, "native_count", 0));
    setnum(row, "local_count", num(row, "local_count", 0) + num(other, "local_count", 0));
    if (cJSON_IsTrue(get(other, "map_identity_inferred")))
        setbool(row, "map_identity_inferred", true);
}

/* Display projection only: all original native events and local summaries stay
 * available as evidence. Strict overlap excludes merely touching intervals. */
static void sessions_merge(cJSON *catalog) {
    cJSON *items = get(catalog, "items"), *row;
    cJSON_ArrayForEach(row, items) sessions_prepare(row);
    /* Legacy local summaries lack a map ID. Infer one only if every overlapping
     * native candidate agrees; conflicting/unknown timezones never prove a join. */
    cJSON_ArrayForEach(row, items) {
        if (*str(row, "map_id", "") || strcmp(str(row, "source", ""), "local_report"))
            continue;
        const char *id = NULL;
        bool conflict = false;
        cJSON *candidate;
        cJSON_ArrayForEach(candidate, items) {
            if (!num(candidate, "native_count", 0) || !sessions_overlap(row, candidate))
                continue;
            const char *next = str(candidate, "map_id", "");
            if (!*next) {
                conflict = true;
                break;
            }
            if (id && strcmp(id, next)) {
                conflict = true;
                break;
            }
            id = next;
        }
        if (id && !conflict) {
            setstr(row, "map_id", id);
            setbool(row, "map_identity_inferred", true);
        }
    }
    /* Sort once and fold connected overlaps: avoid repeated linked-array
     * indexing in the web poll path as a year of summaries accumulates. */
    size_t count = (size_t)cJSON_GetArraySize(items);
    cJSON **rows = count ? malloc(count * sizeof *rows) : NULL;
    if (rows) {
        for (size_t i = 0; i < count; i++)
            rows[i] = cJSON_DetachItemFromArray(items, 0);
        if (count > 1)
            qsort(rows, count, sizeof *rows, sessions_order);
        cJSON *group = NULL;
        for (size_t i = 0; i < count; i++) {
            cJSON *next = rows[i];
            const char *map = str(next, "map_id", "");
            if (group && *map && !strcmp(map, str(group, "map_id", "")) &&
                sessions_overlap(group, next)) {
                sessions_join(group, next);
                cJSON_Delete(next);
            } else {
                cJSON_AddItemToArray(items, next);
                group = next;
            }
        }
        free(rows);
    }
    cJSON_ArrayForEach(row, items) {
        bool native = num(row, "native_count", 0) > 0, local = num(row, "local_count", 0) > 0;
        setstr(row, "source",
               native && local ? "combined_report"
               : native        ? "native_report"
                               : "local_report");
        setbool(row, "map_available",
                cJSON_GetArraySize(get(row, "native_maps")) ||
                    cJSON_GetArraySize(get(row, "local_maps")));
    }
}

/* Local snapshots supplement native history; never masquerade as native records. */
static void sessions_local(cJSON *catalog) {
    char file[1024];
    path(file, sizeof file, "cleaning-reports.json");
    cJSON *all = tg_read(file, ZREPORT_LOCAL_BYTES), *report;
    cJSON_ArrayForEach(report, all) {
        if (zr_expired(num(report, "created", 0), time(NULL)))
            continue;
        time_t end = num(report, "finish_at", 0);
        if (end <= 0)
            end = num(report, "created", 0);
        time_t start = num(report, "session_id", 0);
        if (start <= 0)
            start = end;
        if (end <= 0 || start > end)
            continue;
        char a[32], b[32];
        struct tm tm;
        if (!localtime_r(&start, &tm))
            continue;
        strftime(a, sizeof a, "%Y-%m-%d %H:%M", &tm);
        if (!localtime_r(&end, &tm))
            continue;
        strftime(b, sizeof b, "%Y-%m-%d %H:%M", &tm);
        cJSON *row = cJSON_CreateObject(), *key = cJSON_CreateObject();
        setnum(key, "local_session", start);
        char id[65];
        zs_digest(key, id);
        cJSON_Delete(key);
        bool exists = false;
        cJSON *existing;
        cJSON_ArrayForEach(existing, get(catalog, "items")) {
            if (!strcmp(str(existing, "id", ""), id))
                exists = true;
            cJSON *member;
            cJSON_ArrayForEach(member, get(existing, "members")) if (cJSON_IsString(member) &&
                                                                     !strcmp(member->valuestring,
                                                                             id)) exists = true;
        }
        if (exists) {
            cJSON_Delete(row);
            continue;
        }
        setstr(row, "id", id);
        setstr(row, "source", "local_report");
        setstr(row, "started", a);
        setstr(row, "ended", b);
        setstr(row, "time_basis", "robot_local_time");
        setstr(row, "outcome",
               cJSON_IsTrue(get(report, "partial_report")) ? "partial_reported"
                                                           : "local_finish_reported");
        setstr(row, "summary", str(report, "text", ""));
        setnum(row, "started_epoch", start);
        setnum(row, "ended_epoch", end);
        if (*str(report, "map_id", ""))
            setstr(row, "map_id", str(report, "map_id", ""));
        if (*str(report, "local_map_id", ""))
            setstr(row, "local_map_id", str(report, "local_map_id", ""));
        setbool(row, "map_available", false);
        const char *fields[] = {"clean_area_m2", "clean_time_s", NULL};
        for (int i = 0; fields[i]; i++)
            if (cJSON_IsNumber(get(report, fields[i])))
                setnum(row, fields[i], get(report, fields[i])->valuedouble);
        cJSON_AddItemToArray(get(catalog, "items"), row);
    }
    if (cJSON_GetArraySize(get(catalog, "items")))
        setbool(catalog, "available", true);
    cJSON_Delete(all);
    sessions_merge(catalog);
}

static cJSON *sessions_map(cJSON *found) {
    cJSON *decoded = NULL, *ref;
    if (core_records_dir)
        cJSON_ArrayForEach(ref, get(found, "native_maps")) {
            cJSON *event = zs_event(core_records_dir, "spatial", cJSON_GetStringValue(ref));
            decoded = event ? zr_map(get(event, "payload")) : NULL;
            cJSON_Delete(event);
            if (decoded)
                break;
        }
    if (!decoded)
        cJSON_ArrayForEach(ref, get(found, "local_maps")) {
            cJSON *raw = lm_load(cJSON_GetStringValue(ref));
            decoded = lm_decode(raw);
            cJSON_Delete(raw);
            if (decoded)
                break;
        }
    return decoded;
}

static bool sessions_api(int fd, const char *method, const char *url) {
    if (strcmp(method, "GET") || strncmp(url, "/api/sessions", 13))
        return false;
    cJSON *catalog = sessions_catalog();
    if (!catalog) {
        catalog = cJSON_CreateObject();
        cJSON_AddArrayToObject(catalog, "items");
        cJSON_AddBoolToObject(catalog, "available", false);
    } else
        cJSON_AddBoolToObject(catalog, "available", true);
    sessions_times(catalog);
    sessions_local(catalog);
    if (!strcmp(url, "/api/sessions")) {
        json_response(fd, 200, catalog);
        return true;
    }
    const char *suffix = url + 13;
    char id[65] = {0};
    size_t length = strlen(suffix);
    if (suffix[0] != '/' || (length != 65 && length != 69)) {
        cJSON_Delete(catalog);
        error_response(fd, 404, "Cleaning report not found");
        return true;
    }
    memcpy(id, suffix + 1, 64);
    bool map = length == 69 && !strcmp(suffix + 65, "/map");
    if (!zs_hex(id) || (length == 69 && !map)) {
        cJSON_Delete(catalog);
        error_response(fd, 404, "Cleaning report not found");
        return true;
    }
    cJSON *found = NULL, *candidate;
    cJSON_ArrayForEach(candidate,
                       get(catalog, "items")) if (!strcmp(str(candidate, "id", ""), id) ||
                                                  sessions_has(get(candidate, "members"), id)) {
        found = candidate;
        break;
    }
    if (!found) {
        cJSON_Delete(catalog);
        error_response(fd, 404, "Cleaning report not found");
        return true;
    }
    if (!map) {
        cJSON *copy = cJSON_Duplicate(found, 1);
        cJSON_Delete(catalog);
        json_response(fd, 200, copy);
        return true;
    }
    cJSON *decoded = sessions_map(found);
    cJSON_Delete(catalog);
    if (decoded)
        json_response(fd, 200, decoded);
    else
        error_response(fd, 409, "No unambiguous decodable map for this cleaning report");
    return true;
}
