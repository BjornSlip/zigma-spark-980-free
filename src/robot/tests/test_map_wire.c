#define main observe_program_main
#include "../src/zigma_observe.c"
#undef main
#include <assert.h>

int main(void) {
    cJSON *native = cJSON_Parse(
        "{\"forbidden_zone_info\":[{\"x\":[-253.00001525878906,253.5,253.02,-253.5],"
        "\"y\":[0,1,2,3],\"can_clean\":false,\"can_mop\":false}]}");
    cJSON *geometry = cJSON_Parse("{\"map_origin\":[300,10]}");
    assert(native && geometry);
    assert(geometry_zones(native, geometry) == geometry);
    cJSON *points = get(cJSON_GetArrayItem(get(geometry, "zones"), 0), "points");
    const double expected[] = {46.99998474121094, 553.5, 553.02, 46.5};
    for (int i = 0; i < 4; i++)
        assert(fabs(get(cJSON_GetArrayItem(points, i), "x")->valuedouble - expected[i]) < 1e-10);
    assert(cJSON_GetArrayItem(get(cJSON_GetArrayItem(get(native, "forbidden_zone_info"), 0), "x"),
                              0)->valuedouble == -253.00001525878906);
    cJSON_Delete(native);
    cJSON_Delete(geometry);
    cJSON *encoded = cJSON_CreateString("Gw=="); /* 0,1,2,3 */
    cJSON *cells = raster_cells(encoded, 2, 2);
    assert(cells && cJSON_IsRaw(cells));
    char *wire = cJSON_PrintUnformatted(cells);
    assert(wire && !strcmp(wire, "[0,1,2,3]"));
    cJSON *decoded = cJSON_Parse(wire);
    assert(cJSON_IsArray(decoded) && cJSON_GetArraySize(decoded) == 4);
    char *cached = raster_wire;
    cJSON *same = raster_cells(encoded, 2, 2);
    assert(same && raster_wire == cached);
    cJSON_Delete(encoded);
    encoded = cJSON_CreateString("/w==");
    cJSON *changed = raster_cells(encoded, 2, 2);
    assert(changed && !strcmp(changed->valuestring, "[3,3,3,3]"));
    cJSON_Delete(encoded);
    encoded = cJSON_CreateString("bad");
    assert(!raster_cells(encoded, 2, 2));
    cJSON_Delete(encoded);
    cJSON_Delete(changed);
    cJSON_Delete(same);
    cJSON_Delete(cells);
    cJSON_Delete(decoded);
    free(wire);
    free(raster_wire);
    free(raster_source);
    raster_wire = NULL;
    raster_source = NULL;
    puts("PASS: lossless bounded raster wire cache reuses unchanged cells and invalidates changes");
    return 0;
}
