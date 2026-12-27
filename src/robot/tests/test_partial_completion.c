#define main agent_program_main
#include "../src/zigma_agent.c"
#undef main
#include <assert.h>

static void seed(cJSON *r) {
    char file[1024];
    path(file, sizeof file, "cleaning-reports.json");
    unlink(file);
    path(file, sizeof file, "telegram-report.json");
    char *raw = cJSON_PrintUnformatted(r);
    assert(raw && atomic_write(file, raw) && report_archive(r));
    free(raw);
    tg_session = 0;
    tg_session_reported = true;
    tg_last_finish = 0;
    tg_since = num(r, "session_id", 0);
    tg_initialized = true;
}

static cJSON *latest(void) {
    char file[1024];
    path(file, sizeof file, "telegram-report.json");
    return tg_read(file, 4096);
}

static void upgraded(cJSON *r, time_t finish) {
    cJSON *stored = latest();
    assert(!cJSON_IsTrue(get(stored, "partial_report")));
    assert(num(stored, "session_id", 0) == num(r, "session_id", 0));
    assert(num(stored, "created", 0) == num(r, "created", 0));
    assert(num(stored, "finish_at", 0) == finish);
    assert(num(stored, "slot", 0) == num(r, "slot", 0));
    assert(cJSON_Compare(get(stored, "image"), get(r, "image"), 1));
    cJSON_Delete(stored);
    char file[1024];
    path(file, sizeof file, "cleaning-reports.json");
    cJSON *history = tg_read(file, ZREPORT_LOCAL_BYTES);
    assert(cJSON_GetArraySize(history) == 1);
    assert(!cJSON_IsTrue(get(cJSON_GetArrayItem(history, 0), "partial_report")));
    cJSON_Delete(history);
    cJSON *cat = cJSON_CreateObject();
    cJSON_AddArrayToObject(cat, "items");
    sessions_local(cat);
    assert(cJSON_GetArraySize(get(cat, "items")) == 1);
    assert(!strcmp(str(cJSON_GetArrayItem(get(cat, "items"), 0), "outcome", ""),
                   "local_finish_reported"));
    cJSON_Delete(cat);
}

