#ifndef ZIGMA_ROOM_PLAN_H
#define ZIGMA_ROOM_PLAN_H
#include "cJSON.h"
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static inline cJSON *rp_get(const cJSON *o, const char *k) {
    return cJSON_GetObjectItemCaseSensitive(o, k);
}

static inline const char *rp_str(const cJSON *o, const char *k) {
    cJSON *v = rp_get(o, k);
    return cJSON_IsString(v) ? v->valuestring : "";
}

static inline bool rp_int(const cJSON *o, const char *k, int lo, int hi) {
    cJSON *v = rp_get(o, k);
    return cJSON_IsNumber(v) && isfinite(v->valuedouble) &&
           floor(v->valuedouble) == v->valuedouble && v->valuedouble >= lo && v->valuedouble <= hi;
}

/* FNV-1a over room ids and outlines; detects any change to the room list. */
static inline void room_plan_signature(cJSON *rooms, char out[17]) {
    unsigned long long h = 1469598103934665603ULL;
    cJSON *r;
    cJSON_ArrayForEach(r, rooms) {
        /* Geometry only: result documents repeat rooms with other policy fields. */
        cJSON *g = cJSON_CreateArray();
        cJSON_AddItemToArray(g, cJSON_Duplicate(cJSON_GetObjectItemCaseSensitive(r, "room_id"), 1));
        cJSON_AddItemToArray(
            g, cJSON_Duplicate(cJSON_GetObjectItemCaseSensitive(r, "room_point_x"), 1));
        cJSON_AddItemToArray(
            g, cJSON_Duplicate(cJSON_GetObjectItemCaseSensitive(r, "room_point_y"), 1));
        char *s = cJSON_PrintUnformatted(g);
        cJSON_Delete(g);
        for (const char *p = s ? s : ""; *p; p++)
            h = (h ^ (unsigned char)*p) * 1099511628211ULL;
        free(s);
        h = (h ^ 0xff) * 1099511628211ULL;
    }
    snprintf(out, 17, "%016llx", h);
}

static inline bool room_plan_matches(cJSON *snapshot, cJSON *context) {
    char signature[17];
    room_plan_signature(rp_get(snapshot, "room_zone_info"), signature);
    return *rp_str(context, "map_id") &&
           !strcmp(rp_str(snapshot, "map_id"), rp_str(context, "map_id")) &&
           !strcmp(signature, rp_str(context, "room_signature"));
}

static inline bool room_plan_policy_valid(cJSON *room) {
    cJSON *c = rp_get(room, "clean_policy"), *m = rp_get(room, "mop_policy"),
          *g = rp_get(room, "ground_policy");
    const char *fan = rp_str(c, "noisy"), *water = rp_str(m, "water_rate");
    return rp_int(c, "times", 0, 3) &&
           (!strcmp(fan, "Quiet") || !strcmp(fan, "Normal") || !strcmp(fan, "Strong")) &&
           cJSON_IsBool(rp_get(c, "clean_on")) && rp_int(m, "times", 0, 3) &&
           (!strcmp(water, "Low") || !strcmp(water, "Default") || !strcmp(water, "High") ||
            !strcmp(water, "Max")) &&
           cJSON_IsBool(rp_get(m, "ymop_mode")) && cJSON_IsBool(rp_get(m, "mop_on")) &&
           cJSON_IsBool(rp_get(g, "cliff_enable"));
}

