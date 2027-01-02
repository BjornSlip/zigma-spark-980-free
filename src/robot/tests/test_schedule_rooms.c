#define main agent_program_main
#include "../src/zigma_agent.c"
#undef main
#include <assert.h>

static cJSON *job(void) {
    return strict_json("{\"label\":\"All rooms\",\"time\":\"09:30\",\"days\":[1,2,3,4,5],"
                       "\"enabled\":true,\"action\":\"clean_rooms\",\"room_map_id\":\"16\","
                       "\"room_overrides\":[{\"room_id\":2,\"times\":2,\"fan_power\":3}]}");
}

static cJSON *document(void) {
    return strict_json("{\"available\":true,\"editable\":true,\"power_available\":true,"
                       "\"map_context\":{\"map_id\":\"16\",\"room_signature\":\"fresh\"},"
                       "\"rooms\":[{\"room_id\":0,\"label\":\"Kitchen\"},{\"room_id\":2},"
                       "{\"room_id\":9}]}");
}

int main(void) {
    char folder[] = "/tmp/schedule-rooms.XXXXXX";
    assert(mkdtemp(folder));
    snprintf(data_dir, sizeof data_dir, "%s", folder);
    state = cJSON_CreateObject();
    cJSON_AddArrayToObject(state, "schedules");
    cJSON_AddArrayToObject(state, "events");
    char error[256];
    cJSON *j = job(), *d = document(), *plan = schedule_rooms_plan(j, d);
    assert(plan && cJSON_GetArraySize(get(plan, "rooms")) == 3);
    cJSON *rows = get(plan, "rooms"), *r = cJSON_GetArrayItem(rows, 1);
    assert(num(r, "room_id", -1) == 2 && num(r, "times", 0) == 2 && num(r, "fan_power", 0) == 3);
    assert(num(cJSON_GetArrayItem(rows, 2), "times", 0) == 1);
    assert(!get(cJSON_GetArrayItem(rows, 0), "fan_power"));
    assert(cJSON_Compare(get(plan, "map_context"), get(d, "map_context"), 1));
    cJSON_Delete(plan);
    cJSON *ordered = cJSON_Duplicate(j, 1);
    cJSON_AddItemToObject(ordered, "room_order", strict_json("[2,0]"));
    plan = schedule_rooms_plan(ordered, d);
    assert(plan);
    rows = get(plan, "rooms");
    assert(num(cJSON_GetArrayItem(rows, 0), "room_id", -1) == 2);
    assert(num(cJSON_GetArrayItem(rows, 0), "times", 0) == 2);
    assert(num(cJSON_GetArrayItem(rows, 0), "fan_power", 0) == 3);
    assert(num(cJSON_GetArrayItem(rows, 1), "room_id", -1) == 0);
    assert(num(cJSON_GetArrayItem(rows, 2), "room_id", -1) == 9); /* New IDs appended. */
    cJSON_Delete(plan);
    setnum(cJSON_GetArrayItem(get(ordered, "room_overrides"), 0), "times", 0);
    plan = schedule_rooms_plan(ordered, d);
    assert(plan && cJSON_GetArraySize(get(plan, "rooms")) == 2);
    assert(num(cJSON_GetArrayItem(get(plan, "rooms"), 0), "room_id", -1) == 0);
    cJSON_Delete(plan);
    cJSON_DeleteItemFromObjectCaseSensitive(ordered, "room_order");
    cJSON_AddItemToObject(ordered, "room_order", strict_json("[9,0]"));
    cJSON *missing = cJSON_Duplicate(d, 1);
    cJSON_DeleteItemFromArray(get(missing, "rooms"), 2);
    assert(!schedule_rooms_plan(ordered, missing)); /* Even a default-policy ordered ID matters. */
    cJSON_Delete(missing);
    for (const char **bad =
             (const char *[]){"[2,2]", "[-1]", "[256]", "[1.5]", "[null]", "[\"2\"]", "{}", "null",
                              "true", "[0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16]", NULL};
         *bad; bad++) {
        cJSON_DeleteItemFromObjectCaseSensitive(ordered, "room_order");
        cJSON_AddItemToObject(ordered, "room_order", strict_json(*bad));
        assert(!schedule_rooms_valid(ordered));
        assert(!schedule_rooms_plan(ordered, d));
    }
    cJSON_Delete(ordered);
    cJSON *boundary_job = job(), *boundary_doc = document();
    cJSON_DeleteItemFromObjectCaseSensitive(boundary_doc, "rooms");
    cJSON *boundary_rooms = cJSON_AddArrayToObject(boundary_doc, "rooms");
    cJSON *boundary_order = cJSON_AddArrayToObject(boundary_job, "room_order");
    for (int room_id = 0; room_id < 16; room_id++) {
        cJSON *room = cJSON_CreateObject();
        setnum(room, "room_id", room_id);
        cJSON_AddItemToArray(boundary_rooms, room);
        cJSON_AddItemToArray(boundary_order, cJSON_CreateNumber(15 - room_id));
    }
    plan = schedule_rooms_plan(boundary_job, boundary_doc);
    assert(plan && cJSON_GetArraySize(get(plan, "rooms")) == 16);
    assert(num(cJSON_GetArrayItem(get(plan, "rooms"), 0), "room_id", -1) == 15);
    assert(num(cJSON_GetArrayItem(get(plan, "rooms"), 15), "room_id", -1) == 0);
    cJSON_Delete(plan);
    cJSON_Delete(boundary_doc);
    cJSON_Delete(boundary_job);
    cJSON *excluded = cJSON_Duplicate(j, 1), *unsupported = cJSON_Duplicate(d, 1);
    setnum(cJSON_GetArrayItem(get(excluded, "room_overrides"), 0), "times", 0);
    setbool(unsupported, "power_available", false);
    assert(schedule_rooms_valid(excluded));
    plan = schedule_rooms_plan(excluded, unsupported);
    assert(plan && cJSON_GetArraySize(get(plan, "rooms")) == 2);
    cJSON *selected;
    cJSON_ArrayForEach(selected, get(plan, "rooms")) {
        assert(num(selected, "room_id", -1) != 2);
        assert(num(selected, "times", 0) >= 1 && !get(selected, "fan_power"));
    }
    cJSON_Delete(plan);
    cJSON *normalized = schedule_rooms_overrides(excluded);
    assert(num(cJSON_GetArrayItem(normalized, 0), "times", -1) == 0);
    assert(!get(cJSON_GetArrayItem(normalized, 0), "fan_power"));
    cJSON_Delete(normalized);
    for (int id = 0; id <= 9; id += 9) {
        cJSON *skip = cJSON_CreateObject();
        setnum(skip, "room_id", id);
        setnum(skip, "times", 0);
        cJSON_AddItemToArray(get(excluded, "room_overrides"), skip);
    }
    assert(!schedule_rooms_plan(excluded, unsupported)); /* Empty plan never dispatches. */
    cJSON *new_room = cJSON_CreateObject();
    setnum(new_room, "room_id", 10);
    cJSON_AddItemToArray(get(unsupported, "rooms"), new_room);
    plan = schedule_rooms_plan(excluded, unsupported);
    assert(plan && cJSON_GetArraySize(get(plan, "rooms")) == 1);
    assert(num(cJSON_GetArrayItem(get(plan, "rooms"), 0), "room_id", -1) == 10);
    assert(num(cJSON_GetArrayItem(get(plan, "rooms"), 0), "times", 0) == 1);
    cJSON_Delete(plan);
    cJSON_Delete(unsupported);
    cJSON_Delete(excluded);
    setstr(get(d, "map_context"), "room_signature", "split-or-merge");
    setstr(cJSON_GetArrayItem(get(d, "rooms"), 0), "label", "Renamed");
    plan = schedule_rooms_plan(j, d);
    assert(plan); /* Neither geometry nor labels bind a schedule. */
    cJSON_Delete(plan);
    setnum(cJSON_GetArrayItem(get(d, "rooms"), 1), "room_id", 3);
    assert(!schedule_rooms_plan(j, d)); /* Missing custom ID refuses the entire plan. */
    setnum(cJSON_GetArrayItem(get(d, "rooms"), 1), "room_id", 2);
    setstr(get(d, "map_context"), "map_id", "17");
    assert(!schedule_rooms_plan(j, d));
    setstr(get(d, "map_context"), "map_id", "16");
    setbool(d, "power_available", false);
    assert(!schedule_rooms_plan(j, d));
    cJSON_DeleteItemFromObjectCaseSensitive(cJSON_GetArrayItem(get(j, "room_overrides"), 0),
                                            "fan_power");
    plan = schedule_rooms_plan(j, d);
    assert(plan);
    cJSON_Delete(plan);
    setbool(d, "editable", false);
    assert(!schedule_rooms_plan(j, d));
    setbool(d, "editable", true);
    cJSON *changed = cJSON_Duplicate(d, 1);
    setstr(cJSON_AddObjectToObject(changed, "operation"), "phase", "waiting");
    assert(!schedule_rooms_plan(j, changed));
    cJSON_Delete(changed);
    changed = cJSON_Duplicate(d, 1);
    for (int id = 10; id < 24; id++) {
        cJSON *row = cJSON_CreateObject();
        setnum(row, "room_id", id);
        cJSON_AddItemToArray(get(changed, "rooms"), row);
    }
    assert(!schedule_rooms_plan(j, changed)); /* Never truncate a full clean. */
    cJSON_Delete(changed);
    changed = cJSON_Duplicate(d, 1);
    setnum(cJSON_GetArrayItem(get(changed, "rooms"), 1), "room_id", 0);
    assert(!schedule_rooms_plan(j, changed));
    cJSON_Delete(changed);
    changed = cJSON_Duplicate(j, 1);
    cJSON_DeleteItemFromObjectCaseSensitive(changed, "room_overrides");
    cJSON_AddArrayToObject(changed, "room_overrides");
    plan = schedule_rooms_plan(changed, d);
    assert(plan);
    cJSON_Delete(plan);
    cJSON_Delete(changed);
    changed = strict_json("{\"fresh\":false,\"cache_available\":true,\"local_link_active\":true}");
    assert(schedule_state_recent(changed, true, false, false));
    setbool(changed, "local_link_active", false);
    assert(!schedule_state_recent(changed, true, false, false));
    cJSON_Delete(changed);
    cJSON *input = cJSON_CreateArray();
    cJSON_AddItemToArray(input, j);
    cJSON *validated = validate_jobs(input, error, sizeof error);
    assert(validated && cJSON_GetArraySize(validated) == 1);
    cJSON_DeleteItemFromObjectCaseSensitive(state, "schedules");
    cJSON_AddItemToObject(state, "schedules", validated);
    cJSON *stored = cJSON_GetArrayItem(validated, 0);
    int id = (int)num(stored, "id", 0);
    setnum(j, "id", id);
    setstr(stored, "last_started_date", "2026-12-30");
    setstr(j, "label", "Label edit");
    cJSON *again = validate_jobs(input, error, sizeof error);
    assert(again);
    carry_schedule_history(again, validated);
    assert(get(cJSON_GetArrayItem(again, 0), "last_started_date"));
    cJSON_Delete(again);
    cJSON_AddItemToObject(j, "room_order", strict_json("[9,2,0]"));
    again = validate_jobs(input, error, sizeof error);
    assert(again);
    assert(cJSON_Compare(get(cJSON_GetArrayItem(again, 0), "room_order"), get(j, "room_order"), 1));
    carry_schedule_history(again, validated);
    assert(!get(cJSON_GetArrayItem(again, 0), "last_started_date"));
    cJSON *same_order = validate_jobs(input, error, sizeof error);
    assert(same_order);
    setstr(cJSON_GetArrayItem(again, 0), "last_started_date", "2026-12-30");
    carry_schedule_history(same_order, again);
    assert(get(cJSON_GetArrayItem(same_order, 0), "last_started_date"));
    cJSON_Delete(same_order);
    cJSON_Delete(again);
    cJSON_DeleteItemFromObjectCaseSensitive(j, "room_order");
    setnum(cJSON_GetArrayItem(get(j, "room_overrides"), 0), "times", 3);
    again = validate_jobs(input, error, sizeof error);
    assert(again);
    carry_schedule_history(again, validated);
    assert(!get(cJSON_GetArrayItem(again, 0), "last_started_date"));
    cJSON_Delete(again);
    cJSON *override = cJSON_GetArrayItem(get(j, "room_overrides"), 0);
    setnum(override, "times", 1.5);
    assert(!validate_jobs(input, error, sizeof error));
    setnum(override, "times", 1);
    setnum(override, "fan_power", 4);
    assert(!validate_jobs(input, error, sizeof error));
    setnum(override, "fan_power", 2);
    cJSON_AddItemToArray(get(j, "room_overrides"), cJSON_Duplicate(override, 1));
    assert(!validate_jobs(input, error, sizeof error));
    cJSON_DeleteItemFromArray(get(j, "room_overrides"), 1);
    setstr(j, "room_map_id", "16;echo x");
    assert(!validate_jobs(input, error, sizeof error));
    cJSON_Delete(input);
    /* A real due execution consumes its date even when rooms are unavailable. */
    mode = "demo";
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    char hour[6];
    strftime(hour, sizeof hour, "%H:%M", &tm);
    setstr(stored, "time", hour);
    cJSON_DeleteItemFromObjectCaseSensitive(stored, "last_started_date");
    cJSON_DeleteItemFromObjectCaseSensitive(stored, "days");
    cJSON_AddItemToArray(cJSON_AddArrayToObject(stored, "days"), cJSON_CreateNumber(tm.tm_wday));
    control_bin = "/must-not-run";
    assert(!direct_control(stored));
    char *cron = cron_block();
    assert(cron && strstr(cron, "--run-schedule"));
    free(cron);
    int pair[2];
    assert(!socketpair(AF_UNIX, SOCK_STREAM, 0, pair));
    scheduled_run(pair[0], id);
    assert(!strcmp(str(stored, "last_result", ""), "skipped_rooms_unavailable"));
    scheduled_run(pair[0], id);
    assert(!strcmp(str(stored, "last_rejected_reason", ""), "already_processed_today"));
    close(pair[0]);
    close(pair[1]);
    cJSON_Delete(d);
    cJSON_Delete(state);
    char file[1024];
    for (const char **name =
             (const char *[]){"state.json", "scheduler.log", "scheduler.log.lock", NULL};
         *name; name++) {
        path(file, sizeof file, *name);
        unlink(file);
    }
    assert(!rmdir(folder));
    puts("Room schedules PASS: validation, current-room plan, numeric IDs, power gates, history, "
         "agent cron and no retry");
    return 0;
}
