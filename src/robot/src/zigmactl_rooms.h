#ifndef ZIGMACTL_ROOMS_H
#define ZIGMACTL_ROOMS_H
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/time.h>
#include "zigma_access_key.h"

#define CTL_ROOMS_LIMIT 16

struct ctl_room {
    int id, passes, fan;
    bool passes_set, fan_set;
};

struct ctl_room_options {
    bool all, dry;
    int count, repeats, global_passes, global_fan;
    bool passes_set, fan_set;
    struct ctl_room room[CTL_ROOMS_LIMIT];
    int repeat[CTL_ROOMS_LIMIT];
};

static bool ctl_room_number(const char *s, int lo, int hi, int *out) {
    unsigned n = 0;
    if (!s || !*s)
        return false;
    for (; *s; s++) {
        if (*s < '0' || *s > '9')
            return false;
        n = n * 10 + (unsigned)(*s - '0');
        if (n > (unsigned)hi)
            return false;
    }
    if (n < (unsigned)lo)
        return false;
    *out = (int)n;
    return true;
}

static void ctl_room_usage(FILE *f) {
    fputs("Usage: zigmactl cleanroom [--dry-run] --room ID [--passes 1-3] [--fan 1-3] ...\n"
          "       zigmactl cleanroom [--dry-run] --all [--fan 1-3] [--passes 1-3 | --repeat-room "
          "ID ...]\n"
          "Each --room starts independent settings (default: one pass, retain native fan).\n"
          "--repeat-room makes that room run twice; it requires --all and default passes.\n"
          "Room IDs, not names, select rooms. At most 16 rooms per command.\n"
          "--fan saves native per-room power and enables native room mode; other policies are "
          "preserved.\n"
          "--dry-run reads the current rooms and prints the plan; it sends no cleaning or "
          "settings.\n",
          f);
}

static bool ctl_room_parse(int argc, char **argv, struct ctl_room_options *o) {
    memset(o, 0, sizeof *o);
    o->global_passes = 1;
    for (int i = 2; i < argc; i++) {
        const char *a = argv[i];
        int n;
        if (!strcmp(a, "--dry-run")) {
            if (o->dry)
                return false;
            o->dry = true;
            continue;
        }
        if (!strcmp(a, "--all")) {
            if (o->all || o->count)
                return false;
            o->all = true;
            continue;
        }
        if (i + 1 >= argc)
            return false;
        if (!strcmp(a, "--room")) {
            if (o->all || o->count >= CTL_ROOMS_LIMIT || !ctl_room_number(argv[++i], 0, 255, &n))
                return false;
            for (int j = 0; j < o->count; j++)
                if (o->room[j].id == n)
                    return false;
            o->room[o->count++] = (struct ctl_room){.id = n, .passes = 1};
            continue;
        }
        if (!strcmp(a, "--repeat-room")) {
            if (o->repeats >= CTL_ROOMS_LIMIT || !ctl_room_number(argv[++i], 0, 255, &n))
                return false;
            for (int j = 0; j < o->repeats; j++)
                if (o->repeat[j] == n)
                    return false;
            o->repeat[o->repeats++] = n;
            continue;
        }
        bool pass = !strcmp(a, "--passes"), fan = !strcmp(a, "--fan");
        if ((!pass && !fan) || !ctl_room_number(argv[++i], 1, 3, &n))
            return false;
        if (o->count) {
            struct ctl_room *r = &o->room[o->count - 1];
            if (pass) {
                if (r->passes_set)
                    return false;
                r->passes = n;
                r->passes_set = true;
            } else {
                if (r->fan_set)
                    return false;
                r->fan = n;
                r->fan_set = true;
            }
        } else if (pass) {
            if (o->passes_set)
                return false;
            o->global_passes = n;
            o->passes_set = true;
        } else {
            if (o->fan_set)
                return false;
            o->global_fan = n;
            o->fan_set = true;
        }
    }
    return o->all ? (!o->count && (!o->repeats || !o->passes_set))
                  : (o->count && !o->repeats && !o->passes_set && !o->fan_set);
}

/* Local authenticated HTTP only. Never invoke a shell or put the credential in argv/logs.
 * There is exactly one POST attempt; a timeout must never trigger automatic replay. */
