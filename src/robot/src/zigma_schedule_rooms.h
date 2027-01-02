/* Persistent schedules use numeric IDs only; geometry is resolved at execution. */
static bool schedule_rooms_valid(cJSON *job) {
    const char *map = str(job, "room_map_id", "");
    if (!*map || strlen(map) > 32 || strspn(map, "0123456789") != strlen(map))
        return false;
    cJSON *overrides = get(job, "room_overrides"), *r;
    if (!cJSON_IsArray(overrides) || cJSON_GetArraySize(overrides) > 16)
        return false;
    bool seen[256] = {0};
    cJSON_ArrayForEach(r, overrides) {
        cJSON *id = get(r, "room_id"), *times = get(r, "times"), *fan = get(r, "fan_power");
        if (!cJSON_IsObject(r) || !cJSON_IsNumber(id) || id->valuedouble != id->valueint ||
            id->valueint < 0 || id->valueint > 255 || seen[id->valueint] ||
            !cJSON_IsNumber(times) || times->valuedouble != times->valueint ||
            times->valueint < 0 || times->valueint > 3 ||
            (fan && (!cJSON_IsNumber(fan) || fan->valuedouble != fan->valueint ||
                     fan->valueint < 1 || fan->valueint > 3)))
            return false;
        seen[id->valueint] = true;
    }
    cJSON *order = get(job, "room_order");
    if (order) {
        if (!cJSON_IsArray(order) || cJSON_GetArraySize(order) > 16)
            return false;
        memset(seen, 0, sizeof seen);
        cJSON_ArrayForEach(r, order) {
            if (!cJSON_IsNumber(r) || r->valuedouble != r->valueint || r->valueint < 0 ||
                r->valueint > 255 || seen[r->valueint])
                return false;
            seen[r->valueint] = true;
        }
    }
    return true;
}

static cJSON *schedule_rooms_overrides(cJSON *job) {
    cJSON *out = cJSON_CreateArray(), *r;
    for (int id = 0; id <= 255; id++) {
        cJSON_ArrayForEach(r, get(job, "room_overrides")) {
            if (num(r, "room_id", -1) != id || (num(r, "times", 1) == 1 && !get(r, "fan_power")))
                continue;
            cJSON *row = cJSON_CreateObject();
            setnum(row, "room_id", id);
            setnum(row, "times", num(r, "times", 1));
            if (num(r, "times", 1) > 0 && get(r, "fan_power"))
                setnum(row, "fan_power", num(r, "fan_power", 0));
            cJSON_AddItemToArray(out, row);
        }
    }
    return out;
}

/* No helper calls here: failure cannot start a partial selection or fall back
 * to global cleaning. The caller owns the returned request. */
static cJSON *schedule_rooms_plan(cJSON *job, cJSON *doc) {
    cJSON *rooms = get(doc, "rooms"), *overrides = get(job, "room_overrides"), *r, *o;
    int count = cJSON_GetArraySize(rooms);
    if (!schedule_rooms_valid(job) || !cJSON_IsTrue(get(doc, "available")) ||
        !cJSON_IsTrue(get(doc, "editable")) || !cJSON_IsObject(get(doc, "map_context")) ||
        strcmp(str(job, "room_map_id", ""), str(get(doc, "map_context"), "map_id", "")) ||
        !cJSON_IsArray(rooms) || count < 1 || count > 16 ||
        !strcmp(str(get(doc, "operation"), "phase", ""), "waiting") ||
        !strcmp(str(get(doc, "operation"), "phase", ""), "unsaved"))
        return NULL;
    bool present[256] = {0};
    cJSON_ArrayForEach(r, rooms) {
        cJSON *id = get(r, "room_id");
        if (!cJSON_IsNumber(id) || id->valuedouble != id->valueint || id->valueint < 0 ||
            id->valueint > 255 || present[id->valueint])
            return NULL;
        present[id->valueint] = true;
    }
    cJSON_ArrayForEach(o, overrides) {
        if (!present[(int)num(o, "room_id", -1)] ||
            (num(o, "times", 1) > 0 && get(o, "fan_power") &&
             !cJSON_IsTrue(get(doc, "power_available"))))
            return NULL;
    }
    cJSON *order = get(job, "room_order"), *id;
    cJSON_ArrayForEach(id, order) {
        if (!present[id->valueint])
            return NULL;
    }
    /* Explicit IDs first; newly discovered rooms retain their reported order
     * at the end. Older schedules without room_order keep their behavior. */
    int sequence[16], length = 0;
    bool ordered[256] = {0};
    cJSON_ArrayForEach(id, order) {
        sequence[length++] = id->valueint;
        ordered[id->valueint] = true;
    }
    cJSON_ArrayForEach(r, rooms) {
        int room_id = (int)num(r, "room_id", -1);
        if (!ordered[room_id])
            sequence[length++] = room_id;
    }
    cJSON *request = cJSON_CreateObject(), *selection = cJSON_AddArrayToObject(request, "rooms");
    cJSON_AddItemToObject(request, "map_context", cJSON_Duplicate(get(doc, "map_context"), 1));
    for (int i = 0; i < length; i++) {
        cJSON *row = cJSON_CreateObject();
        setnum(row, "room_id", sequence[i]);
        setnum(row, "times", 1);
        cJSON_ArrayForEach(o, overrides) if (num(o, "room_id", -1) == sequence[i]) {
            setnum(row, "times", num(o, "times", 1));
            if (get(o, "fan_power"))
                setnum(row, "fan_power", num(o, "fan_power", 0));
        }
        /* Zero is a scheduler exclusion, never a native cleaning count. */
        if (num(row, "times", 1) == 0)
            cJSON_Delete(row);
        else
            cJSON_AddItemToArray(selection, row);
    }
    if (!cJSON_GetArraySize(selection)) {
        cJSON_Delete(request);
        return NULL;
    }
    return request;
}
