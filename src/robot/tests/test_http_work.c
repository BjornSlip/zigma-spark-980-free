#define main agent_program_main
#include "../src/zigma_agent.c"
#undef main
#include <assert.h>

static size_t read_reply(int fd, char *out, size_t cap) {
    size_t used = 0;
    ssize_t n;
    while ((n = read(fd, out + used, cap - used - 1)) > 0)
        used += (size_t)n;
    out[used] = 0;
    return used;
}

static void await_completed_map(void) {
    int pair[2];
    char reply[8192];
    assert(!socketpair(AF_UNIX, SOCK_STREAM, 0, pair));
    map_response(pair[0], "GET /api/map HTTP/1.1\r\n\r\n");
    assert(map_worker_pid > 0);
    close(pair[0]);
    assert(read_reply(pair[1], reply, sizeof reply) > 0);
    close(pair[1]);
    siginfo_t finished = {0};
    assert(!waitid(P_PID, map_worker_pid, &finished, WEXITED | WNOWAIT));
    assert(finished.si_code == CLD_EXITED && finished.si_status == 0);
}

int main(void) {
    char folder[] = "/tmp/http-work-XXXXXX", file[1024], statuspath[1024];
    assert(mkdtemp(folder));
    snprintf(data_dir, sizeof data_dir, "%s", folder);
    snprintf(file, sizeof file, "%s/map.json", folder);
    map_file = file;
    state = cJSON_CreateObject();
    mode = "demo";
    snprintf(statuspath, sizeof statuspath, "%s/status.json", folder);
    status_file = statuspath;
    signal(SIGPIPE, SIG_IGN);
    assert(atomic_write(file, "{\"available\":true,\"width\":2,\"height\":2,\"map_id\":\"16\","
                              "\"cells\":[0,1,2,3],\"path\":[]}"));
    int pair[2];
    assert(!socketpair(AF_UNIX, SOCK_STREAM, 0, pair));
    map_response(pair[0], "GET /api/map HTTP/1.1\r\n\r\n");
    assert(map_worker_pid > 0);
    close(pair[0]);
    char reply[8192];
    assert(read_reply(pair[1], reply, sizeof reply) > 0);
    close(pair[1]);
    assert(strstr(reply, "HTTP/1.1 200"));
    /* A delayed parent must collect the completed result, not discard it merely
     * because its next tick happens after the request deadline. Leave it waitable. */
    siginfo_t finished = {0};
    assert(!waitid(P_PID, map_worker_pid, &finished, WEXITED | WNOWAIT));
    assert(finished.si_code == CLD_EXITED && finished.si_status == 0);
    map_worker_started -= MAP_WORKER_TIMEOUT_MS + 1000;
    for (int i = 0; i < 1000 && map_worker_pid; i++) {
        map_worker_tick();
        usleep(1000);
    }
    assert(!map_worker_pid && map_wire);
    assert(strstr(map_wire, "\"cells\":[0,1,2,3]"));
    char *tag = strstr(reply, "ETag: ");
    assert(tag);
    tag += 6;
    char *end = strstr(tag, "\r\n");
    assert(end);
    *end = 0;
    char request[256];
    snprintf(request, sizeof request, "GET /api/map HTTP/1.1\r\nIf-None-Match: %s\r\n\r\n", tag);
    assert(!socketpair(AF_UNIX, SOCK_STREAM, 0, pair));
    map_response(pair[0], request);
    assert(!map_worker_pid);
    close(pair[0]);
    assert(read_reply(pair[1], reply, sizeof reply) > 0);
    close(pair[1]);
    assert(strstr(reply, "HTTP/1.1 304"));
    /* A completed result is still unusable after a map operation or while
     * manual control/reset is active. Reaping before the deadline must not
     * bypass these guards or replace the previous valid cache. */
    assert(atomic_write(file, "{\"available\":true,\"width\":2,\"height\":2,\"map_id\":\"17\","
                              "\"cells\":[3,2,1,0],\"path\":[]}"));
    char *retained = map_wire;
    unsigned revision = map_revision;
    await_completed_map();
    cJSON *operation = cJSON_AddObjectToObject(state, "map_reset_pending");
    setstr(operation, "phase", "new_map_observed");
    setnum(operation, "at", 123);
    map_worker_started -= MAP_WORKER_TIMEOUT_MS + 1000;
    map_worker_tick();
    assert(!map_worker_pid && map_wire == retained && map_revision == revision);
    cJSON_DeleteItemFromObjectCaseSensitive(state, "map_reset_pending");

    await_completed_map();
    operation = cJSON_AddObjectToObject(state, "map_reset_pending");
    setstr(operation, "phase", "requested");
    setnum(operation, "at", 456);
    map_worker_tick();
    assert(!map_worker_pid && map_wire == retained && map_revision == revision);
    cJSON_DeleteItemFromObjectCaseSensitive(state, "map_reset_pending");

    await_completed_map();
    mw_pid = 123;
    map_worker_tick();
    assert(!map_worker_pid && map_wire == retained && map_revision == revision);
    mw_pid = 0;
    /* A blocked producer cannot block the parent or spawn more workers. */
    assert(!unlink(file));
    assert(!mkfifo(file, 0600));
    assert(!socketpair(AF_UNIX, SOCK_STREAM, 0, pair));
    map_response(pair[0], request);
    assert(map_worker_pid > 0);
    close(pair[0]);
    int second[2];
    assert(!socketpair(AF_UNIX, SOCK_STREAM, 0, second));
    map_response(second[0], request);
    close(second[0]);
    assert(read_reply(second[1], reply, sizeof reply) > 0);
    close(second[1]);
    assert(strstr(reply, "map_refresh_pending"));
    /* A child terminated by its own wall-time alarm is still discarded and
     * logged, even when it is already waitable on the parent's next tick. */
    assert(!kill(map_worker_pid, SIGALRM));
    memset(&finished, 0, sizeof finished);
    assert(!waitid(P_PID, map_worker_pid, &finished, WEXITED | WNOWAIT));
    assert(finished.si_code == CLD_KILLED && finished.si_status == SIGALRM);
    map_worker_started -= MAP_WORKER_TIMEOUT_MS + 1000;
    map_worker_tick();
    assert(!map_worker_pid && map_wire == retained);
    close(pair[1]);

    assert(!socketpair(AF_UNIX, SOCK_STREAM, 0, pair));
    map_response(pair[0], request);
    assert(map_worker_pid > 0);
    close(pair[0]);
    map_worker_started -= MAP_WORKER_TIMEOUT_MS + 1000;
    map_worker_tick();
    assert(!map_worker_pid);
    close(pair[1]);
    map_worker_cleanup();
    assert(map_worker_spool < 0);
    /* Slow-request history is bounded in RAM and uses fixed route labels. */
    for (int i = 0; i < 200; i++)
        http_slow("status", http_clock_ms() - 1000, http_cpu_ms());
    char log[1024];
    struct stat st;
    snprintf(log, sizeof log, "%s/http-slow.log", folder);
    assert(!stat(log, &st));
    assert(st.st_size <= 16384 && (st.st_mode & 0777) == 0600);
    unlink(log);
    snprintf(log, sizeof log, "%s/http-slow.log.1", folder);
    assert(!stat(log, &st));
    assert(st.st_size <= 16384);
    unlink(log);
    snprintf(log, sizeof log, "%s/http-slow.log.lock", folder);
    unlink(log);
    assert(!unlink(file));
    assert(!rmdir(folder));
    cJSON_Delete(state);
    state = NULL;
    puts("PASS: bounded map worker/cache/ETag, completed-result collection after deadline, "
         "reset/manual/epoch guards, concurrency, timeout cleanup and rotated slow-request history");
    return 0;
}