/* Preserve every native policy; change only explicitly requested fan values. */
static inline cJSON *room_plan_policies(cJSON *snapshot, cJSON *plan) {
    cJSON *selected = rp_get(plan, "rooms"), *rooms = rp_get(snapshot, "room_zone_info");
    if (!room_plan_matches(snapshot, rp_get(plan, "map_context")) || !cJSON_IsArray(selected) ||
        cJSON_GetArraySize(selected) < 1 || cJSON_GetArraySize(selected) > 16 ||
        !cJSON_IsArray(rooms) || cJSON_GetArraySize(rooms) > 64)
        return NULL;
    cJSON *a, *b;
    cJSON_ArrayForEach(a, selected) {
        if (!rp_int(a, "room_id", 0, 255) || !rp_int(a, "times", 1, 3) ||
            (rp_get(a, "fan_power") && !rp_int(a, "fan_power", 1, 3)))
            return NULL;
        for (b = a->next; b; b = b->next)
            if (cJSON_Compare(rp_get(a, "room_id"), rp_get(b, "room_id"), 1))
                return NULL;
        bool found = false;
        cJSON_ArrayForEach(b, rooms) if (cJSON_Compare(rp_get(a, "room_id"), rp_get(b, "room_id"),
                                                       1)) found = true;
        if (!found)
            return NULL;
    }
    cJSON *out = cJSON_CreateArray();
    if (!out)
        return NULL;
    cJSON_ArrayForEach(a, rooms) {
        if (!rp_int(a, "room_id", 0, 255) || !room_plan_policy_valid(a))
            goto fail;
        for (b = a->next; b; b = b->next)
            if (cJSON_Compare(rp_get(a, "room_id"), rp_get(b, "room_id"), 1))
                goto fail;
        cJSON *r = cJSON_CreateObject();
        cJSON_AddItemToObject(r, "room_id", cJSON_Duplicate(rp_get(a, "room_id"), 1));
        const char *keys[] = {"clean_policy", "mop_policy", "ground_policy", NULL};
        for (int i = 0; keys[i]; i++)
            cJSON_AddItemToObject(r, keys[i], cJSON_Duplicate(rp_get(a, keys[i]), 1));
        cJSON_ArrayForEach(
            b, selected) if (cJSON_Compare(rp_get(a, "room_id"), rp_get(b, "room_id"), 1) &&
                             rp_get(b, "fan_power")) {
            static const char *names[] = {"Quiet", "Normal", "Strong"};
            cJSON *c = rp_get(r, "clean_policy");
            cJSON_DeleteItemFromObjectCaseSensitive(c, "noisy");
            cJSON_AddStringToObject(c, "noisy", names[rp_get(b, "fan_power")->valueint - 1]);
        }
        if (!rp_int(r, "room_id", 0, 255) || !room_plan_policy_valid(r)) {
            cJSON_Delete(r);
            goto fail;
        }
        if (!cJSON_AddItemToArray(out, r)) {
            cJSON_Delete(r);
            goto fail;
        }
    }
    return out;
fail:
    cJSON_Delete(out);
    return NULL;
}

static inline bool room_plan_readback(cJSON *snapshot, cJSON *context, cJSON *policies) {
    cJSON *rooms = rp_get(snapshot, "room_zone_info");
    if (!room_plan_matches(snapshot, context) ||
        cJSON_GetArraySize(rooms) != cJSON_GetArraySize(policies))
        return false;
    cJSON *wanted, *got;
    cJSON_ArrayForEach(wanted, policies) {
        got = NULL;
        cJSON *r;
        cJSON_ArrayForEach(r, rooms) if (cJSON_Compare(rp_get(wanted, "room_id"),
                                                       rp_get(r, "room_id"), 1)) got = r;
        if (!got)
            return false;
        const char *keys[] = {"clean_policy", "mop_policy", "ground_policy", NULL};
        for (int i = 0; keys[i]; i++)
            if (!cJSON_Compare(rp_get(wanted, keys[i]), rp_get(got, keys[i]), 1))
                return false;
    }
    return true;
}

struct room_power_ops {
    cJSON *(*query)(void *, unsigned);
    bool (*save)(void *, const char *);
    bool (*mode)(void *);
    bool (*ready)(void *);
    bool (*start)(void *, cJSON *);
};

/* No retries and no movement before correlated save + complete policy readback.
 * Callbacks own native transport; host tests use harmless in-memory callbacks. */
static inline int room_power_execute(cJSON *plan, const struct room_power_ops *ops, void *opaque) {
    int rc = 1;
    cJSON *before = ops->query(opaque, 1), *policies = NULL, *after = NULL, *request = NULL;
    if (!before || !(policies = room_plan_policies(before, plan)))
        goto done;
    request = cJSON_CreateObject();
    cJSON_AddStringToObject(request, "ProtocolVersion", "1.0");
    cJSON_AddStringToObject(request, "cmd", "save_zone_info");
    cJSON_AddItemToObject(request, "data", cJSON_Duplicate(policies, 1));
    cJSON_AddObjectToObject(request, "extend");
    char *wire = cJSON_PrintUnformatted(request);
    bool unchanged = room_plan_readback(before, rp_get(plan, "map_context"), policies);
    bool saved = ops->ready(opaque) &&
                 (unchanged || (wire && strlen(wire) < 3950 && ops->save(opaque, wire)));
    free(wire);
    if (!saved)
        goto done;
    after = ops->query(opaque, 3);
    if (!after || !room_plan_readback(after, rp_get(plan, "map_context"), policies))
        goto done;
    if (!ops->mode(opaque))
        goto done;
    cJSON_Delete(after);
    after = ops->query(opaque, 5);
    if (!after || !room_plan_readback(after, rp_get(plan, "map_context"), policies) ||
        !ops->ready(opaque))
        goto done;
    if (!ops->start(opaque, rp_get(plan, "rooms")))
        goto done;
    rc = 0;
done:
    cJSON_Delete(before);
    cJSON_Delete(policies);
    cJSON_Delete(after);
    cJSON_Delete(request);
    return rc;
}
#endif
