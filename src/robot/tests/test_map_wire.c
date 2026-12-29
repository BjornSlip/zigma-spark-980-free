#define main observe_program_main
#include "../src/zigma_observe.c"
#undef main
#include <assert.h>

int main(void) {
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
