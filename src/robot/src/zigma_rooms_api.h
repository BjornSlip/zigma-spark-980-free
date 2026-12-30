#ifndef ZIGMA_ROOMS_API_H
#define ZIGMA_ROOMS_API_H
/* Room segmentation for the web API. Included by zigma_agent.c only.
 *
 * Rooms are read from the newest zigma-core snapshot (including the retained
 * room-snapshot.json) whose room_zone_info belongs to the displayed map and
 * current receiver generation. Map frames and split/merge results both carry
 * the full room list; zone_info_rsp can carry an empty list, so an empty list
 * never replaces a known one. Native
 * room units are grid cells x10 from MapOrigin on both axes (the app server
 * already negated y). A split or merge is confirmed only when a later snapshot
 * shows a different room list after the correlated factory result. */
#define ZIGMA_ROOMS_LIMITS_ONLY
#include "zigma_rooms_command.h"

#define ROOMS_CONFIRM_S 20
#define ROOMS_MAX_POINTS 512

static const char *core_dir = "/tmp/zigma-core";

static bool rooms_supported(cJSON *st) {
    return !reset_waiting() && zones_bin && strcmp(mode, "demo") && room_pair(st);
}

static double rooms_number(cJSON *o, const char *k, double fallback) {
    cJSON *v = get(o, k);
    return cJSON_IsNumber(v) && isfinite(v->valuedouble) ? v->valuedouble : fallback;
}

/* Newest core document that carries a non-empty room list. */
static cJSON *rooms_snapshot(void) {
    char file[600];
    snprintf(file, sizeof file, "%s/health.json", core_dir);
    char *raw = read_file(file, 16384);
    cJSON *health = raw ? strict_json(raw) : NULL;
    free(raw);
    if (!cJSON_IsObject(health) || strcmp(str(health, "phase", ""), "receiving")) {
        cJSON_Delete(health);
        return NULL;
    }
    const char *names[] = {"room-snapshot.json", "spatial.json", "raster.json"};
    cJSON *best = NULL;
    for (int i = 0; i < 3; i++) {
        snprintf(file, sizeof file, "%s/%s", core_dir, names[i]);
        raw = read_file(file, 4 * 1024 * 1024);
        cJSON *o = raw ? strict_json(raw) : NULL;
        free(raw);
        cJSON *rooms = get(o, "room_zone_info");
        if (!cJSON_IsArray(rooms) || !cJSON_GetArraySize(rooms) ||
            !cJSON_IsString(get(o, "map_id")) ||
            rooms_number(o, "receiver_pid", -1) != rooms_number(health, "pid", -2) ||
            rooms_number(o, "receiver_start_ticks", -1) !=
                rooms_number(health, "start_ticks", -2) ||
            (best && rooms_number(o, "received_monotonic_ms", 0) <=
                         rooms_number(best, "received_monotonic_ms", 0))) {
            cJSON_Delete(o);
            continue;
        }
        cJSON_Delete(best);
        best = o;
    }
    cJSON_Delete(health);
    return best;
}

static cJSON *rooms_context(cJSON *map, const char *signature) {
    cJSON *c = cJSON_CreateObject();
    cJSON_AddStringToObject(c, "map_id", str(map, "map_id", ""));
    cJSON_AddItemToObject(c, "width", cJSON_Duplicate(get(map, "width"), 1));
    cJSON_AddItemToObject(c, "height", cJSON_Duplicate(get(map, "height"), 1));
    cJSON_AddItemToObject(c, "map_origin", cJSON_Duplicate(get(map, "map_origin"), 1));
    cJSON_AddStringToObject(c, "room_signature", signature);
    return c;
}

#include "zigma_room_plan.h"
static void rooms_signature(cJSON *rooms, char out[17]) {room_plan_signature(rooms, out);}

