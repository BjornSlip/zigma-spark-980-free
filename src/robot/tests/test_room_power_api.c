#define main agent_program_main
#include "../src/zigma_agent.c"
#undef main
#include <assert.h>

static cJSON *document(void) {
    return strict_json(
        "{\"available\":true,\"editable\":true,\"power_available\":true,\"map_context\":{\"map_"
        "id\":\"16\",\"room_signature\":\"a\"},\"rooms\":[{\"room_id\":0},{\"room_id\":2}]}");
}

static cJSON *body(void) {
    return strict_json(
        "{\"action\":\"room_clean\",\"map_context\":{\"map_id\":\"16\",\"room_signature\":\"a\"},"
        "\"rooms\":[{\"room_id\":0,\"times\":1,\"fan_power\":3},{\"room_id\":2,\"times\":2}]}");
}

int main(void) {
    char folder[] = "/tmp/room-power-api.XXXXXX";
    assert(mkdtemp(folder));
    snprintf(data_dir, sizeof data_dir, "%s", folder);
    state = cJSON_CreateObject();
    char helper[1024], capture[1024], file[1024];
    snprintf(helper, sizeof helper, "%s/helper", folder);
    snprintf(capture, sizeof capture, "%s/capture", folder);
    FILE *f = fopen(helper, "w");
    assert(f);
    fprintf(f,
            "#!/bin/sh\nif test \"$2\" = power-plan; then printf '%%s\\n' \"$3\" > '%s/path'; cat "
            "\"$3\" > '%s/capture'; else printf '%%s\\n' \"$@\" > '%s/capture'; fi\n",
            folder, folder, folder);
    assert(!fclose(f) && !chmod(helper, 0700));
    zones_bin = helper;
    cJSON *b = body(), *d = document();
    char error[256];
    setbool(d, "power_available", false);
    assert(!issue_rooms_document("room_clean", b, cJSON_Duplicate(d, 1), error, sizeof error));
    assert(access(capture, F_OK));
    setbool(d, "power_available", true);
    cJSON *row = cJSON_GetArrayItem(get(b, "rooms"), 0);
    setnum(row, "fan_power", 4);
    assert(!issue_rooms_document("room_clean", b, cJSON_Duplicate(d, 1), error, sizeof error));
    assert(access(capture, F_OK));
    setnum(row, "fan_power", 3);
    assert(issue_rooms_document("room_clean", b, cJSON_Duplicate(d, 1), error, sizeof error));
    char *raw = read_file(capture, 65536);
    assert(raw);
    cJSON *plan = strict_json(raw);
    assert(plan && cJSON_Compare(get(plan, "map_context"), get(b, "map_context"), 1) &&
           cJSON_Compare(get(plan, "rooms"), get(b, "rooms"), 1));
    free(raw);
    cJSON_Delete(plan);
    snprintf(file, sizeof file, "%s/path", folder);
    raw = read_file(file, 1024);
    assert(raw);
    raw[strcspn(raw, "\r\n")] = 0;
    assert(access(raw, F_OK));
    free(raw);
    assert(!unlink(file));
    // The existing fan-less web request still uses the original helper command.
    cJSON_DeleteItemFromObjectCaseSensitive(row, "fan_power");
    assert(issue_rooms_document("room_clean", b, cJSON_Duplicate(d, 1), error, sizeof error));
    raw = read_file(capture, 1024);
    assert(raw && !strcmp(raw, "--rooms\nclean\n0:1\n2:2\n"));
    free(raw);
    // Scheduler exclusions are removed before reaching the native helper.
    cJSON *schedule = strict_json("{\"room_map_id\":\"16\",\"room_overrides\":[{\"room_id\":0,"
                                 "\"times\":0,\"fan_power\":3}]}");
    setbool(d, "power_available", false);
    cJSON *selection = schedule_rooms_plan(schedule, d);
    assert(selection && cJSON_GetArraySize(get(selection, "rooms")) == 1);
    assert(issue_rooms_document("room_clean", selection, cJSON_Duplicate(d, 1), error, sizeof error));
    raw = read_file(capture, 1024);
    assert(raw && !strcmp(raw, "--rooms\nclean\n2:1\n"));
    free(raw);cJSON_Delete(selection);cJSON_Delete(schedule);
    cJSON_Delete(d);
    cJSON_Delete(b);
    cJSON_Delete(state);
    unlink(capture);
    unlink(helper);
    snprintf(file, sizeof file, "%s/state.json", folder);
    unlink(file);
    rmdir(folder);
    puts("Room power API PASS: pair gate, fan validation, private plan cleanup and legacy no-fan "
         "dispatch");
    return 0;
}
