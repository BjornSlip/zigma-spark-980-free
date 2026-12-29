#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "cJSON.h"
#include "../src/zigma_system_metrics.h"

static void fixture(const char *dir, const char *name, const char *text) {
    char path[512];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "w");
    assert(f);
    assert(fputs(text, f) >= 0);
    assert(!fclose(f));
}

static double value(cJSON *o, const char *key) {
    cJSON *n = cJSON_GetObjectItemCaseSensitive(o, key);
    assert(cJSON_IsNumber(n));
    return n->valuedouble;
}

int main(void) {
    char dir[] = "/tmp/system-metrics-XXXXXX", path[512];
    assert(mkdtemp(dir));
    fixture(dir, "uptime", "90061.9 1000\n");
    fixture(dir, "loadavg", "1.25 2.50 3.75 4/50 123\n");
    fixture(dir, "meminfo", "MemTotal: 10000 kB\nMemAvailable: 6000 kB\nMemFree: 1 kB\n");
    cJSON *o = system_metrics_read(dir, dir);
    assert(value(o, "uptime_s") == 90061);
    assert(value(cJSON_GetObjectItem(o, "ram"), "available_bytes") == 6000 * 1024);
    assert(!cJSON_IsTrue(cJSON_GetObjectItem(cJSON_GetObjectItem(o, "ram"), "estimated")));
    assert(cJSON_GetArrayItem(cJSON_GetObjectItem(o, "loadavg"), 2)->valuedouble == 3.75);
    cJSON *disk = cJSON_GetObjectItem(o, "storage");
    assert(value(disk, "used_bytes") <= value(disk, "total_bytes"));
    cJSON_Delete(o);
    fixture(dir, "meminfo",
            "MemTotal: 10000 kB\nMemFree: 1000 kB\nBuffers: 500 kB\nCached: 2000 kB\nSReclaimable: "
            "300 kB\nShmem: 100 kB\n");
    o = system_metrics_read(dir, "/nonexistent-zigma-metrics");
    assert(value(cJSON_GetObjectItem(o, "ram"), "available_bytes") == 3700 * 1024);
    assert(cJSON_IsTrue(cJSON_GetObjectItem(cJSON_GetObjectItem(o, "ram"), "estimated")));
    assert(!cJSON_GetObjectItem(o, "storage"));
    cJSON_Delete(o);
    fixture(dir, "uptime", "nan\n");
    fixture(dir, "loadavg", "bad\n");
    fixture(dir, "meminfo", "MemTotal: 100 kB\nMemAvailable: 200 kB\n");
    o = system_metrics_read(dir, dir);
    assert(!cJSON_GetObjectItem(o, "uptime_s") && !cJSON_GetObjectItem(o, "loadavg"));
    assert(value(cJSON_GetObjectItem(o, "ram"), "available_bytes") == 100 * 1024);
    cJSON_Delete(o);
    system_cpu_sample cpu = {0};
    o = cJSON_CreateObject();
    fixture(dir, "stat", "cpu 100 0 100 700 100 0 0 0 9000 9000\n");
    system_cpu_update(o, dir, &cpu, 0);
    assert(!cJSON_GetObjectItem(o, "cpu_usage_percent"));
    fixture(dir, "stat", "cpu 140 0 120 730 110 0 0 0 9999 9999\n");
    system_cpu_update(o, dir, &cpu, 5);
    assert(value(o, "cpu_usage_percent") == 60);
    assert(value(o, "cpu_sample_s") == 5);
    fixture(dir, "stat", "cpu 140 0 120 830 110 0 0 0\n");
    system_cpu_update(o, dir, &cpu, 10);
    assert(value(o, "cpu_usage_percent") == 0);
    fixture(dir, "stat", "cpu 240 0 120 830 110 0 0 0\n");
    system_cpu_update(o, dir, &cpu, 15);
    assert(value(o, "cpu_usage_percent") == 100);
    system_cpu_update(o, dir, &cpu, 20);
    assert(!cJSON_GetObjectItem(o, "cpu_usage_percent"));
    /* Reset/wrap, missing input and clock reversal must not fabricate usage. */
    fixture(dir, "stat", "cpu 100 0 100 700 100 0 0 0\n");
    system_cpu_update(o, dir, &cpu, 25);
    assert(!cJSON_GetObjectItem(o, "cpu_usage_percent"));
    fixture(dir, "stat", "cpu 140 0 120 730 110 0 0 0\n");
    system_cpu_update(o, dir, &cpu, 30);
    assert(value(o, "cpu_usage_percent") == 60);
    fixture(dir, "stat", "cpu 150 0 120 730 100 0 0 0\n");
    system_cpu_update(o, dir, &cpu, 35);
    assert(!cJSON_GetObjectItem(o, "cpu_usage_percent"));
    fixture(dir, "stat", "cpu0 1 2 3 4\n");
    system_cpu_update(o, dir, &cpu, 40);
    assert(!cpu.valid && !cJSON_GetObjectItem(o, "cpu_usage_percent"));
    cpu = (system_cpu_sample){0};
    fixture(dir, "stat", "cpu 100 0 100 800\n");
    system_cpu_update(o, dir, &cpu, 45);
    fixture(dir, "stat", "cpu 150 0 100 850\n");
    system_cpu_update(o, dir, &cpu, 50);
    assert(value(o, "cpu_usage_percent") == 50);
    system_cpu_update(o, dir, &cpu, 49);
    assert(!cJSON_GetObjectItem(o, "cpu_usage_percent"));
    fixture(dir, "stat", "cpu 18446744073709551615 1 1 1\n");
    system_cpu_update(o, dir, &cpu, 55);
    assert(!cpu.valid && !cJSON_GetObjectItem(o, "cpu_usage_percent"));
    fixture(dir, "stat", "cpu -1 0 0 0\n");
    system_cpu_update(o, dir, &cpu, 60);
    assert(!cpu.valid);
    cJSON_Delete(o);
    o = system_metrics(dir);
    double sampled = value(o, "sampled_at");
    cJSON_DeleteItemFromObject(o, "ram");
    cJSON_Delete(o);
    o = system_metrics(dir);
    assert(cJSON_GetObjectItem(o, "ram") && value(o, "sampled_at") == sampled);
    assert(value(o, "sample_age_s") >= 0 && value(o, "sample_age_s") < 5);
    cJSON_Delete(o);
    const char *names[] = {"uptime", "loadavg", "meminfo", "stat"};
    for (unsigned i = 0; i < 4; i++) {
        snprintf(path, sizeof path, "%s/%s", dir, names[i]);
        assert(!unlink(path));
    }
    assert(!rmdir(dir));
    puts("System metrics: CPU deltas/idle/I-O/guest/reset/legacy, RAM fallback and cache PASS");
}