/* Converts one factory room into grid points; NULL when malformed. */
static cJSON *rooms_room(cJSON *in, double ox, double oy) {
    cJSON *id = get(in, "room_id"), *xs = get(in, "room_point_x"), *ys = get(in, "room_point_y");
    int n = cJSON_GetArraySize(xs);
    if (!cJSON_IsNumber(id) || id->valuedouble != floor(id->valuedouble) || id->valuedouble < 0 ||
        id->valuedouble > ROOMS_MAX_ID || n < 3 || n > ROOMS_MAX_POINTS ||
        n != cJSON_GetArraySize(ys))
        return NULL;
    cJSON *o = cJSON_CreateObject(), *points = cJSON_CreateArray();
    cJSON_AddNumberToObject(o, "room_id", id->valuedouble);
    for (int i = 0; i < n; i++) {
        cJSON *x = cJSON_GetArrayItem(xs, i), *y = cJSON_GetArrayItem(ys, i);
        if (!cJSON_IsNumber(x) || !cJSON_IsNumber(y) || !isfinite(x->valuedouble) ||
            !isfinite(y->valuedouble) || fabs(x->valuedouble) > ROOMS_MAX_UNITS ||
            fabs(y->valuedouble) > ROOMS_MAX_UNITS) {
            cJSON_Delete(points);
            cJSON_Delete(o);
            return NULL;
        }
        cJSON *p = cJSON_CreateObject();
        cJSON_AddNumberToObject(p, "x", x->valuedouble / 10.0 + ox);
        cJSON_AddNumberToObject(p, "y", y->valuedouble / 10.0 + oy);
        cJSON_AddItemToArray(points, p);
    }
    cJSON_AddItemToObject(o, "points", points);
    cJSON *order = get(in, "clean_order");
    if (cJSON_IsNumber(order))
        cJSON_AddNumberToObject(o, "clean_order", order->valuedouble);
    const char *objects[] = {"clean_policy", "mop_policy", "ground_policy", NULL};
    for (int i = 0; objects[i]; i++)
        if (cJSON_IsObject(get(in, objects[i])))
            cJSON_AddItemToObject(o, objects[i], cJSON_Duplicate(get(in, objects[i]), 1));
    return o;
}

/* Resolves a pending split/merge against the latest room list. */
static void rooms_resolve(cJSON *doc) {
    cJSON *op = get(state, "room_operation");
    if (cJSON_IsObject(op) && !strcmp(str(op, "phase", ""), "clear_unconfirmed") &&
        cJSON_IsTrue(get(doc, "available")) &&
        (!strcmp(str(doc, "map_id", ""), str(op, "map_id", ""))) &&
        strcmp(str(doc, "signature", ""), str(op, "base_signature", ""))) {
        setstr(op, "phase", "clear_changed"); save_state();
    }
    if (!cJSON_IsObject(op) || strcmp(str(op, "phase", ""), "waiting"))
        return;
    double sent = rooms_number(op, "dispatched_at", 0), now = (double)time(NULL);
    const char *phase = NULL;
    if (cJSON_IsTrue(get(doc, "available")) &&
        !strcmp(str(doc, "map_id", ""), str(op, "map_id", "")) &&
        rooms_number(doc, "received_at", 0) >= sent &&
        strcmp(str(doc, "signature", ""), str(op, "base_signature", "")))
        phase = "applied";
    else if (now - rooms_number(op, "waiting_since", sent) >= ROOMS_CONFIRM_S || now < sent)
        phase = "unconfirmed";
    if (!phase)
        return;
    setstr(op, "phase", phase);
    setnum(op, "resolved_at", now);
    event("map", !strcmp(phase, "applied")
                     ? "Robot returned a changed room list"
                     : "Updated room geometry was not observed after the request");
    save_state();
}

/* Names follow room numbers, never geometry. Restores reset all names. */
static cJSON *rooms_label_context(cJSON *context) {
    cJSON *out = cJSON_CreateObject();
    setstr(out, "map_id", str(context, "map_id", ""));
    setnum(out, "restore_at", num(get(state, "map_reset_pending"), "at", 0));
    setstr(out, "restore_uid", str(get(state, "map_reset_pending"), "operation_uid", ""));
    return out;
}
static bool rooms_label_number_present(cJSON *rooms, const char *key) {
    cJSON *room;
    cJSON_ArrayForEach(room, rooms) {
        char id[16]; snprintf(id, sizeof id, "%d", num(room, "room_id", -1));
        if (!strcmp(id, key)) return true;
    }
    return false;
}
static void rooms_apply_labels(cJSON *doc) {
    cJSON *saved = get(state, "room_labels"), *context = rooms_label_context(get(doc, "map_context"));
    cJSON *old = get(saved, "context");
    bool changed = false;
    /* Ignore extra geometry/signature fields from RC02's stored context too. */
    if (saved && (strcmp(str(old, "map_id", ""), str(context, "map_id", "")) ||
                  num(old, "restore_at", 0) != num(context, "restore_at", 0) ||
                  strcmp(str(old, "restore_uid", ""), str(context, "restore_uid", "")))) {
        cJSON_DeleteItemFromObjectCaseSensitive(state, "room_labels");
        saved = NULL; changed = true;
    }
    cJSON *names = get(saved, "names"), *entry = names ? names->child : NULL;
    while (entry) {
        cJSON *next = entry->next;
        if (entry->string && !rooms_label_number_present(get(doc, "rooms"), entry->string)) {
            cJSON_DeleteItemFromObjectCaseSensitive(names, entry->string);
            changed = true;
        }
        entry = next;
    }
    if (changed) save_state();
    cJSON *room;
    cJSON_ArrayForEach(room, get(doc, "rooms")) {
        char id[16]; snprintf(id, sizeof id, "%d", num(room, "room_id", -1));
        cJSON_DeleteItemFromObjectCaseSensitive(room, "label");
        const char *label = str(names, id, "");
        if (*label) setstr(room, "label", label);
    }
    cJSON_Delete(context);
}

