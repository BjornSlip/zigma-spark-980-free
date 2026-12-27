#define main agent_program_main
#include "../src/zigma_agent.c"
#undef main
#include <assert.h>

static void emit(const char *file, cJSON *o) {
    char *raw = cJSON_PrintUnformatted(o);
    assert(raw && atomic_write(file, raw));
    free(raw);
}

static cJSON *row(unsigned id, const char *map, int start, int end, bool local) {
    cJSON *r = cJSON_CreateObject();
    char key[65];
    snprintf(key, sizeof key, "%064x", id);
    setstr(r, "id", key);
    setstr(r, "map_id", map);
    setstr(r, "source", local ? "local_report" : "native_report");
    setstr(r, "started", "2026-12-27 10:00");
    setstr(r, "ended", "2026-12-27 10:30");
    setstr(r, "time_basis", "robot_local_time");
    setnum(r, "started_epoch", start);
    setnum(r, "ended_epoch", end);
    setstr(r, "outcome", "finished_reported");
    setnum(r, "clean_area_m2", id);
    setnum(r, "clean_time_s", 120);
    return r;
}

static cJSON *catalog(void) {
    cJSON *c = cJSON_CreateObject();
    cJSON_AddArrayToObject(c, "items");
    return c;
}

static void add(cJSON *c, cJSON *r) {
    cJSON_AddItemToArray(get(c, "items"), r);
}

