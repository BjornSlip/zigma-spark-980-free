#define main agent_program_main
#include "../src/zigma_agent.c"
#undef main
#include <assert.h>

static cJSON *job(const char *label, const char *hour, int day, const char *action) {
    cJSON *j = cJSON_CreateObject();
    setnum(j, "id", 2);
    setstr(j, "label", label);
    setstr(j, "time", hour);
    setstr(j, "action", action);
    setbool(j, "enabled", true);
    cJSON *days = cJSON_AddArrayToObject(j, "days");
    cJSON_AddItemToArray(days, cJSON_CreateNumber(day));
    return j;
}

static cJSON *edited(cJSON *old, const char *label, const char *hour, int day,
                     const char *action) {
    cJSON *jobs = cJSON_CreateArray(), *prior = cJSON_CreateArray();
    cJSON *j = job(label, hour, day, action);
    if (!strcmp(action, "restore_master")) {
        setstr(j, "master_uid", str(old, "master_uid", ""));
        setstr(j, "master_revision", str(old, "master_revision", ""));
    }
    cJSON_AddItemToArray(jobs, j);
    cJSON_AddItemToArray(prior, cJSON_Duplicate(old, 1));
    carry_schedule_history(jobs, prior);
    cJSON_Delete(prior);
    return jobs;
}

int main(void) {
    char folder[] = "/tmp/schedule-feedback-XXXXXX";
    assert(mkdtemp(folder));
    snprintf(data_dir, sizeof data_dir, "%s", folder);
    state = cJSON_CreateObject();
    cJSON_AddArrayToObject(state, "events");
    cJSON *jobs = cJSON_AddArrayToObject(state, "schedules");
    time_t now = time(NULL);
    struct tm local;
    localtime_r(&now, &local);
    char date[16], hour[6];
    strftime(date, sizeof date, "%Y-%m-%d", &local);
    strftime(hour, sizeof hour, "%H:%M", &local);
    cJSON *old = job("Restore", hour, local.tm_wday, "restore_master");
    setstr(old, "master_uid", "copy-1");
    setstr(old, "master_revision", "revision-1");
    setstr(old, "last_started_date", date);
    setstr(old, "last_result", "skipped_master_unavailable");
    setnum(old, "last_run_at", now - 60);
    cJSON_AddItemToArray(jobs, old);

    int pair[2];
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
    scheduled_run(pair[0], 2);
    close(pair[0]);
    close(pair[1]);
    assert(!strcmp(str(old, "last_result", ""), "skipped_master_unavailable"));
    assert(!strcmp(str(old, "last_rejected_reason", ""), "already_processed_today"));
    assert(num(old, "last_rejected_at", 0) > 0);
    assert(cJSON_GetArraySize(get(state, "events")) == 1);
    char log_path[1024];
    path(log_path, sizeof log_path, "scheduler.log");
    char *log = read_file(log_path, 65536);
    assert(log && strstr(log, "schedule=2 http=409 reason=already_processed_today"));
    free(log);

    cJSON *changed = edited(old, "New label", hour, local.tm_wday, "restore_master");
    assert(!strcmp(str(cJSON_GetArrayItem(changed, 0), "last_started_date", ""), date));
    assert(!strcmp(str(cJSON_GetArrayItem(changed, 0), "last_rejected_reason", ""),
                   "already_processed_today"));
    cJSON_Delete(changed);
    changed = edited(old, "Restore", "23:59", local.tm_wday, "restore_master");
    assert(!get(cJSON_GetArrayItem(changed, 0), "last_started_date"));
    assert(!get(cJSON_GetArrayItem(changed, 0), "last_result"));
    cJSON_Delete(changed);
    changed = edited(old, "Restore", hour, (local.tm_wday + 1) % 7, "restore_master");
    assert(!get(cJSON_GetArrayItem(changed, 0), "last_started_date"));
    cJSON_Delete(changed);
    changed = edited(old, "Restore", hour, local.tm_wday, "dock");
    assert(!get(cJSON_GetArrayItem(changed, 0), "last_started_date"));
    cJSON_Delete(changed);
    changed = edited(old, "Restore", hour, local.tm_wday, "restore_master");
    setstr(cJSON_GetArrayItem(changed, 0), "master_revision", "revision-2");
    assert(!same_schedule_execution(cJSON_GetArrayItem(changed, 0), old));
    cJSON_Delete(changed);

    /* A full diagnostic file rotates rather than growing without a limit. */
    FILE *f = fopen(log_path, "wb");
    assert(f);
    for (int i = 0; i < 65500; i++)
        fputc('x', f);
    assert(!fclose(f));
    schedule_log(2, 0, "agent_unreachable");
    char rotated[1030];
    snprintf(rotated, sizeof rotated, "%s.1", log_path);
    assert(access(rotated, F_OK) == 0);
    log = read_file(log_path, 65536);
    assert(log && strstr(log, "reason=agent_unreachable"));
    free(log);
    assert(cron_client(2) == 1);
    log = read_file(log_path, 65536);
    assert(log && strstr(log, "reason=access_token_unavailable"));
    free(log);

    cJSON_Delete(state);
    char file[1024];
    for (const char **name = (const char *[]) {"scheduler.log", "scheduler.log.1",
                                                "scheduler.log.lock", "state.json", NULL};
         *name; name++) {
        path(file, sizeof file, *name);
        unlink(file);
    }
    assert(!rmdir(folder));
    puts("Schedule edit guard, rejection visibility and bounded local log PASS");
    return 0;
}