static cJSON *ctl_room_http(const char *method, const char *url, const cJSON *input) {
    int port = 8765;
    const char *env = getenv("ZIGMA_AGENT_PORT");
    if (env && !ctl_room_number(env, 1, 65535, &port)) {
        fputs("Invalid ZIGMA_AGENT_PORT\n", stderr);
        return NULL;
    }
    char key[129];
    if (!access_key_read(nav_path("ZIGMA_ACCESS_TOKEN_FILE", "/root/zigma-free/data/access.token"),
                         key)) {
        fputs("Cannot read the local agent access password\n", stderr);
        return NULL;
    }
    char *body = input ? cJSON_PrintUnformatted(input) : NULL;
    if (input && !body)
        return NULL;
    size_t body_size = body ? strlen(body) : 0, cap = body_size + 1024;
    char *request = malloc(cap);
    if (!request) {
        free(body);
        return NULL;
    }
    int len = snprintf(
        request, cap,
        "%s %s HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nAuthorization: Bearer %s\r\nX-Zigma-Request: "
        "1\r\nContent-Type: application/json\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n%s",
        method, url, port, key, body_size, body ? body : "");
    memset(key, 0, sizeof key);
    free(body);
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        free(request);
        return NULL;
    }
    struct timeval limit = {90, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof limit);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons((unsigned short)port)};
    inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
    bool ok = len > 0 && (size_t)len < cap && !connect(fd, (struct sockaddr *)&a, sizeof a);
    size_t sent = 0;
    while (ok && sent < (size_t)len) {
        ssize_t n = send(fd, request + sent, (size_t)len - sent, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            ok = false;
        else
            sent += (size_t)n;
    }
    memset(request, 0, cap);
    free(request);
    const size_t max = 2 * 1024 * 1024;
    char *raw = malloc(max + 1);
    size_t used = 0;
    if (!raw)
        ok = false;
    while (ok && used < max) {
        ssize_t n = recv(fd, raw + used, max - used, 0);
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0) {
            ok = false;
            break;
        }
        if (!n)
            break;
        used += (size_t)n;
    }
    close(fd);
    if (used == max)
        ok = false;
    cJSON *result = NULL;
    int code = 0;
    if (ok) {
        raw[used] = 0;
        char *sep = strstr(raw, "\r\n\r\n");
        char *length_header = strstr(raw, "\r\nContent-Length:");
        size_t declared = 0;
        char end = 0;
        bool status =
            sscanf(raw, "HTTP/1.1 %d", &code) == 1 || sscanf(raw, "HTTP/1.0 %d", &code) == 1;
        if (sep && status && length_header && length_header < sep &&
            sscanf(length_header, "\r\nContent-Length: %zu%c", &declared, &end) == 2 &&
            end == '\r' && declared == used - (size_t)(sep + 4 - raw))
            result = cJSON_ParseWithLengthOpts(sep + 4, declared + 1, NULL, 1);
    }
    free(raw);
    if (!result || code != 200) {
        const char *error = ns(result, "error");
        if (*error)
            fprintf(stderr, "Local agent refused: %s\n", error);
        else
            fputs(input ? "Dispatch result uncertain; do not retry automatically.\n"
                        : "Cannot read current rooms from the local agent\n",
                  stderr);
        cJSON_Delete(result);
        return NULL;
    }
    return result;
}

static cJSON *ctl_room_find(cJSON *doc, int id) {
    cJSON *r;
    cJSON_ArrayForEach(r, nv(doc, "rooms")) if (nn(r, "room_id") == id) return r;
    return NULL;
}

static cJSON *ctl_room_plan(struct ctl_room_options *o, cJSON *doc) {
    if (!cJSON_IsTrue(nv(doc, "available")) || !cJSON_IsObject(nv(doc, "map_context")) ||
        !cJSON_IsArray(nv(doc, "rooms")))
        return NULL;
    int count = cJSON_GetArraySize(nv(doc, "rooms"));
    if (o->all) {
        if (count < 1 || count > CTL_ROOMS_LIMIT)
            return NULL;
        o->count = count;
        for (int i = 0; i < count; i++) {
            double id = nn(cJSON_GetArrayItem(nv(doc, "rooms"), i), "room_id");
            if (!isfinite(id) || id < 0 || id > 255 || floor(id) != id)
                return NULL;
            o->room[i] =
                (struct ctl_room){.id = (int)id, .passes = o->global_passes, .fan = o->global_fan};
        }
        for (int i = 0; i < o->repeats; i++) {
            bool found = false;
            for (int j = 0; j < count; j++)
                if (o->room[j].id == o->repeat[i]) {
                    o->room[j].passes = 2;
                    found = true;
                }
            if (!found)
                return NULL;
        }
    }
    cJSON *body = cJSON_CreateObject(), *rooms = cJSON_AddArrayToObject(body, "rooms");
    cJSON_AddStringToObject(body, "action", "room_clean");
    cJSON_AddItemToObject(body, "map_context", cJSON_Duplicate(nv(doc, "map_context"), 1));
    for (int i = 0; i < o->count; i++) {
        struct ctl_room *r = &o->room[i];
        if (!ctl_room_find(doc, r->id))
            goto fail;
        for (int j = 0; j < i; j++)
            if (o->room[j].id == r->id)
                goto fail;
        if (r->fan && !cJSON_IsTrue(nv(doc, "power_available")))
            goto fail;
        cJSON *item = cJSON_CreateObject();
        cJSON_AddNumberToObject(item, "room_id", r->id);
        cJSON_AddNumberToObject(item, "times", r->passes);
        if (r->fan)
            cJSON_AddNumberToObject(item, "fan_power", r->fan);
        if (nn(item, "room_id") != r->id || nn(item, "times") != r->passes ||
            (r->fan && nn(item, "fan_power") != r->fan)) {
            cJSON_Delete(item);
            goto fail;
        }
        if (!cJSON_AddItemToArray(rooms, item)) {
            cJSON_Delete(item);
            goto fail;
        }
    }
    if (cJSON_GetArraySize(rooms) != o->count ||
        !cJSON_Compare(nv(body, "map_context"), nv(doc, "map_context"), 1))
        goto fail;
    return body;
fail:
    cJSON_Delete(body);
    return NULL;
}