static cJSON *rooms_document(void) {
    cJSON *o = cJSON_CreateObject(), *st = status_json(), *map = NULL, *snap = NULL;
    cJSON_AddBoolToObject(o, "available", false);
    cJSON_AddBoolToObject(o, "editable", false);
    setbool(o, "power_available", zigma_spatial_pair(st));
    setbool(o, "clear_available", zigma_room_clear_pair_profiles(str(st, "app_server_profile", ""),
        str(get(st, "navigation_support"), "profile", "")));
    if (!rooms_supported(st)) {
        setstr(o, "reason", "unsupported");
        goto done;
    }
    map = demo_map();
    cJSON *origin = get(map, "map_origin");
    if (!cJSON_IsTrue(get(map, "available")) || cJSON_IsTrue(get(map, "reset_pending")) ||
        !*str(map, "map_id", "") || cJSON_GetArraySize(origin) != 2 ||
        !cJSON_IsNumber(cJSON_GetArrayItem(origin, 0)) ||
        !cJSON_IsNumber(cJSON_GetArrayItem(origin, 1))) {
        setstr(o, "reason", "map_unavailable");
        goto done;
    }
    snap = rooms_snapshot();
    if (!snap || strcmp(str(snap, "map_id", ""), str(map, "map_id", ""))) {
        setstr(o, "reason", "rooms_unavailable");
        goto done;
    }
    double ox = cJSON_GetArrayItem(origin, 0)->valuedouble,
           oy = cJSON_GetArrayItem(origin, 1)->valuedouble;
    cJSON *rooms = cJSON_CreateArray(), *r;
    cJSON_ArrayForEach(r, get(snap, "room_zone_info")) {
        cJSON *room = rooms_room(r, ox, oy);
        if (!room) {
            cJSON_Delete(rooms);
            setstr(o, "reason", "rooms_malformed");
            goto done;
        }
        cJSON_AddItemToArray(rooms, room);
    }
    char signature[17];
    rooms_signature(get(snap, "room_zone_info"), signature);
    setbool(o, "available", true);
    setstr(o, "map_id", str(map, "map_id", ""));
    cJSON_AddItemToObject(o, "map_context", rooms_context(map, signature));
    cJSON_AddNumberToObject(o, "received_at", rooms_number(snap, "received_at", 0));
    cJSON_AddStringToObject(o, "signature", signature);
    cJSON_AddItemToObject(o, "rooms", rooms);
    const char *work = str(st, "working_status", "unknown");
    bool idle = !strcmp(work, "Standby") || !strcmp(work, "Hibernating") ||
                !strcmp(work, "PileCharging") || !strcmp(work, "DirCharging") ||
                !strcmp(work, "CleanDone");
    bool linked = cJSON_IsTrue(get(st, "fresh")) || (cJSON_IsTrue(get(st, "cache_available")) &&
                                                     cJSON_IsTrue(get(st, "local_link_active")));
    setbool(o, "editable", idle && linked && !strcmp(str(st, "error", ""), "NoError"));
done:
    if (cJSON_IsTrue(get(o, "available"))) rooms_apply_labels(o);
    rooms_resolve(o);
    cJSON *op = get(state, "room_operation");
    if (cJSON_IsObject(op)) {
        if (!strcmp(str(op, "phase", ""), "clear_unconfirmed") &&
            !strcmp(str(op, "map_id", ""), str(o, "map_id", "")))
            setbool(o, "editable", false);
        cJSON_AddItemToObject(o, "operation", cJSON_Duplicate(op, 1));
    }
    cJSON_Delete(snap);
    cJSON_Delete(map);
    cJSON_Delete(st);
    return o;
}

