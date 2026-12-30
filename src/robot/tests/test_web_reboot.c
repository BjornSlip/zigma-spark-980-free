#define main agent_program_main
#include "../src/zigma_agent.c"
#undef main
#include <assert.h>

static cJSON *call(const char *body, int expected) {
    int pair[2];
    assert(!socketpair(AF_UNIX, SOCK_STREAM, 0, pair));
    api(pair[0], "POST", "/api/system/reboot", body, "");
    shutdown(pair[0], SHUT_WR);
    char text[8192], prefix[40];
    size_t used = 0;
    ssize_t n;
    while ((n = read(pair[1], text + used, sizeof text - 1 - used)) > 0)
        used += n;
    text[used] = 0;
    snprintf(prefix, sizeof prefix, "HTTP/1.1 %d ", expected);
    assert(!strncmp(text, prefix, strlen(prefix)));
    char *start = strstr(text, "\r\n\r\n");
    assert(start);
    cJSON *out = strict_json(start + 4);
    assert(out);
    close(pair[0]);
    close(pair[1]);
    return out;
}

int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "reboot")) {
        FILE *f = fopen(getenv("ZIGMA_TEST_REBOOT_LOG"), "a");
        assert(f);
        fputs("reboot\n", f);
        fclose(f);
        return 0;
    }
    char folder[] = "/tmp/web-reboot-XXXXXX", log[512];
    assert(mkdtemp(folder));
    snprintf(data_dir, sizeof data_dir, "%s", folder);
    snprintf(log, sizeof log, "%s/calls", folder);
    setenv("ZIGMA_TEST_REBOOT_LOG", log, 1);
    state = cJSON_CreateObject();
    cJSON_AddArrayToObject(state, "events");
    mode = "commands";
    control_bin = argv[0];
    /* The real HTTP route must retain authentication, even with confirmation. */
    int pair[2];
    assert(!socketpair(AF_UNIX, SOCK_STREAM, 0, pair));
    const char *request = "POST /api/system/reboot HTTP/1.1\r\nHost: localhost\r\n"
                          "Content-Type: application/json\r\nX-Zigma-Request: 1\r\n"
                          "Content-Length: 23\r\n\r\n{\"confirm_action\":true}";
    send_all(pair[1], request, strlen(request));
    shutdown(pair[1], SHUT_WR);
    handle(pair[0]);
    char unauthorized[8192] = {0};
    assert(read(pair[1], unauthorized, sizeof unauthorized - 1) > 0);
    assert(!strncmp(unauthorized, "HTTP/1.1 401 ", 13));
    close(pair[0]);
    close(pair[1]);
    cJSON_Delete(call("{}", 400));
    cJSON_Delete(call("{\"confirm_action\":false}", 400));
    cJSON_Delete(call("{\"confirm_action\":\"true\"}", 400));
    cJSON_Delete(call("{\"confirm_action\":true,\"confirm_action\":false}", 400));
    assert(!web_reboot_pid && access(log, F_OK));
    nor_pid = 123;
    cJSON_Delete(call("{\"confirm_action\":true}", 409));
    nor_pid = 0;
    control_bin = "/nonexistent/zigmactl";
    cJSON_Delete(call("{\"confirm_action\":true}", 503));
    control_bin = argv[0];
    mode = "demo";
    cJSON *reply = call("{\"confirm_action\":true}", 202);
    assert(!strcmp(str(reply, "result", ""), "simulated"));
    cJSON_Delete(reply);
    assert(!web_reboot_pid && access(log, F_OK));
    mode = "commands";
    snprintf(data_dir, sizeof data_dir, "%s/missing/directory", folder);
    cJSON_Delete(call("{\"confirm_action\":true}", 500));
    assert(!web_reboot_pid && access(log, F_OK));
    snprintf(data_dir, sizeof data_dir, "%s", folder);
    double before = mw_now();
    reply = call("{\"confirm_action\":true}", 202);
    assert(cJSON_IsTrue(get(reply, "accepted")));
    cJSON_Delete(reply);
    assert(mw_now() - before < 1);
    assert(web_reboot_pid > 0 && access(log, F_OK));
    cJSON_Delete(call("{\"confirm_action\":true}", 409));
    int status;
    assert(waitpid(web_reboot_pid, &status, 0) == web_reboot_pid);
    assert(WIFEXITED(status) && !WEXITSTATUS(status));
    web_reboot_pid = 0;
    cJSON_Delete(call("{\"confirm_action\":true}", 409));
    FILE *f = fopen(log, "r");
    assert(f);
    char line[32];
    assert(fgets(line, sizeof line, f) && !strcmp(line, "reboot\n"));
    assert(!fgets(line, sizeof line, f));
    fclose(f);
    cJSON_Delete(state);
    unlink(log);
    char path[512];
    snprintf(path, sizeof path, "%s/state.json", folder);
    unlink(path);
    rmdir(folder);
    puts("web reboot PASS: explicit confirmation, demo, busy guard, delayed fake control, no duplicate");
    return 0;
}