int main(int argc, char **argv) {
    char dir[] = "/tmp/history-maps-XXXXXX";
    assert(mkdtemp(dir));
    snprintf(data_dir, sizeof data_dir, "%s", dir);
    state = cJSON_CreateObject();
    tg_config = cJSON_CreateObject();
    cJSON_AddArrayToObject(state, "events");
    time_t now = time(NULL);
    char mapfile[1024];
    path(mapfile, sizeof mapfile, "map-input.json");
    map_file = mapfile;
    cJSON *map = cJSON_Parse("{\"width\":4,\"height\":2,\"map_id\":\"16\",\"cells\":[0,0,1,1,2,2,3,"
                             "3],\"path\":[{\"x\":1.25,\"y\":0.75}],\"map_origin\":[0,0]}");
    setnum(map, "path_changed_at", now - 5);
    emit(mapfile, map);
    cJSON *job = cJSON_CreateObject();
    setnum(job, "session_id", now - 100);
    setnum(job, "created", now);
    setstr(job, "text", "Cleaning finished");
    setnum(job, "finish_at", now);
    setnum(job, "clean_area_m2", 12);
    setnum(job, "clean_time_s", 100);
    /* JSON capture is independent of Telegram being enabled or requesting PNGs. */
    setbool(tg_config, "map", false);
    assert(tg_report_store(job));
    char meta[1024];
    path(meta, sizeof meta, "telegram-report.json");
    cJSON *report = tg_read(meta, 4096);
    assert(zs_hex(str(report, "local_map_id", "")));
    cJSON *raw = lm_load(str(report, "local_map_id", "")), *decoded = lm_decode(raw);
    assert(decoded && cJSON_Compare(get(decoded, "cells"), get(map, "cells"), 1));
    assert(cJSON_Compare(get(decoded, "path"), get(map, "path"), 1));
    cJSON_Delete(decoded);
    cJSON *c = catalog();
    sessions_local(c);
    cJSON *r = cJSON_GetArrayItem(get(c, "items"), 0);
    assert(cJSON_IsTrue(get(r, "map_available")) && !strcmp(str(r, "source", ""), "local_report"));
    decoded = sessions_map(r);
    assert(decoded && !strcmp(str(decoded, "source", ""), "local_report_snapshot"));
    cJSON_Delete(decoded);
    cJSON_Delete(c);
    /* Native candidates are tried first, with an actually decodable local fallback. */
    c = catalog();
    r = row(1, "16", now - 90, now, false);
    cJSON *refs = cJSON_AddArrayToObject(r, "map_events");
    char native_dir[1024];
    path(native_dir, sizeof native_dir, "native");
    assert(!mkdir(native_dir, 0700));
    core_records_dir = native_dir;
    cJSON *p = cJSON_Parse("{\"MapWidth\":2,\"MapHigh\":2,\"MapOrigin\":[0,0],\"MapData\":\"AA==\","
                           "\"map_id\":\"16\"}");
    char id[65];
    assert(zs_digest(p, id));
    cJSON_AddItemToArray(refs, cJSON_CreateString(id));
    cJSON *event = cJSON_CreateObject();
    setstr(event, "event_id", id);
    setstr(event, "kind", "spatial");
    cJSON_AddItemToObject(event, "payload", p);
    char native_file[1200];
    snprintf(native_file, sizeof native_file, "%s/spatial-%s.json", native_dir, id);
    emit(native_file, event);
    add(c, r);
    sessions_local(c);
    assert(cJSON_GetArraySize(get(c, "items")) == 1);
    r = cJSON_GetArrayItem(get(c, "items"), 0);
    assert(!strcmp(str(r, "source", ""), "combined_report"));
    decoded = sessions_map(r);
    assert(decoded && !strcmp(str(decoded, "source", ""), "local_cleaning_record"));
    cJSON_Delete(decoded);
    assert(atomic_write(native_file, "broken"));
    decoded = sessions_map(r);
    assert(decoded && !strcmp(str(decoded, "source", ""), "local_report_snapshot"));
    cJSON_Delete(decoded);
    cJSON_Delete(c);
    cJSON_Delete(event);
    core_records_dir = NULL;

    c = catalog();
    add(c, row(1, "a", 100, 200, false));
    add(c, row(2, "a", 150, 250, true));
    add(c, row(3, "a", 240, 300, false));
    add(c, row(4, "a", 300, 400, true));
    add(c, row(5, "b", 160, 180, true));
    sessions_merge(c);
    assert(cJSON_GetArraySize(get(c, "items")) == 3);
    r = cJSON_GetArrayItem(get(c, "items"), 0);
    assert(num(r, "native_count", 0) == 2 && num(r, "local_count", 0) == 1);
    assert(num(r, "clean_area_m2", 0) ==
           3); /* Select a report; never add accumulated statistics. */
    cJSON_Delete(c);
    c = catalog();
    add(c, row(1, "a", 100, 200, false));
    add(c, row(2, "b", 100, 200, false));
    r = row(3, "", 110, 180, true);
    add(c, r);
    sessions_merge(c);
    assert(cJSON_GetArraySize(get(c, "items")) == 3); /* Ambiguous legacy map stays separate. */
    cJSON_Delete(c);
    /* A stale route cannot be assigned to the next cleaning. */
    setnum(job, "session_id", now + 1);
    assert(!lm_capture(job));
    /* Expiration removes a map, not the summary. */
    setnum(raw, "captured_at", (double)now - ZREPORT_YEAR_SECONDS - 1);
    char localfile[1200];
    assert(lm_path(localfile, str(report, "local_map_id", "")));
    emit(localfile, raw);
    assert(lm_prune(0, NULL));
    assert(access(localfile, F_OK) != 0);
    assert(access(meta, F_OK) == 0);

    /* Capacity rotates maps without deleting their metadata. */
    setnum(raw, "captured_at", now);
    char *padding = malloc(200001);
    assert(padding);
    memset(padding, 'x', 200000);
    padding[200000] = 0;
    setstr(raw, "padding", padding);
    free(padding);
    char oldest[1200];
    for (unsigned i = 0; i < 5; i++) {
        char key[65], file[1200];
        snprintf(key, sizeof key, "%064x", 100 + i);
        assert(lm_path(file, key));
        setnum(raw, "captured_at", now - 300 + i * 60);
        emit(file, raw);
        if (!i)
            snprintf(oldest, sizeof oldest, "%s", file);
    }
    assert(lm_prune(100000, NULL));
    assert(access(oldest, F_OK) != 0);
    assert(access(meta, F_OK) == 0);
    c = catalog();
    r = row(1, "a", 100, 200, false);
    cJSON_DeleteItemFromObjectCaseSensitive(r, "started_epoch");
    cJSON_DeleteItemFromObjectCaseSensitive(r, "ended_epoch");
    setstr(r, "time_basis", "native_local_time_timezone_unknown");
    add(c, r);
    add(c, row(2, "a", 110, 180, true));
    sessions_merge(c);
    assert(cJSON_GetArraySize(get(c, "items")) == 2);
    cJSON_Delete(c);

    if (argc >= 4) {
        /* Operates only on disposable private fixture directories supplied by caller. */
        snprintf(data_dir, sizeof data_dir, "%s", argv[1]);
        core_records_dir = argv[2];
        if (argc == 5) {
            /* Preview-only capture simulation from a later inspected raster.
             * Never claim this snapshot was saved at the historical finish. */
            cJSON *native = tg_read(argv[4], LM_FILE_MAX), *snapshot = zr_map(native);
            assert(snapshot);
            setnum(snapshot, "path_changed_at", num(native, "received_at", 0));
            char input[1200];
            snprintf(input, sizeof input, "%s/preview-map-input.json", argv[3]);
            emit(input, snapshot);
            cJSON_Delete(native);
            cJSON_Delete(snapshot);
            map_file = input;
            char history[1200];
            snprintf(history, sizeof history, "%s/cleaning-reports.json", data_dir);
            cJSON *all = tg_read(history, ZREPORT_LOCAL_BYTES);
            cJSON *last = cJSON_GetArrayItem(all, cJSON_GetArraySize(all) - 1);
            assert(last && lm_capture(last) && report_archive(last));
            cJSON_Delete(all);
        }
        c = sessions_catalog();
        assert(c);
        sessions_times(c);
        sessions_local(c);
        char out[1200];
        snprintf(out, sizeof out, "%s/catalog.json", argv[3]);
        emit(out, c);
        unsigned maps = 0;
        cJSON *item;
        cJSON_ArrayForEach(item, get(c, "items")) {
            decoded = sessions_map(item);
            if (decoded) {
                snprintf(out, sizeof out, "%s/%s.json", argv[3], str(item, "id", ""));
                emit(out, decoded);
                cJSON_Delete(decoded);
                maps++;
            }
        }
        printf("private history replay: %d rows, %u available maps\n",
               cJSON_GetArraySize(get(c, "items")), maps);
        cJSON_Delete(c);
    }
    cJSON_Delete(raw);
    cJSON_Delete(report);
    cJSON_Delete(map);
    cJSON_Delete(job);
    cJSON_Delete(state);
    cJSON_Delete(tg_config);
    puts("history maps PASS: independent JSON capture, exact grid/path, provenance, overlaps, "
         "bridge, touching/different-map separation, native preference, corrupt-native fallback, "
         "stale route, expiry");
    return 0;
}
