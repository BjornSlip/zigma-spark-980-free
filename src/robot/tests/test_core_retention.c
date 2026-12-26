#define main core_program_main
#include "../src/zigma_core.c"
#undef main
#include <assert.h>

static cJSON *payload(unsigned i, size_t map_bytes) {
    cJSON *p = cJSON_CreateObject();
    cJSON_AddNumberToObject(p, "CStartTime", 1790000000 + i * 60);
    cJSON_AddNumberToObject(p, "CEndTime", 1790000030 + i * 60);
    cJSON_AddStringToObject(p, "map_id", "16");
    cJSON_AddBoolToObject(p, "CleanFinish", true);
    if (map_bytes) {
        char *map = malloc(map_bytes + 1);
        assert(map);
        memset(map, 'A', map_bytes);
        map[map_bytes] = 0;
        cJSON_AddStringToObject(p, "MapData", map);
        free(map);
    }
    return p;
}

static void event_name(char name[100], const char *kind, cJSON *p) {
    char id[65];
    assert(zs_digest(p, id));
    snprintf(name, 100, "%s-%s.json", kind, id);
}

static bool exists(const char *kind, unsigned i, size_t size) {
    cJSON *p = payload(i, size);
    char name[100], file[1200];
    event_name(name, kind, p);
    cJSON_Delete(p);
    snprintf(file, sizeof file, "%s/%s", data_dir, name);
    return access(file, F_OK) == 0;
}

static void received(const char *kind, unsigned i, size_t size, double at) {
    cJSON *p = payload(i, size);
    char name[100];
    event_name(name, kind, p);
    cJSON_Delete(p);
    cJSON *e = zs_load(data_dir, name, 262144);
    assert(e);
    cJSON_ReplaceItemInObjectCaseSensitive(e, "received_at", cJSON_CreateNumber(at));
    assert(durable_write(name, e));
    cJSON_Delete(e);
}