static int ctl_rooms(int argc, char **argv) {
    bool list = !strcmp(argv[1], "rooms"), json = list && argc == 3 && !strcmp(argv[2], "--json");
    struct ctl_room_options options;
    if (list) {
        if (argc != 2 && !json) {
            fputs("Usage: zigmactl rooms [--json]\n", stderr);
            return 2;
        }
    } else if (argc == 3 && (!strcmp(argv[2], "--help") || !strcmp(argv[2], "-h"))) {
        ctl_room_usage(stdout);
        return 0;
    } else if (!ctl_room_parse(argc, argv, &options)) {
        ctl_room_usage(stderr);
        return 2;
    }
    cJSON *doc = ctl_room_http("GET", "/api/rooms", NULL);
    if (!doc)
        return 1;
    if (list) {
        if (json) {
            char *s = cJSON_PrintUnformatted(doc);
            if (s) {
                puts(s);
                free(s);
            }
            cJSON_Delete(doc);
            return 0;
        }
        if (!cJSON_IsTrue(nv(doc, "available"))) {
            fputs("Rooms unavailable on the current robot/map\n", stderr);
            cJSON_Delete(doc);
            return 1;
        }
        puts("Room  Name                         Native fan");
        cJSON *r;
        cJSON_ArrayForEach(r, nv(doc, "rooms")) {
            char fallback[32];
            snprintf(fallback, sizeof fallback, "Room %d", (int)nn(r, "room_id"));
            const char *name = ns(r, "label");
            printf("%-5d %-28s %s\n", (int)nn(r, "room_id"), *name ? name : fallback,
                   ns(nv(r, "clean_policy"), "noisy"));
        }
        cJSON_Delete(doc);
        return 0;
    }
    cJSON *body = ctl_room_plan(&options, doc);
    if (!body) {
        fputs("Invalid room plan: check room IDs, 16-room limit and per-room power support\n",
              stderr);
        cJSON_Delete(doc);
        return 2;
    }
    if (!options.dry && !cJSON_IsTrue(nv(doc, "editable"))) {
        fputs("Robot must be idle/docked with current room data and no pending room change\n",
              stderr);
        cJSON_Delete(doc);
        cJSON_Delete(body);
        return 1;
    }
    for (int i = 0; i < options.count; i++) {
        struct ctl_room *r = &options.room[i];
        const char *label = ns(ctl_room_find(doc, r->id), "label");
        printf("Room %d%s%s: %d pass(es), ", r->id, *label ? " / " : "", label, r->passes);
        if (r->fan)
            printf("fan %d\n", r->fan);
        else
            puts("native fan policy");
    }
    cJSON_Delete(doc);
    if (options.dry) {
        char *s = cJSON_PrintUnformatted(body);
        if (s) {
            puts(s);
            free(s);
        }
        cJSON_Delete(body);
        puts("Dry run: no command or policy change sent");
        return 0;
    }
    cJSON *result = ctl_room_http("POST", "/api/commands", body);
    cJSON_Delete(body);
    bool accepted = cJSON_IsTrue(nv(result, "accepted"));
    cJSON_Delete(result);
    if (!accepted)
        return 1;
    puts("Room cleaning dispatched; physical execution is not yet confirmed");
    return 0;
}
#endif
