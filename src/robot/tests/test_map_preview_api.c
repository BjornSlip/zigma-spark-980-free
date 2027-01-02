/* Local helper fixture only: full-sized previews must survive both API paths. */
#define main agent_program_main
#include "../src/zigma_agent.c"
#undef main
#include <assert.h>

int main(void) {
    char folder[] = "/tmp/map-preview-api.XXXXXX";
    assert(mkdtemp(folder));
    char helper[1024], payload[1024], script[1200];
    snprintf(helper, sizeof helper, "%s/helper", folder);
    snprintf(payload, sizeof payload, "%s/preview.json", folder);
    const size_t count = ZIGMA_MAP_MAX_CELLS * 2u;
    char *pixels = malloc(count + 1);
    assert(pixels);
    memset(pixels, '7', count);
    pixels[count] = 0;
    cJSON *fixture = cJSON_CreateObject();
    setstr(fixture, "id", "1");
    setnum(fixture, "preview_width", 1000);
    setnum(fixture, "preview_height", 1000);
    setnum(fixture, "preview_step", 1);
    setstr(fixture, "pixels", pixels);
    free(pixels);
    char *wire = cJSON_PrintUnformatted(fixture);
    assert(wire && strlen(wire) < ZIGMA_MAP_PREVIEW_CAP && strlen(wire) > 400000);
    assert(atomic_write(payload, wire));
    free(wire);
    cJSON_Delete(fixture);
    snprintf(script, sizeof script, "#!/bin/sh\nexec cat '%s'\n", payload);
    assert(atomic_write(helper, script) && !chmod(helper, 0700));
    maps_bin = helper;
    maps_dir = folder;
    map_library_dir = folder;
    cJSON *out = saved_maps("1");
    assert(out && strlen(str(out, "pixels", "")) == count);
    assert(num(out, "preview_step", 0) == 1);
    cJSON_Delete(out);
    cJSON *input = cJSON_CreateObject();
    out = map_library("preview", input);
    assert(out && strlen(str(out, "pixels", "")) == count);
    cJSON_Delete(out);
    cJSON_Delete(input);
    assert(!unlink(helper) && !unlink(payload) && !rmdir(folder));
    puts("Map preview API PASS: native and library previews retain all 1000000 cells without "
         "truncation");
    return 0;
}