/* Optional integration replay against a disposable copy of a real archive. */
static int replay(const char *folder) {
    char tmp[] = "/tmp/core-replay-live-XXXXXX";
    assert(mkdtemp(tmp));
    data_dir = folder;
    runtime = tmp;
    assert(store_open());
    cJSON *before = zs_catalog(data_dir);
    assert(before && !zs_get(before, "integrity_errors")->valueint);
    unsigned summaries = (unsigned)cJSON_GetArraySize(zs_get(before, "items"));
    cJSON *row, *event = NULL;
    cJSON_ArrayForEach(row, zs_get(before, "items")) {
        const cJSON *id = zs_get(row, "map_event");
        if (cJSON_IsString(id)) {
            event = zs_event(data_dir, "spatial", id->valuestring);
            if (event)
                break;
        }
    }
    assert(event);
    cJSON *p = cJSON_Duplicate(zs_get(event, "payload"), 1);
    cJSON_Delete(event);
    double now = (double)time(NULL);
    zs_replace(p, "CStartTime", cJSON_CreateNumber(now - 60));
    zs_replace(p, "CEndTime", cJSON_CreateNumber(now));
    zs_replace(p, "CUploadRecord", cJSON_CreateBool(true));
    char *raw = cJSON_PrintUnformatted(p), session_id[65];
    assert(raw && zs_interval(p, session_id));
    handle(0, raw, strlen(raw), true);
    free(raw);
    cJSON_Delete(p);
    assert(!io_failed && !store_rejected);
    cJSON *after = zs_catalog(data_dir);
    assert(after && !zs_get(after, "integrity_errors")->valueint);
    assert((unsigned)cJSON_GetArraySize(zs_get(after, "items")) == summaries + 1);
    bool found = false;
    cJSON_ArrayForEach(row, zs_get(after, "items")) {
        if (!strcmp(zs_get(row, "id")->valuestring, session_id)) {
            found = true;
            assert(cJSON_IsTrue(zs_get(row, "map_available")));
        }
    }
    assert(found && store_bytes <= ZREPORT_STORE_BYTES);
    printf("real archive replay PASS: %u summaries preserved; new summary + map saved; "
           "%llu oldest maps removed; %llu bytes; no receiver failure\n",
           summaries, store_removed_maps, store_bytes);
    cJSON_Delete(before);
    cJSON_Delete(after);
    close(data_lock);
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 3 && !strcmp(argv[1], "--replay"))
        return replay(argv[2]);
    assert(argc == 1);
    char dir[] = "/tmp/core-retention-XXXXXX";
    assert(mkdtemp(dir));
    data_dir = runtime = dir;
    assert(store_open());
    time_t now = time(NULL);
    /* Reproduce Ciccio: small summary fits but its map needs eviction. */
    for (unsigned i = 0; i < 60; i++) {
        cJSON *p = payload(i, 0);
        archive_record("record", p);
        cJSON_Delete(p);
        p = payload(i, 50000);
        archive_record("spatial", p);
        cJSON_Delete(p);
        assert(!io_failed && !strcmp(store_state, "ready"));
        assert(store_bytes <= ZREPORT_STORE_BYTES);
        /* Explicit timestamps make ordering independent of directory order. */
        received("spatial", i, 50000, (double)now - 1000 + i);
    }
    assert(store_removed_maps > 0 && !store_rejected);
    assert(!exists("spatial", 0, 50000) && exists("spatial", 59, 50000));
    for (unsigned i = 0; i < 60; i++)
        assert(exists("record", i, 0));

    /* A year of daily summaries must not hit the old 128-file ceiling. */
    for (unsigned i = 60; i < 400; i++) {
        cJSON *p = payload(i, 0);
        archive_record("record", p);
        cJSON_Delete(p);
    }
    cJSON *cat = zs_catalog(data_dir);
    assert(cJSON_GetArraySize(zs_get(cat, "items")) == 400);
    assert(zs_get(cat, "integrity_errors")->valueint == 0);
    cJSON_Delete(cat);
    assert(!io_failed && !store_rejected);
    unsigned files = store_files;
    cJSON *p = payload(399, 0);
    archive_record("record", p);
    cJSON_Delete(p);
    assert(store_files == files); /* Replay is idempotent. */

    /* Expiration uses receipt epochs, even if file mtime is recent. */
    received("record", 0, 0, (double)now - ZREPORT_YEAR_SECONDS);
    received("spatial", 59, 50000, (double)now - ZREPORT_YEAR_SECONDS);
    received("record", 1, 0, (double)now - ZREPORT_YEAR_SECONDS + 1);
    received("record", 2, 0, (double)now + 100000);
    received("record", 3, 0, 0);
    store_maintenance(now);
    assert(!exists("record", 0, 0) && !exists("spatial", 59, 50000));
    assert(exists("record", 1, 0) && exists("record", 2, 0) && exists("record", 3, 0));
    assert(store_expired == 2);
    assert(!zr_expired(1790000000, 0));
    assert(!zr_expired(0, now));

    /* Oversized/failed archival remains visible and does not kill telemetry. */
    unsigned long long removed = store_removed_maps;
    p = payload(1000, 270000);
    archive_record("spatial", p);
    cJSON_Delete(p);
    assert(store_rejected == 1 && !strcmp(store_state, "event_too_large"));
    assert(store_removed_maps == removed && !io_failed);
    cJSON *saved = zs_load(data_dir, "storage-status.json", 4096);
    assert(zs_get(saved, "rejected")->valueint == 1);
    cJSON_Delete(saved);
    const char *status = "{\"WorkStatus\":\"Standby\",\"BatteryLevel\":90} ";
    handle(2, status, strlen(status), false);
    assert(reported_status && !io_failed);

    /* A symlink cannot be followed/deleted by retention; refusal is nonfatal. */
    char bad[1200];
    snprintf(bad, sizeof bad, "%s/spatial-%064d.json", dir, 0);
    assert(!symlink("/dev/null", bad));
    store_maintenance(now);
    assert(!strcmp(store_state, "io_error") && !io_failed);
    struct stat st;
    assert(!lstat(bad, &st) && S_ISLNK(st.st_mode));
    assert(!unlink(bad));

    /* A rebuildable catalog write failure must not stop live reception either. */
    char projection_tmp[1200];
    snprintf(projection_tmp, sizeof projection_tmp, "%s/sessions.json.new", dir);
    assert(!mkdir(projection_tmp, 0700));
    session_projection();
    assert(!io_failed && !strcmp(store_state, "io_error"));
    assert(!rmdir(projection_tmp));

    /* Rejection counters survive restart. */
    close(data_lock);
    store_rejected = store_removed_maps = store_expired = 0;
    assert(store_open());
    assert(store_rejected == 1 && store_removed_maps > 0 && store_expired >= 2);
    close(data_lock);
    cJSON_Delete(reported_status);
    DIR *d = opendir(dir);
    assert(d);
    struct dirent *entry;
    while ((entry = readdir(d))) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."))
            continue;
        assert(!unlinkat(dirfd(d), entry->d_name, 0));
    }
    closedir(d);
    assert(!rmdir(dir));

    /* If only recent summaries remain, reject a new event without deleting any
     * summaries, and keep the status receiver alive. Large valid envelopes make
     * this exercise the byte boundary without thousands of tiny writes. */
    char full[] = "/tmp/core-summary-full-XXXXXX";
    assert(mkdtemp(full));
    data_dir = runtime = full;
    reported_status = NULL;
    assert(store_open());
    for (unsigned i = 0; i < 9; i++) {
        p = payload(i, 0);
        char *padding = malloc(250001);
        assert(padding);
        memset(padding, 'x', 250000);
        padding[250000] = 0;
        cJSON_AddStringToObject(p, "padding", padding);
        free(padding);
        archive_record("record", p);
        cJSON_Delete(p);
    }
    assert(store_files == 8 && !strcmp(store_state, "full") && !io_failed);
    assert(store_bytes <= ZREPORT_STORE_BYTES);
    handle(2, status, strlen(status), false);
    assert(reported_status && !io_failed);
    cJSON_Delete(reported_status);
    close(data_lock);
    d = opendir(full);
    assert(d);
    while ((entry = readdir(d))) {
        if (strcmp(entry->d_name, ".") && strcmp(entry->d_name, ".."))
            assert(!unlinkat(dirfd(d), entry->d_name, 0));
    }
    closedir(d);
    assert(!rmdir(full));
    puts("core retention PASS: map eviction, summary preservation, 400 sessions, expiry, "
         "idempotency, nonfatal rejection, full summaries, symlinks, persistent diagnostics");
    return 0;
}