static bool rooms_has(cJSON *doc, double id) {
    cJSON *r;
    cJSON_ArrayForEach(r, get(doc, "rooms")) if (rooms_number(r, "room_id", -1) == id) return true;
    return false;
}

static bool rooms_id(cJSON *v, cJSON *doc, long *out) {
    if (!cJSON_IsNumber(v) || v->valuedouble != floor(v->valuedouble) || v->valuedouble < 0 ||
        v->valuedouble > ROOMS_MAX_ID || !rooms_has(doc, v->valuedouble))
        return false;
    *out = (long)v->valuedouble;
    return true;
}

/* room_split {room_id, line:[{x,y},{x,y}]}, room_merge {room_ids:[a,b]},
 * room_clean {rooms:[{room_id,times}]}; all carry map_context. */
static int rooms_label_update(cJSON *doc, cJSON *input, char *error, size_t cap) {
    cJSON *value = get(input, "label");
    long id;
    if (!cJSON_IsTrue(get(doc, "available")) || !rooms_id(get(input, "room_id"), doc, &id) ||
        !cJSON_Compare(get(input, "map_context"), get(doc, "map_context"), 1)) {
        snprintf(error, cap, "The map changed. Select the rooms again"); return 409;
    }
    const char *label = cJSON_IsString(value) ? value->valuestring : NULL;
    bool valid = label && strlen(label) <= 256;
    for (const unsigned char *p = (const unsigned char *)(label ? label : ""); *p; p++)
        if (*p < 32 || *p == 127) valid = false;
    if (!valid) {
        snprintf(error, cap, "Room name must be at most 256 UTF-8 bytes without control characters"); return 400;
    }
    cJSON *before = cJSON_Duplicate(state, 1), *saved = get(state, "room_labels");
    if (!saved) {
        saved = cJSON_CreateObject();
        cJSON_AddItemToObject(saved, "context", rooms_label_context(get(doc, "map_context")));
        cJSON_AddObjectToObject(saved, "names");
        cJSON_AddItemToObject(state, "room_labels", saved);
    }
    char key[16]; snprintf(key, sizeof key, "%ld", id);
    cJSON *names = get(saved, "names");
    cJSON_DeleteItemFromObjectCaseSensitive(names, key);
    if (*label) setstr(names, key, label);
    if (!save_state()) {
        cJSON_Delete(state); state = before;
        snprintf(error, cap, "Could not save room name"); return 500;
    }
    cJSON_Delete(before);
    return 200;
}

static void rooms_label_put(int fd, cJSON *input) {
    cJSON *doc = rooms_document(); char error[256];
    int code = rooms_label_update(doc, input, error, sizeof error);
    cJSON_Delete(doc);
    if (code != 200) {error_response(fd, code, error); return;}
    json_response(fd, 200, rooms_document());
}

