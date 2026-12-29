#ifndef ZIGMA_SYSTEM_METRICS_H
#define ZIGMA_SYSTEM_METRICS_H

#include <sys/statvfs.h>
#include <limits.h>

typedef struct {
    unsigned long long ticks[8];
    double at;
    bool valid;
} system_cpu_sample;

static void system_cpu_update(cJSON *o, const char *proc, system_cpu_sample *previous, double now) {
    system_cpu_sample current = {.at = now};
    char path[512], line[512], label[16];
    cJSON_DeleteItemFromObjectCaseSensitive(o, "cpu_usage_percent");
    cJSON_DeleteItemFromObjectCaseSensitive(o, "cpu_sample_s");
    snprintf(path, sizeof path, "%s/stat", proc);
    FILE *f = fopen(path, "r");
    int fields = 0;
    if (f) {
        if (fgets(line, sizeof line, f) && !strchr(line, '-'))
            fields =
                sscanf(line, "%15s %llu %llu %llu %llu %llu %llu %llu %llu", label,
                       &current.ticks[0], &current.ticks[1], &current.ticks[2], &current.ticks[3],
                       &current.ticks[4], &current.ticks[5], &current.ticks[6], &current.ticks[7]);
        fclose(f);
    }
    /* guest/guest_nice are already included in user/nice: count only eight fields. */
    if (fields >= 5 && !strcmp(label, "cpu") && isfinite(now) && now >= 0) {
        current.valid = true;
        unsigned long long total = 0, old_total = 0;
        bool comparable = previous->valid && now > previous->at;
        for (int i = 0; i < 8; i++) {
            if (ULLONG_MAX - total < current.ticks[i]) {
                current.valid = false;
                break;
            }
            total += current.ticks[i];
            old_total += previous->ticks[i];
            if (current.ticks[i] < previous->ticks[i])
                comparable = false;
        }
        if (current.valid && comparable && total > old_total) {
            unsigned long long elapsed = total - old_total;
            unsigned long long idle =
                current.ticks[3] - previous->ticks[3] + current.ticks[4] - previous->ticks[4];
            if (idle <= elapsed) {
                cJSON_AddNumberToObject(o, "cpu_usage_percent", 100.0 * (elapsed - idle) / elapsed);
                cJSON_AddNumberToObject(o, "cpu_sample_s", now - previous->at);
            }
        }
    }
    *previous = current;
}

/* Small local reads only: no shell, process scan or extra HTTP polling. */
static cJSON *system_metrics_read(const char *proc, const char *storage) {
    cJSON *o = cJSON_CreateObject();
    char path[512], line[256], key[64];
    FILE *f;
    double seconds, a, b, c;
    snprintf(path, sizeof path, "%s/uptime", proc);
    if ((f = fopen(path, "r"))) {
        if (fscanf(f, "%lf", &seconds) == 1 && isfinite(seconds) && seconds >= 0)
            cJSON_AddNumberToObject(o, "uptime_s", floor(seconds));
        fclose(f);
    }
    snprintf(path, sizeof path, "%s/loadavg", proc);
    if ((f = fopen(path, "r"))) {
        if (fscanf(f, "%lf %lf %lf", &a, &b, &c) == 3 && isfinite(a) && isfinite(b) &&
            isfinite(c) && a >= 0 && b >= 0 && c >= 0) {
            double values[] = {a, b, c};
            cJSON_AddItemToObject(o, "loadavg", cJSON_CreateDoubleArray(values, 3));
        }
        fclose(f);
    }
    unsigned long long total = 0, available = 0, free_k = 0, buffers = 0, cached = 0, reclaim = 0,
                       shared = 0, value;
    bool has_available = false;
    snprintf(path, sizeof path, "%s/meminfo", proc);
    if ((f = fopen(path, "r"))) {
        while (fgets(line, sizeof line, f)) {
            if (sscanf(line, "%63s %llu", key, &value) != 2)
                continue;
            if (!strcmp(key, "MemTotal:"))
                total = value;
            else if (!strcmp(key, "MemAvailable:")) {
                available = value;
                has_available = true;
            } else if (!strcmp(key, "MemFree:"))
                free_k = value;
            else if (!strcmp(key, "Buffers:"))
                buffers = value;
            else if (!strcmp(key, "Cached:"))
                cached = value;
            else if (!strcmp(key, "SReclaimable:"))
                reclaim = value;
            else if (!strcmp(key, "Shmem:"))
                shared = value;
        }
        fclose(f);
    }
    if (total) {
        if (!has_available) {
            available = free_k + buffers + cached + reclaim;
            available = available > shared ? available - shared : 0;
        }
        if (available > total)
            available = total;
        cJSON *ram = cJSON_AddObjectToObject(o, "ram");
        cJSON_AddNumberToObject(ram, "total_bytes", (double)total * 1024);
        cJSON_AddNumberToObject(ram, "available_bytes", (double)available * 1024);
        cJSON_AddBoolToObject(ram, "estimated", !has_available);
    }
    struct statvfs v;
    if (!statvfs(storage, &v) && v.f_blocks && v.f_bfree <= v.f_blocks &&
        v.f_bavail <= v.f_blocks) {
        cJSON *disk = cJSON_AddObjectToObject(o, "storage");
        cJSON_AddNumberToObject(disk, "total_bytes", (double)v.f_blocks * v.f_frsize);
        cJSON_AddNumberToObject(disk, "used_bytes", (double)(v.f_blocks - v.f_bfree) * v.f_frsize);
        cJSON_AddNumberToObject(disk, "available_bytes", (double)v.f_bavail * v.f_frsize);
    }
    return o;
}

static cJSON *system_metrics(const char *storage) {
    static cJSON *cached;
    static double sampled;
    static system_cpu_sample cpu;
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    double seconds = now.tv_sec + now.tv_nsec / 1e9;
    if (!cached || seconds < sampled || seconds - sampled >= 5) {
        cJSON_Delete(cached);
        cached = system_metrics_read("/proc", storage);
        system_cpu_update(cached, "/proc", &cpu, seconds);
        cJSON_AddNumberToObject(cached, "sampled_at", time(NULL));
        sampled = seconds;
    }
    cJSON *o = cJSON_Duplicate(cached, true);
    cJSON_AddNumberToObject(o, "sample_age_s", fmax(0, seconds - sampled));
    return o;
}
#endif
