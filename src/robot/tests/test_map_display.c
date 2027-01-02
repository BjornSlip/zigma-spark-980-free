#define main agent_program_main
#include "../src/zigma_agent.c"
#undef main
#include <assert.h>

static void check_visible(bool expected) {
    cJSON *settings = settings_json(), *status = status_json();
    assert(cJSON_IsTrue(get(settings, "show_floor_switch_home")) == expected);
    assert(cJSON_IsTrue(get(status, "show_floor_switch_home")) == expected);
    cJSON_Delete(settings);
    cJSON_Delete(status);
}

int main(void) {
    char folder[] = "/tmp/zigma-map-display.XXXXXX";
    assert(mkdtemp(folder));
    snprintf(data_dir, sizeof data_dir, "%s", folder);
    state = cJSON_CreateObject();
    mode = "commands";
    settings_bin = NULL;
    options_bin = NULL;
    check_visible(false);
    setstr(state, "show_floor_switch_home", "true");
    check_visible(false); /* Only an explicit boolean opt-in enables the experiment. */
    cJSON_DeleteItemFromObject(state, "show_floor_switch_home");
    cJSON *input = cJSON_CreateObject();
    setstr(input, "action", "show_floor_switch_home");
    setstr(input, "value", "false");
    char error[256];
    assert(settings_apply(input, error, sizeof error));
    check_visible(false);
    char file[1024];
    snprintf(file, sizeof file, "%s/state.json", folder);
    char *raw = read_file(file, 65536);
    assert(raw);
    cJSON_Delete(state);
    state = strict_json(raw);
    free(raw);
    assert(state);
    check_visible(false);
    setstr(input, "value", "yes");
    assert(!settings_apply(input, error, sizeof error));
    check_visible(false);
    setstr(input, "value", "true");
    snprintf(data_dir, sizeof data_dir, "%s/missing", folder);
    assert(!settings_apply(input, error, sizeof error));
    check_visible(false);
    cJSON_DeleteItemFromObject(state, "show_floor_switch_home");
    assert(!settings_apply(input, error, sizeof error));
    assert(!get(state, "show_floor_switch_home"));
    snprintf(data_dir, sizeof data_dir, "%s", folder);
    assert(settings_apply(input, error, sizeof error));
    check_visible(true);
    raw = read_file(file, 65536);
    assert(raw);
    cJSON_Delete(state);
    state = strict_json(raw);
    free(raw);
    assert(state);
    check_visible(true); /* A previously saved opt-in survives upgrades/restarts. */
    cJSON_Delete(input);
    cJSON_Delete(state);
    unlink(file);
    assert(!rmdir(folder));
    puts("Map switching preference PASS: default disabled, explicit opt-in, local save without "
         "native adapters, "
         "restart persistence, validation and failed-save rollback");
    return 0;
}
