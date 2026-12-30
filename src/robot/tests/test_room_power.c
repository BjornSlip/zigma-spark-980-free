#include "../src/zigma_room_plan.h"
#include <assert.h>

static cJSON *snapshot(void) {
    cJSON *o = cJSON_CreateObject(), *a = cJSON_AddArrayToObject(o, "room_zone_info");
    cJSON_AddStringToObject(o, "map_id", "16");
    for (int i = 0; i < 3; i++) {
        cJSON *r = cJSON_CreateObject();
        cJSON_AddNumberToObject(r, "room_id", i);
        cJSON *x = cJSON_AddArrayToObject(r, "room_point_x"),
              *y = cJSON_AddArrayToObject(r, "room_point_y");
        for (int n = 0; n < 3; n++) {
            cJSON_AddItemToArray(x, cJSON_CreateNumber(i * 10 + n));
            cJSON_AddItemToArray(y, cJSON_CreateNumber(n));
        }
        cJSON *c = cJSON_AddObjectToObject(r, "clean_policy");
        cJSON_AddNumberToObject(c, "times", 1);
        cJSON_AddStringToObject(c, "noisy", "Quiet");
        cJSON_AddBoolToObject(c, "clean_on", 1);
        cJSON *m = cJSON_AddObjectToObject(r, "mop_policy");
        cJSON_AddNumberToObject(m, "times", 2);
        cJSON_AddStringToObject(m, "water_rate", "High");
        cJSON_AddBoolToObject(m, "ymop_mode", 0);
        cJSON_AddBoolToObject(m, "mop_on", 0);
        cJSON *g = cJSON_AddObjectToObject(r, "ground_policy");
        cJSON_AddBoolToObject(g, "cliff_enable", 1);
        cJSON_AddItemToArray(a, r);
    }
    return o;
}

static cJSON *plan(cJSON *s, int fan) {
    cJSON *p = cJSON_CreateObject(), *c = cJSON_AddObjectToObject(p, "map_context");
    char sig[17];
    room_plan_signature(rp_get(s, "room_zone_info"), sig);
    cJSON_AddStringToObject(c, "map_id", "16");
    cJSON_AddStringToObject(c, "room_signature", sig);
    cJSON *a = cJSON_AddArrayToObject(p, "rooms"), *r = cJSON_CreateObject();
    cJSON_AddNumberToObject(r, "room_id", 0);
    cJSON_AddNumberToObject(r, "times", 2);
    cJSON_AddNumberToObject(r, "fan_power", fan);
    cJSON_AddItemToArray(a, r);
    return p;
}

struct fixture {
    cJSON *native;
    int queries, saves, modes, starts;
    int fail;
};

static cJSON *query(void *v, unsigned seq) {
    struct fixture *f = v;
    f->queries++;
    if (f->fail == 3 && seq == 3)
        return NULL;
    cJSON *o = cJSON_Duplicate(f->native, 1);
    if (f->fail == 4 && seq == 3)
        cJSON_SetValuestring(rp_get(o, "map_id"), "other");
    if (f->fail == 5 && seq == 5)
        cJSON_SetValuestring(rp_get(o, "map_id"), "other");
    return o;
}

static bool save(void *v, const char *wire) {
    struct fixture *f = v;
    f->saves++;
    if (f->fail == 1)
        return false;
    cJSON *o = cJSON_Parse(wire), *a = rp_get(o, "data"), *r;
    assert(!strcmp(rp_str(o, "cmd"), "save_zone_info"));
    int i = 0;
    cJSON_ArrayForEach(r, a) {
        cJSON *dst = cJSON_GetArrayItem(rp_get(f->native, "room_zone_info"), i++);
        const char *keys[] = {"clean_policy", "mop_policy", "ground_policy", NULL};
        for (int n = 0; keys[n]; n++) {
            cJSON_DeleteItemFromObjectCaseSensitive(dst, keys[n]);
            cJSON_AddItemToObject(dst, keys[n], cJSON_Duplicate(rp_get(r, keys[n]), 1));
        }
    }
    cJSON_Delete(o);
    return true;
}

static bool mode(void *v) {
    struct fixture *f = v;
    f->modes++;
    return f->fail != 2;
}

static bool ready(void *v) {
    return ((struct fixture *)v)->fail != 6;
}

static bool start(void *v, cJSON *rooms) {
    struct fixture *f = v;
    f->starts++;
    assert(cJSON_GetArraySize(rooms) == 1);
    assert(rp_get(cJSON_GetArrayItem(rooms, 0), "times")->valueint == 2);
    return true;
}

int main(void) {
    const struct room_power_ops ops = {query, save, mode, ready, start};
    struct fixture f = {.native = snapshot()};
    cJSON *p = plan(f.native, 3), *before = cJSON_Duplicate(f.native, 1),
          *policies = room_plan_policies(f.native, p);
    assert(policies);
    assert(!strcmp(rp_str(rp_get(cJSON_GetArrayItem(policies, 0), "clean_policy"), "noisy"),
                   "Strong"));
    assert(cJSON_Compare(
        rp_get(cJSON_GetArrayItem(policies, 0), "mop_policy"),
        rp_get(cJSON_GetArrayItem(rp_get(before, "room_zone_info"), 0), "mop_policy"), 1));
    assert(
        !strcmp(rp_str(rp_get(cJSON_GetArrayItem(policies, 1), "clean_policy"), "noisy"), "Quiet"));
    assert(room_power_execute(p, &ops, &f) == 0 && f.starts == 1 && f.saves == 1 && f.modes == 1 &&
           f.queries == 3);
    assert(room_plan_readback(f.native, rp_get(p, "map_context"), policies));
    cJSON_Delete(f.native);
    cJSON_Delete(p);
    cJSON_Delete(policies);
    cJSON_Delete(before);
    for (int fail = 1; fail <= 6; fail++) {
        f = (struct fixture){.native = snapshot(), .fail = fail};
        p = plan(f.native, 3);
        assert(room_power_execute(p, &ops, &f) != 0 && f.starts == 0);
        if (fail == 6)
            assert(!f.saves);
        cJSON_Delete(f.native);
        cJSON_Delete(p);
    }
    f = (struct fixture){.native = snapshot()};
    p = plan(f.native, 1);
    assert(!room_power_execute(p, &ops, &f) && !f.saves && f.starts == 1);
    cJSON_Delete(f.native);
    cJSON_Delete(p);
    f = (struct fixture){.native = snapshot()};
    p = plan(f.native, 4);
    assert(!room_plan_policies(f.native, p));
    assert(room_power_execute(p, &ops, &f) && !f.saves && !f.starts);
    cJSON_Delete(p);
    p = plan(f.native, 3);
    cJSON_DeleteItemFromObjectCaseSensitive(
        cJSON_GetArrayItem(rp_get(f.native, "room_zone_info"), 0), "ground_policy");
    assert(!room_plan_policies(f.native, p));
    cJSON_Delete(p);
    cJSON_Delete(f.native);
    puts("Room power PASS: preserved policies, independent fan, readback, mode, changed maps and "
         "no start after failure");
    return 0;
}