int main(int argc, char **argv) {
    char folder[] = "/tmp/partial-completion-XXXXXX";
    assert(mkdtemp(folder));
    snprintf(data_dir, sizeof data_dir, "%s", folder);
    mode = "demo";
    state = cJSON_CreateObject();
    setstr(state, "language", "en");
    cJSON_AddArrayToObject(state, "events");
    tg_config = cJSON_CreateObject();
    setbool(tg_config, "finished", true);
    tg_queue = cJSON_CreateArray();
    time_t now = time(NULL), finish = now - 20;
    cJSON *r = cJSON_CreateObject(), *s = cJSON_CreateObject();
    setnum(r, "session_id", finish - 600);
    setnum(r, "created", finish - 10);
    setnum(r, "clean_area_m2", 12);
    setnum(r, "clean_time_s", 600);
    setnum(r, "slot", 1);
    setbool(r, "image", true);
    setbool(r, "partial_report", true);
    setnum(s, "clean_area_m2", 12);
    setnum(s, "clean_time_s", 600);
    setnum(s, "battery_level", 80);
    setnum(s, "clean_finished_at", finish);
    setnum(s, "observed_at", now);
    setstr(s, "working_status", "PileCharging");
    seed(r);
    char image_path[1024];
    path(image_path, sizeof image_path, "telegram-report-1.png");
    assert(atomic_write(image_path, "unchanged image bytes"));
    assert(!tg_finish_already_reported(s, finish));
    tg_observe(s, now);
    upgraded(r, finish);
    char *image = read_file(image_path, 100);
    assert(image && !strcmp(image, "unchanged image bytes"));
    free(image);
    assert(tg_last_finish == finish);
    assert(tg_finish_already_reported(s, finish));
    tg_observe(s, now + 1);
    upgraded(r, finish);
    /* Restore after restart cannot announce/append the same finish again. */
    tg_last_finish = 0;
    tg_session_restore();
    assert(tg_last_finish == finish);

    seed(r);
    tg_session = finish - 5; /* A newly observed cleaning has precedence. */
    assert(tg_upgrade_partial(s, finish) == 0);
    tg_session = 0;
    assert(tg_upgrade_partial(s, finish + 3600) == 0);
    setnum(s, "clean_area_m2", 11); /* Regressing/incompatible statistics. */
    assert(tg_upgrade_partial(s, finish) == 0);
    setnum(s, "clean_area_m2", 12);
    cJSON_DeleteItemFromObjectCaseSensitive(s, "clean_time_s");
    assert(tg_upgrade_partial(s, finish) == 0);
    setnum(s, "clean_time_s", 600);

    /* Failed persistence leaves completion pending; the next observation retries. */
    char tmp[1024];
    snprintf(tmp, sizeof tmp, "%s/cleaning-reports.json.tmp.%ld", data_dir, (long)getpid());
    assert(!mkdir(tmp, 0700));
    tg_observe(s, now);
    assert(tg_last_finish == 0);
    assert(!rmdir(tmp));
    tg_observe(s, now + 1);
    upgraded(r, finish);

    /* Completion notification is queued once, without starting a transport. */
    seed(r);
    setbool(tg_config, "enabled", true);
    assert(tg_upgrade_partial(s, finish) == 1);
    assert(cJSON_GetArraySize(tg_queue) == 1);
    assert(strstr(str(cJSON_GetArrayItem(tg_queue, 0), "text", ""), "Cleaning finished"));
    assert(tg_upgrade_partial(s, finish) == 0);
    assert(cJSON_GetArraySize(tg_queue) == 1 && tg_pid == 0);
    setbool(tg_config, "enabled", false);

    if (argc == 2) {
        /* Private, external replay fixtures; never check robot history into Git. */
        cJSON *cases = tg_read(argv[1], 1024 * 1024), *test;
        assert(cJSON_IsArray(cases));
        cJSON_ArrayForEach(test, cases) {
            cJSON *partial = get(test, "partial"), *status = get(test, "status");
            time_t at = num(test, "finish", 0);
            seed(partial);
            bool expect = cJSON_IsTrue(get(test, "upgrade"));
            if (expect) {
                /* Reconstruct arrival of an observer finish signal using the
                 * saved native end timestamp; its actual historical arrival is
                 * unavailable in rotated logs. This sends nothing to robots. */
                setnum(status, "observed_at", time(NULL));
                setnum(status, "clean_finished_at", at);
                setstr(status, "working_status", "PileCharging");
                tg_observe(status, time(NULL));
                assert(tg_last_finish == at);
                upgraded(partial, at);
            } else {
                assert(tg_upgrade_partial(status, at) == 0);
                cJSON *saved = latest();
                assert(cJSON_Compare(saved, partial, 1));
                cJSON_Delete(saved);
            }
            printf("replay PASS: %s (%s)\n", str(test, "name", ""),
                   expect ? "same summary upgraded" : "kept separate");
        }
        cJSON_Delete(cases);
    }
    cJSON_Delete(r);
    cJSON_Delete(s);
    cJSON_Delete(state);
    cJSON_Delete(tg_config);
    cJSON_Delete(tg_queue);
    free(tg_session_saved);
    DIR *d = opendir(folder);
    assert(d);
    struct dirent *entry;
    while ((entry = readdir(d)))
        if (strcmp(entry->d_name, ".") && strcmp(entry->d_name, ".."))
            assert(!unlinkat(dirfd(d), entry->d_name, 0));
    closedir(d);
    assert(!rmdir(folder));
    puts("partial completion PASS: archive replacement, image preservation, repeat/restart, "
         "separate runs, persistence retry, single queued notification");
    return 0;
}