static bool issue_rooms_document(const char *action, cJSON *body, cJSON *doc, char *err, size_t cap) {
    cJSON *context = get(body, "map_context");
    char values[ROOMS_MAX_SELECTED + 1][32], *args[ROOMS_MAX_SELECTED + 5];
    int argc = 0;
    bool ok = false, clean = !strcmp(action, "room_clean"), power = false;
    if (!cJSON_IsTrue(get(doc, "available"))) {
        snprintf(err, cap, "Rooms are not available for this robot or map");
        goto done;
    }
    if (!cJSON_IsObject(context) || !cJSON_Compare(context, get(doc, "map_context"), 1)) {
        snprintf(err, cap, "The map changed. Select the rooms again");
        goto done;
    }
    if (!cJSON_IsTrue(get(doc, "editable"))) {
        snprintf(err, cap, "The robot must be idle or docked, without errors");
        goto done;
    }
    if (!clean && !strcmp(str(get(doc, "operation"), "phase", ""), "waiting")) {
        snprintf(err, cap, "The previous room change is still waiting for the robot");
        goto done;
    }
    if (!strcmp(action, "room_clear")) {
        cJSON *prior = get(state, "room_operation");
        if (!strcmp(str(prior, "phase", ""), "clear_unconfirmed") &&
            !strcmp(str(prior, "map_id", ""), str(doc, "map_id", "")) &&
            !strcmp(str(prior, "base_signature", ""), str(doc, "signature", ""))) {
            snprintf(err, cap, "Room deletion was requested; the result and persistence are unconfirmed. Do not retry automatically.");
            goto done;
        }
        if (!cJSON_IsTrue(get(doc, "clear_available")) || !cJSON_IsTrue(get(body, "confirm"))) {
            snprintf(err, cap, "Room clearing needs a supported firmware and confirmation");
            goto done;
        }
        /* Persist the uncertain attempt before dispatch, so lost responses never
         * turn into an automatic or duplicate destructive request. */
        cJSON *before = cJSON_Duplicate(state, 1), *op = cJSON_CreateObject();
        setstr(op, "action", action); setstr(op, "phase", "clear_unconfirmed");
        setstr(op, "map_id", str(doc, "map_id", ""));
        setstr(op, "base_signature", str(doc, "signature", ""));
        setnum(op, "dispatched_at", time(NULL));
        cJSON_DeleteItemFromObjectCaseSensitive(state, "room_operation");
        cJSON_AddItemToObject(state, "room_operation", op);
        cJSON_DeleteItemFromObjectCaseSensitive(state, "room_labels");
        if (!save_state()) {
            cJSON_Delete(state); state = before;
            snprintf(err, cap, "Cannot record execution; no command sent"); goto done;
        }
        cJSON_Delete(before);
        char *clear_args[] = {(char *)zones_bin, "--rooms", "clear", NULL};
        if (run_process_timed(clear_args, NULL, 0, 5)) {
            snprintf(err, cap, "Rooms command failed or was refused; nothing confirmed"); goto done;
        }
        event("map", "Room deletion was requested; the result and persistence are unconfirmed. Do not retry automatically.");
        ok = true; goto done;
    }
    args[argc++] = (char *)zones_bin;
    args[argc++] = "--rooms";
    if (!strcmp(action, "room_split")) {
        cJSON *line = get(body, "line");
        long id;
        if (!rooms_id(get(body, "room_id"), doc, &id) || cJSON_GetArraySize(line) != 2) {
            snprintf(err, cap, "Select one room and draw a line across it");
            goto done;
        }
        cJSON *origin = get(get(doc, "map_context"), "map_origin");
        double w = rooms_number(get(doc, "map_context"), "width", 0),
               h = rooms_number(get(doc, "map_context"), "height", 0), xy[4];
        for (int i = 0; i < 4; i++) {
            cJSON *p = cJSON_GetArrayItem(line, i / 2), *v = get(p, i % 2 ? "y" : "x");
            double limit = i % 2 ? h : w;
            if (!cJSON_IsNumber(v) || !isfinite(v->valuedouble) || v->valuedouble < 0 ||
                v->valuedouble > limit) {
                snprintf(err, cap, "The split line must lie inside the map");
                goto done;
            }
            xy[i] = round((v->valuedouble - cJSON_GetArrayItem(origin, i % 2)->valuedouble) * 10.0);
        }
        if (hypot(xy[2] - xy[0], xy[3] - xy[1]) < 20) {
            snprintf(err, cap, "Draw a longer split line");
            goto done;
        }
        args[argc++] = "split";
        snprintf(values[0], sizeof values[0], "%ld", id);
        args[argc++] = values[0];
        for (int i = 0; i < 4; i++) {
            snprintf(values[i + 1], sizeof values[0], "%.0f", xy[i]);
            args[argc++] = values[i + 1];
        }
    } else if (!strcmp(action, "room_merge")) {
        cJSON *ids = get(body, "room_ids");
        long a, b;
        if (cJSON_GetArraySize(ids) != 2 || !rooms_id(cJSON_GetArrayItem(ids, 0), doc, &a) ||
            !rooms_id(cJSON_GetArrayItem(ids, 1), doc, &b) || a == b) {
            snprintf(err, cap, "Select two different rooms to merge");
            goto done;
        }
        args[argc++] = "merge";
        snprintf(values[0], sizeof values[0], "%ld", a);
        snprintf(values[1], sizeof values[1], "%ld", b);
        args[argc++] = values[0];
        args[argc++] = values[1];
    } else {
        cJSON *rooms = get(body, "rooms"), *r;
        int n = cJSON_GetArraySize(rooms);
        if (n < 1 || n > ROOMS_MAX_SELECTED) {
            snprintf(err, cap, "Select 1 to %d rooms", ROOMS_MAX_SELECTED);
            goto done;
        }
        args[argc++] = "clean";
        int i = 0;
        cJSON_ArrayForEach(r, rooms) {
            long id;
            cJSON *times = get(r, "times");
            double t = cJSON_IsNumber(times) ? times->valuedouble : 1;
            if (!rooms_id(get(r, "room_id"), doc, &id) || t != floor(t) || t < 1 ||
                t > ROOMS_MAX_TIMES) {
                snprintf(err, cap, "Select existing rooms, cleaned 1 to %d times", ROOMS_MAX_TIMES);
                goto done;
            }
            if (get(r, "fan_power")) {
                if (!rp_int(r, "fan_power", 1, 3) || !cJSON_IsTrue(get(doc, "power_available"))) {
                    snprintf(err, cap, "Per-room power must be 1..3 and supported by this native pair");
                    goto done;
                }
                power = true;
            }
            snprintf(values[i], sizeof values[i], "%ld:%.0f", id, t);
            args[argc++] = values[i++];
        }
    }
    args[argc] = NULL;
    cJSON *baseline = clean ? status_json() : NULL;
    double dispatched_at = (double)time(NULL);
    /* Split/merge run prepare, edit and save in the helper (see rooms_edit). */
    int rc;
    if (power) {
        char file[600]; snprintf(file, sizeof file, "%s/.room-power-XXXXXX", data_dir);
        int fd = mkstemp(file); cJSON *plan = cJSON_CreateObject();
        cJSON_AddItemToObject(plan, "map_context", cJSON_Duplicate(context, 1));
        cJSON_AddItemToObject(plan, "rooms", cJSON_Duplicate(get(body, "rooms"), 1));
        char *json = cJSON_PrintUnformatted(plan); cJSON_Delete(plan);
        bool written = fd >= 0 && json; size_t sent = 0, length = json ? strlen(json) : 0;
        if (fd >= 0) fcntl(fd, F_SETFD, FD_CLOEXEC);
        while (written && sent < length) {
            ssize_t n = write(fd, json + sent, length - sent);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) written = false; else sent += (size_t)n;
        }
        free(json); if (fd >= 0 && close(fd)) written = false;
        char *power_args[] = {(char *)zones_bin, "--rooms", "power-plan", file, NULL};
        rc = written ? run_process_timed(power_args, NULL, 0, 60) : -1;
        if (fd >= 0) unlink(file);
    } else rc = clean ? run_process(args, NULL, 0) : run_process_timed(args, NULL, 0, 25);
    if (!clean && (rc == 3 || rc == 4)) {
        cJSON *op = cJSON_CreateObject();
        setstr(op, "action", action);
        setstr(op, "phase", rc == 3 ? "unchanged" : "unsaved");
        setstr(op, "map_id", str(doc, "map_id", ""));
        setnum(op, "dispatched_at", (double)time(NULL));
        setnum(op, "resolved_at", (double)time(NULL));
        cJSON_DeleteItemFromObjectCaseSensitive(state, "room_operation");
        cJSON_AddItemToObject(state, "room_operation", op);
        event("map", rc == 3 ? "Robot kept the rooms unchanged; nothing saved"
                             : "Rooms changed on the robot, but saving them was not confirmed");
        save_state();
        snprintf(err, cap, "%s",
                 rc == 3 ? (!strcmp(action, "room_split")
                                ? "The robot did not split the room. Draw the line across the "
                                  "whole room, from wall to wall"
                                : "The robot did not merge these rooms. Select two rooms that "
                                  "touch")
                         : "The rooms changed, but the robot did not confirm saving them. "
                           "Check the map before cleaning");
        goto done;
    }
    if (rc) {
        cJSON_Delete(baseline);
        snprintf(err, cap, "%s", power ? "Room power setup or dispatch failed or is uncertain; do not retry automatically" : "Rooms command failed or was refused; nothing confirmed");
        goto done;
    }
    if (clean) {
        cf_begin(action, baseline);
        cJSON_Delete(baseline);
        event("command", "Room cleaning dispatched; waiting for robot feedback");
    } else {
        cJSON *op = cJSON_CreateObject();
        setstr(op, "action", action);
        setstr(op, "phase", "waiting");
        setstr(op, "map_id", str(doc, "map_id", ""));
        setstr(op, "base_signature", str(doc, "signature", ""));
        setnum(op, "dispatched_at", dispatched_at);
        setnum(op, "waiting_since", (double)time(NULL));
        cJSON_DeleteItemFromObjectCaseSensitive(state, "room_operation");
        cJSON_AddItemToObject(state, "room_operation", op);
        event("map", "Room edit response received; waiting for updated room geometry");
        save_state();
    }
    ok = true;
done:
    cJSON_Delete(doc);
    return ok;
}
static bool issue_rooms(const char *action, cJSON *body, char *err, size_t cap) {
    return issue_rooms_document(action, body, rooms_document(), err, cap);
}
#endif
