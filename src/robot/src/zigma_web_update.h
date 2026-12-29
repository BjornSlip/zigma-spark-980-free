#ifndef ZIGMA_WEB_UPDATE_H
#define ZIGMA_WEB_UPDATE_H
#include <sys/statvfs.h>
#include "zigma_update_scripts_generated.h"

#define WU_MAX_FILE (20 * 1024 * 1024)
#define WU_MAX_TOTAL (48 * 1024 * 1024)
#define WU_CHUNK 6144
static const char *wu_base = "/root/zigma-free";
static pid_t wu_pid;
static bool language_file(const char *name);

static bool wu_name(const char *s) {
    if (!*s || *s == '/' || strlen(s) > 160 || strstr(s, "..") || strstr(s, "//"))
        return false;
    for (const char *p = s; *p; p++)
        if (!isalnum((unsigned char)*p) && !strchr("/._-+", *p))
            return false;
    return s[strlen(s) - 1] != '/';
}

static bool wu_mode(const char *mode) {
    return strlen(mode) == 4 && mode[0] == '0' &&
           mode[1] >= '0' && mode[1] <= '7' && mode[2] >= '0' && mode[2] <= '7' &&
           mode[3] >= '0' && mode[3] <= '7';
}

static bool wu_hash(const char *s) {
    if (strlen(s) != 64)
        return false;
    for (; *s; s++)
        if (!isdigit((unsigned char)*s) && (*s < 'a' || *s > 'f'))
            return false;
    return true;
}

static bool wu_stage_valid(const char *p) {
    const char *prefix = "/tmp/zigma-upgrade.";
    if (strncmp(p, prefix, strlen(prefix)) || strlen(p) != strlen(prefix) + 6)
        return false;
    for (const char *s = p + strlen(prefix); *s; s++)
        if (!isalnum((unsigned char)*s))
            return false;
    struct stat st;
    return !lstat(p, &st) && S_ISDIR(st.st_mode) && st.st_uid == geteuid() && !(st.st_mode & 077);
}

static bool wu_stage(char out[128]) {
    char pointer[1024];
    path(pointer, sizeof pointer, "web-update.json");
    char *raw = read_file(pointer, 256);
    cJSON *j = raw ? strict_json(raw) : NULL;
    free(raw);
    snprintf(out, 128, "%s", str(j, "stage", ""));
    cJSON_Delete(j);
    return wu_stage_valid(out);
}

static cJSON *wu_read(const char *stage) {
    char p[256];
    snprintf(p, sizeof p, "%s/upload.json", stage);
    char *raw = read_file(p, 131072);
    cJSON *j = raw ? strict_json(raw) : NULL;
    free(raw);
    return j;
}

static bool wu_save(const char *stage, cJSON *j) {
    char p[256];
    snprintf(p, sizeof p, "%s/upload.json", stage);
    char *raw = cJSON_PrintUnformatted(j);
    bool ok = raw && atomic_write(p, raw);
    free(raw);
    return ok;
}

static void wu_log(const char *stage, const char *message) {
    char p[256];
    snprintf(p, sizeof p, "%s/installer.log", stage);
    int fd = open(p, O_WRONLY | O_APPEND | O_CREAT | O_NOFOLLOW, 0600);
    if (fd >= 0) {
        dprintf(fd, "%ld %s\n", (long)time(NULL), message);
        close(fd);
    }
}

static char *wu_result(const char *stage) {
    char p[256];
    snprintf(p, sizeof p, "%s/result", stage);
    char *result = read_file(p, 64);
    if (result)
        return result;
    snprintf(p, sizeof p, "%s/state", stage);
    result = read_file(p, 64);
    if (!result)
        return NULL;
    result[strcspn(result, "\r\n")] = 0;
    if (!strcmp(result, "failed") || !strcmp(result, "rolled-back") ||
        !strcmp(result, "rollback-failed"))
        return result;
    if (!strcmp(result, "accepted")) {
        snprintf(p, sizeof p, "%s/done", stage);
        if (!access(p, F_OK)) {
            free(result);
            return strdup("success");
        }
    }
    free(result);
    return NULL;
}

static bool wu_busy(const char *stage, cJSON *j) {
    const char *phase = str(j, "phase", "");
    if (!strcmp(phase, "uploading") || !strcmp(phase, "preparing"))
        return true;
    if (strcmp(phase, "installing"))
        return false;
    char *result = wu_result(stage);
    bool busy = !result || !strncmp(result, "rollback-failed", 15);
    free(result);
    return busy;
}

static void wu_release_payload(const char *stage, cJSON *j);

static cJSON *wu_status(void) {
    char stage[128];
    cJSON *j = NULL;
    if (wu_stage(stage))
        j = wu_read(stage);
    cJSON *out = cJSON_CreateObject();
    setstr(out, "phase", j ? str(j, "phase", "none") : "none");
    if (j) {
        char p[256];
        char *result = wu_result(stage);
        if (result) {
            result[strcspn(result, "\r\n")] = 0;
            setstr(out, "phase", result);
            if (!strcmp(result, "success") || !strcmp(result, "rolled-back") ||
                !strcmp(result, "failed") || !strcmp(result, "incompatible") ||
                !strcmp(result, "unhealthy"))
                wu_release_payload(stage, j);
            free(result);
        } else if (wu_pid <= 0 && (!strcmp(str(j, "phase", ""), "failed") ||
                                   !strcmp(str(j, "phase", ""), "cancelled") ||
                                   !strcmp(str(j, "phase", ""), "up-to-date"))) {
            wu_release_payload(stage, j);
        }
        setstr(out, "id", str(j, "id", ""));
        setstr(out, "version", str(j, "version", ""));
        setstr(out, "log_path", "");
        snprintf(p, sizeof p, "%s/installer.log", stage);
        setstr(out, "log_path", p);
        setbool(out, "log_available", true);
        setnum(out, "changed", num(j, "changed", 0));
    }
    cJSON_Delete(j);
    return out;
}

/* Fixed roots and package-owned destinations. Manifest data never becomes shell code. */
static bool wu_target(const char *logical, char out[512]) {
    if (!wu_name(logical) || !strncmp(logical, "./", 2) || strstr(logical, "/./") ||
        !strcmp(logical + strlen(logical) - 1, "."))
        return false;
    int n = -1;
    if (!strncmp(logical, "runtime/", 8))
        n = snprintf(out, 512, "%s/%s", wu_base, logical + 8);
    else if (!strncmp(logical, "web/", 4))
        n = snprintf(out, 512, "%s/src/%s", wu_base, logical + 4);
    else if (!strncmp(logical, "bin/", 4))
        n = snprintf(out, 512, "/root/%s", logical);
    else if (!strncmp(logical, "system/", 7)) {
        const char *name = logical + 7;
        static const char *roots[] = {"root/", "etc/", "usr/", "opt/", "var/", "lib/", "bin/", "sbin/", NULL};
        for (int i = 0; roots[i]; i++)
            if (!strncmp(name, roots[i], strlen(roots[i])))
                n = snprintf(out, 512, "/%s", name);
    }
    if (n <= 0 || n >= 512 || strstr(out, ".zigma-upgrade-new") ||
        !strcmp(out, release_file))
        return false;
    if (!strncmp(out, wu_base, strlen(wu_base)) && out[strlen(wu_base)] == '/') {
        const char *relative = out + strlen(wu_base) + 1;
        static const char *reserved[] = {"data", "vendor-init", "activation", "songs", "access.token",
            "device.conf", "installer-firmware", "installer-bundle.sha256", "installer-layout",
            "installer-version.txt", "local-mode.lock", "release.json", NULL};
        for (int i = 0; reserved[i]; i++) {
            size_t length = strlen(reserved[i]);
            if (!strncmp(relative, reserved[i], length) &&
                (!relative[length] || relative[length] == '/')) return false;
        }
    }
    return true;
}

static cJSON *wu_capabilities(void) {
    cJSON *out = cJSON_CreateObject();
    setnum(out, "updater_version", ZIGMA_WEB_UPDATER_VERSION);
    setstr(out, "first_release", ZIGMA_WEB_UPDATER_RELEASE);
    setnum(out, "max_files", 256);
    setbool(out, "generic_files", true);
    return out;
}

static bool wu_regular_path(const char *p, bool absent) {
    char parent[512];
    if (strlen(p) >= sizeof parent) return false;
    snprintf(parent, sizeof parent, "%s", p);
    struct stat st;
    if (lstat(p, &st)) {
        if (!absent || errno != ENOENT)
            return false;
    } else if (!S_ISREG(st.st_mode))
        return false;
    for (char *slash = strrchr(parent, '/'); slash && slash != parent;
         slash = strrchr(parent, '/')) {
        *slash = 0;
        if (lstat(parent, &st)) {
            if (absent && errno == ENOENT)
                continue;
            return false;
        }
        if (!S_ISDIR(st.st_mode))
            return false;
    }
    return true;
}

static bool wu_checksum(const char *sums, const char *source, char hash[65]) {
    bool found = false;
    for (const char *p = sums; *p;) {
        const char *end = strchr(p, '\n');
        if (!end)
            end = p + strlen(p);
        size_t n = (size_t)(end - p);
        if (n < 67 || p[64] != ' ' || p[65] != ' ')
            return false;
        char h[65];
        memcpy(h, p, 64);
        h[64] = 0;
        if (!wu_hash(h))
            return false;
        if (n - 66 == strlen(source) && !memcmp(p + 66, source, n - 66)) {
            if (found)
                return false;
            memcpy(hash, h, 65);
            found = true;
        }
        p = *end ? end + 1 : end;
    }
    return found;
}

static bool wu_space(size_t needed, const char *where) {
    struct statvfs v;
    return !statvfs(where, &v) && (double)v.f_bavail * v.f_frsize >= (double)needed;
}

static bool wu_memory(size_t needed) {
    FILE *f = fopen("/proc/meminfo", "r");
    if (!f)
        return false;
    char line[256];
    unsigned long available = 0, free_memory = 0;
    while (fgets(line, sizeof line, f)) {
        unsigned long value;
        if (sscanf(line, "MemAvailable: %lu kB", &value) == 1)
            available = value;
        if (sscanf(line, "MemFree: %lu kB", &value) == 1)
            free_memory = value;
    }
    fclose(f);
    return (double)(available ? available : free_memory) * 1024 >= needed;
}

static void wu_release_payload(const char *stage, cJSON *j) {
    if (!wu_stage_valid(stage))
        return;
    char p[256];
    bool released = false;
    for (int i = 0; i <= cJSON_GetArraySize(get(j, "files")); i++) {
        const char *suffixes[] = {"data", "old.gz", "new.gz"};
        for (size_t s = 0; s < sizeof suffixes / sizeof *suffixes; s++) {
            snprintf(p, sizeof p, "%s/%d.%s", stage, i, suffixes[s]);
            if (!unlink(p))
                released = true;
        }
    }
    snprintf(p, sizeof p, "%s/probe", stage);
    if (!unlink(p))
        released = true;
    if (released)
        wu_log(stage, "Temporary working copies released; installer log retained.");
}

static bool wu_idle(void) {
    if (!strcmp(mode, "demo") || mw_pid || reset_waiting())
        return false;
    cJSON *s = status_json();
    bool ok = geometry_idle(s, false) && !strcmp(str(s, "error", ""), "NoError") &&
              (cJSON_IsTrue(get(s, "fresh")) || recent_local_link(s));
    cJSON_Delete(s);
    return ok;
}

static void wu_start(int fd, cJSON *input) {
    char previous[128];
    if (wu_stage(previous)) {
        cJSON *old = wu_read(previous);
        bool busy = wu_busy(previous, old);
        if (busy) {
            cJSON_Delete(old);
            error_response(fd, 409, "update_busy");
            return;
        }
        wu_release_payload(previous, old);
        cJSON_Delete(old);
    }
    char stage[] = "/tmp/zigma-upgrade.XXXXXX";
    if (!mkdtemp(stage)) {
        error_response(fd, 503, "update_storage");
        return;
    }
    wu_log(stage, "Upload session created. No installed files have been changed.");
    cJSON *pointer = cJSON_CreateObject();
    setstr(pointer, "stage", stage);
    char p[1024];
    path(p, sizeof p, "web-update.json");
    char *pointer_text = cJSON_PrintUnformatted(pointer);
    bool saved = pointer_text && atomic_write(p, pointer_text);
    free(pointer_text);
    cJSON_Delete(pointer);
    cJSON *session = cJSON_CreateObject();
    setstr(session, "phase", "failed");
    setstr(session, "id", stage + strlen("/tmp/zigma-upgrade."));
    wu_save(stage, session);
    const char *failure = str(input, "failure", "");
    if (!strcmp(failure, "update_zip") || !strcmp(failure, "update_checksum") ||
        !strcmp(failure, "update_manifest") || !strcmp(failure, "update_browser")) {
        wu_log(stage, failure);
        cJSON_Delete(session);
        json_response(fd, 200, wu_status());
        return;
    }
    const char *raw = str(input, "manifest", ""), *sums = str(input, "checksums", "");
    cJSON *manifest = strlen(raw) <= 262144 ? strict_json(raw) : NULL;
    cJSON *list = get(manifest, "files"), *sizes = get(input, "sizes");
    const char *error = "update_manifest";
    cJSON *plan = cJSON_CreateArray();
    if (!saved) {
        error = "update_storage";
        goto fail;
    }
    if (num(manifest, "format_version", 0) != 1 ||
        strcmp(str(manifest, "project", ""), "zigma-free") ||
        !update_tag_valid(str(manifest, "version", "")) ||
        strcmp(str(manifest, "checksums", ""), "SHA256SUMS") || !cJSON_IsArray(list) ||
        !cJSON_GetArraySize(list) || cJSON_GetArraySize(list) > 256 ||
        !cJSON_IsArray(get(manifest, "compatible_profiles")) ||
        !cJSON_GetArraySize(get(manifest, "compatible_profiles")) ||
        cJSON_GetArraySize(get(manifest, "compatible_profiles")) > 64 ||
        !cJSON_IsArray(get(manifest, "remove")) || cJSON_GetArraySize(get(manifest, "remove")) ||
        !cJSON_IsArray(get(manifest, "components")) ||
        cJSON_GetArraySize(get(manifest, "components")) > 64 || strlen(sums) > 262144)
        goto fail;
    cJSON *requirement = get(manifest, "updater_requirement");
    if (requirement) {
        cJSON *version = get(requirement, "version");
        const char *first = str(requirement, "first_release", "");
        if (!cJSON_IsObject(requirement) || !cJSON_IsNumber(version) ||
            version->valuedouble != version->valueint || version->valueint < 1 ||
            !update_tag_valid(first)) goto fail;
        if (version->valueint > ZIGMA_WEB_UPDATER_VERSION) {
            error = "update_updater_incompatible";
            setnum(session, "required_updater_version", version->valueint);
            setstr(session, "required_release", first);
            char message[256];
            snprintf(message, sizeof message,
                     "Updater %d cannot install this package. Install %s first using the PC SSH updater (requires updater %d). No installed files changed.",
                     ZIGMA_WEB_UPDATER_VERSION, first, version->valueint);
            wu_log(stage, message);
            goto fail;
        }
    }
    cJSON *roots = get(manifest, "destination_roots");
    if (strcmp(str(roots, "runtime", ""), "/root/zigma-free") ||
        strcmp(str(roots, "web", ""), "/root/zigma-free/src") ||
        strcmp(str(roots, "bin", ""), "/root/bin") ||
        (get(roots, "system") && strcmp(str(roots, "system", ""), "/")))
        goto fail;
    char expected[65], actual[65];
    if (!wu_checksum(sums, "update-manifest.json", expected))
        goto fail;
    snprintf(p, sizeof p, "%s/manifest.json", stage);
    if (!atomic_write(p, raw) || !release_digest(p, actual) || strcmp(actual, expected)) {
        error = "update_checksum";
        goto fail;
    }
    char profile_file[512];
    snprintf(profile_file, sizeof profile_file, "%s/installer-firmware", wu_base);
    errno = 0;
    char *profile = read_file(profile_file, 1024);
    bool legacy = !profile && errno == ENOENT, record_read = profile != NULL;
    bool compatible = false;
    cJSON *profile_name;
    cJSON_ArrayForEach(profile_name, get(manifest, "compatible_profiles")) {
        if (!cJSON_IsString(profile_name) || !update_tag_valid(profile_name->valuestring)) {
            free(profile);
            goto fail;
        }
    }
    if (profile) {
        profile[strcspn(profile, " \r\n\t")] = 0;
        cJSON *v;
        cJSON_ArrayForEach(
            v, get(manifest, "compatible_profiles")) if (cJSON_IsString(v) &&
                                                         !strcmp(v->valuestring, profile))
            compatible = true;
    }
    free(profile);
    if (!compatible && !legacy) {
        wu_log(stage, record_read
                          ? "Installed firmware profile is not listed in the package manifest."
                          : "Cannot read the installed firmware profile record.");
        error = "update_incompatible";
        goto fail;
    }
    if (legacy)
        wu_log(stage, "Legacy installation: installer-firmware is absent. Firmware hashes and "
                      "the detected profile will be checked before any installed file changes.");
    char *inventory_raw = read_file(release_file, 65536);
    cJSON *inventory = inventory_raw ? strict_json(inventory_raw) : NULL;
    free(inventory_raw);
    bool telegram = false;
    cJSON *v;
    cJSON_ArrayForEach(v, get(inventory, "items")) if (!strcmp(str(v, "name", ""),
                                                               "zigma-curl-arm")) telegram = true;
    bool inventory_ok = cJSON_IsArray(get(inventory, "items"));
    cJSON_Delete(inventory);
    if (!inventory_ok)
        goto fail;
    size_t total = 0, all_total = 0;
    cJSON_ArrayForEach(v, list) {
        const char *source = str(v, "source", ""), *logical = str(v, "destination", "");
        const char *permission = str(v, "mode", ""), *
            requires
        = str(v, "requires", "");
        char target[512];
        if (!wu_name(source) || !wu_target(logical, target) ||
            !wu_mode(permission) ||
            (get(v, "requires") && !cJSON_IsString(get(v, "requires"))) ||
            (*requires && strcmp(requires, "telegram")) || !wu_checksum(sums, source, expected))
            goto fail;
        cJSON *before;
        cJSON_ArrayForEach(before, list) {
            if (before == v)
                break;
            char previous_target[512];
            if (!wu_target(str(before, "destination", ""), previous_target) ||
                !strcmp(str(before, "source", ""), source) || !strcmp(previous_target, target) ||
                (!strncmp(previous_target, target, strlen(target)) && previous_target[strlen(target)] == '/') ||
                (!strncmp(target, previous_target, strlen(previous_target)) && target[strlen(previous_target)] == '/'))
                goto fail;
        }
        if (*requires && !telegram)
            continue;
        cJSON *size = get(sizes, source);
        if (!cJSON_IsNumber(size) || size->valuedouble < 0 || size->valuedouble > WU_MAX_FILE ||
            size->valuedouble != size->valueint)
            goto fail;
        all_total += (size_t)size->valueint;
        if (all_total > WU_MAX_TOTAL)
            goto fail;
        struct stat installed_stat;
        bool unchanged = wu_regular_path(target, false) && release_digest(target, actual) &&
                         !strcmp(actual, expected) && !lstat(target, &installed_stat) &&
                         (installed_stat.st_mode & 0777) == (mode_t)strtoul(permission, NULL, 8);
        if (!unchanged)
            total += (size_t)size->valueint;
        if (total > WU_MAX_TOTAL)
            goto fail;
        cJSON *row = cJSON_Duplicate(v, 1);
        setstr(row, "target", target);
        setstr(row, "sha256", expected);
        setbool(row, "unchanged", unchanged);
        setnum(row, "size", size->valueint);
        cJSON_AddItemToArray(plan, row);
    }
    if (!wu_space(total * 3 + 8 * 1024 * 1024, "/tmp") || !wu_memory(total * 3 + 8 * 1024 * 1024)) {
        error = "update_storage";
        goto fail;
    }
    setstr(session, "version", str(manifest, "version", ""));
    setstr(session, "phase", "uploading");
    cJSON_AddItemToObject(session, "files", plan);
    plan = NULL;
    cJSON_AddItemToObject(session, "components", cJSON_Duplicate(get(manifest, "components"), 1));
    cJSON_AddItemToObject(session, "compatible_profiles",
                          cJSON_Duplicate(get(manifest, "compatible_profiles"), 1));
    if (!wu_save(stage, session)) {
        error = "update_storage";
        goto fail;
    }
    wu_log(stage, "Manifest and metadata checksum verified; receiving runtime files. "
                  "Firmware hashes will be checked before installation.");
    cJSON_Delete(manifest);
    cJSON_Delete(session);
    cJSON *out = wu_status(), *saved_session = wu_read(stage);
    cJSON_AddItemToObject(out, "files", cJSON_Duplicate(get(saved_session, "files"), 1));
    cJSON_Delete(saved_session);
    json_response(fd, 200, out);
    return;
fail:
    setstr(session, "phase", "failed");
    wu_save(stage, session);
    wu_log(stage, error);
    cJSON *rejection = cJSON_CreateObject();
    setstr(rejection, "error", error);
    if (!strcmp(error, "update_updater_incompatible")) {
        setnum(rejection, "updater_version", ZIGMA_WEB_UPDATER_VERSION);
        setnum(rejection, "required_updater_version", num(session, "required_updater_version", 0));
        setstr(rejection, "required_release", str(session, "required_release", ""));
    }
    cJSON_Delete(plan);
    cJSON_Delete(session);
    cJSON_Delete(manifest);
    json_response(fd, 400, rejection);
}

static int wu_nibble(char c) {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

static void wu_chunk(int fd, const char *stage, cJSON *j, cJSON *input) {
    int index = num(input, "index", -1), offset = num(input, "offset", -1);
    cJSON *row = cJSON_GetArrayItem(get(j, "files"), index);
    const char *hex = str(input, "data", "");
    size_t length = strlen(hex);
    if (strcmp(str(j, "phase", ""), "uploading") || !row || cJSON_IsTrue(get(row, "unchanged")) ||
        offset < 0 || !length || length > WU_CHUNK * 2 || length % 2 ||
        offset > num(row, "size", 0) - (int)(length / 2)) {
        wu_log(stage, "Fragment rejected: invalid index, offset or size.");
        error_response(fd, 400, "update_chunk");
        return;
    }
    unsigned char bytes[WU_CHUNK];
    for (size_t i = 0; i < length / 2; i++) {
        int a = wu_nibble(hex[i * 2]), b = wu_nibble(hex[i * 2 + 1]);
        if (a < 0 || b < 0) {
            error_response(fd, 400, "update_chunk");
            return;
        }
        bytes[i] = (unsigned char)((a << 4) | b);
    }
    char p[256];
    snprintf(p, sizeof p, "%s/%d.data", stage, index);
    int file = open(p, O_RDWR | O_CREAT | O_NOFOLLOW | O_NONBLOCK, 0600);
    struct stat st;
    bool ok = file >= 0 && !fstat(file, &st) && S_ISREG(st.st_mode);
    if (ok && st.st_size == offset) {
        size_t written = 0;
        while (written < length / 2) {
            ssize_t n =
                pwrite(file, bytes + written, length / 2 - written, offset + (off_t)written);
            if (n <= 0) {
                ok = false;
                break;
            }
            written += (size_t)n;
        }
    } else if (ok && st.st_size >= offset + (off_t)(length / 2)) {
        unsigned char before[WU_CHUNK];
        ok = pread(file, before, length / 2, offset) == (ssize_t)(length / 2) &&
             !memcmp(before, bytes, length / 2);
    } else
        ok = false;
    if (file >= 0)
        close(file);
    if (!ok) {
        wu_log(stage, "Fragment rejected: offset or retry bytes do not match.");
        error_response(fd, 409, "update_chunk");
        return;
    }
    if (offset + length / 2 == (size_t)num(row, "size", 0)) {
        char message[256];
        snprintf(message, sizeof message, "Received source %s", str(row, "source", ""));
        wu_log(stage, message);
    }
    cJSON *out = cJSON_CreateObject();
    setnum(out, "offset", offset + length / 2);
    json_response(fd, 200, out);
}

static int wu_command(char *const args[], const char *output) {
    pid_t pid = fork();
    if (pid < 0)
        return -1;
    if (!pid) {
        int out = open(output, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0600);
        if (out < 0 || dup2(out, STDOUT_FILENO) < 0)
            _exit(126);
        long limit = sysconf(_SC_OPEN_MAX);
        if (limit < 0)
            limit = 1024;
        for (int i = 3; i < limit; i++)
            close(i);
        execvp(args[0], args);
        _exit(127);
    }
    int status;
    for (int n = 0; n < 300; n++) {
        pid_t done = waitpid(pid, &status, WNOHANG);
        if (done == pid)
            return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
        if (done < 0)
            return -1;
        struct timespec delay = {0, 100000000};
        nanosleep(&delay, NULL);
    }
    kill(pid, SIGKILL);
    waitpid(pid, &status, 0);
    return -1;
}

static bool wu_pack(const char *stage, int index, const char *direction, const char *source) {
    char p[256];
    snprintf(p, sizeof p, "%s/%d.%s.gz", stage, index, direction);
    char *args[] = {"gzip", "-c", "--", (char *)source, NULL};
    return wu_command(args, p) == 0;
}

static bool wu_copy(const char *source, const char *destination) {
    int from = open(source, O_RDONLY),
        to = open(destination, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0700);
    bool ok = from >= 0 && to >= 0;
    unsigned char buf[16384];
    ssize_t n = 0;
    while (ok && (n = read(from, buf, sizeof buf)) > 0) {
        ssize_t offset = 0;
        while (offset < n) {
            ssize_t wrote = write(to, buf + offset, (size_t)(n - offset));
            if (wrote <= 0) {
                ok = false;
                break;
            }
            offset += wrote;
        }
    }
    if (n < 0)
        ok = false;
    if (from >= 0)
        close(from);
    if (to >= 0 && close(to))
        ok = false;
    return ok;
}

/* A copy of the old agent acts only as a bounded health probe, never a server. */
static int wu_health(const char *stage) {
    if (!wu_stage_valid(stage))
        return 1;
    char p[512];
    snprintf(p, sizeof p, "%s/data/access.token", wu_base);
    char *key = read_file(p, 129);
    if (!key)
        return 1;
    key[strcspn(key, "\r\n")] = 0;
    if (!access_key_valid(key)) {
        free(key);
        return 1;
    }
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        free(key);
        return 1;
    }
    struct timeval timeout = {3, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout);
    struct sockaddr_in addr = {.sin_family = AF_INET, .sin_port = htons(8765)};
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    if (connect(fd, (struct sockaddr *)&addr, sizeof addr)) {
        free(key);
        close(fd);
        return 1;
    }
    char request[512];
    snprintf(request, sizeof request,
             "GET /api/status HTTP/1.1\r\nHost: 127.0.0.1:8765\r\nAuthorization: Bearer "
             "%s\r\nConnection: close\r\n\r\n",
             key);
    free(key);
    send_all(fd, request, strlen(request));
    char response_text[65537];
    size_t used = 0;
    ssize_t n = 0;
    while (used < sizeof response_text - 1 &&
           (n = recv(fd, response_text + used, sizeof response_text - 1 - used, 0)) > 0)
        used += (size_t)n;
    close(fd);
    response_text[used] = 0;
    if (n < 0 || strncmp(response_text, "HTTP/1.1 200 ", 13))
        return 1;
    char *body = strstr(response_text, "\r\n\r\n");
    cJSON *status = body ? strict_json(body + 4) : NULL;
    bool ok = status && geometry_idle(status, false) &&
              !strcmp(str(status, "error", ""), "NoError") &&
              (cJSON_IsTrue(get(status, "fresh")) || recent_local_link(status));
    cJSON_Delete(status);
    if (ok) {
        snprintf(p, sizeof p, "%s/state", stage);
        char *phase = read_file(p, 64);
        bool installed = phase && (!strncmp(phase, "ready", 5) || !strncmp(phase, "accepted", 8));
        free(phase);
        if (installed) {
            cJSON *session = wu_read(stage), *row;
            ok = session && cJSON_IsArray(get(session, "files"));
            cJSON_ArrayForEach(row, get(session, "files")) {
                char hash[65];
                if (!release_digest(str(row, "target", ""), hash) ||
                    strcmp(hash, str(row, "sha256", "")))
                    ok = false;
            }
            cJSON_Delete(session);
        }
    }
    if (ok)
        puts("Web API and idle state verified");
    return ok ? 0 : 1;
}

static bool wu_plan_file(const char *stage, FILE *listing, int index, const char *source,
                         const char *target, const char *permission, const char *expected) {
    char incoming[65], old[65] = "absent";
    if (!release_digest(source, incoming) || (expected && strcmp(incoming, expected)) ||
        !wu_regular_path(target, true))
        return false;
    struct stat st;
    bool present = !lstat(target, &st);
    if (present && !release_digest(target, old))
        return false;
    if (present && !strcmp(old, incoming) &&
        (st.st_mode & 0777) == (mode_t)strtoul(permission, NULL, 8))
        return true;
    if (present && !wu_pack(stage, index, "old", target))
        return false;
    if (!wu_pack(stage, index, "new", source))
        return false;
    char mode_text[16] = "-";
    if (present)
        snprintf(mode_text, sizeof mode_text, "%o", st.st_mode & 0777);
    return fprintf(listing, "%d %s %s %s %s %s\n", index, target, mode_text, permission, old,
                   incoming) > 0;
}

static bool wu_inventory(const char *stage, cJSON *j) {
    char *raw = read_file(release_file, 65536);
    cJSON *old = raw ? strict_json(raw) : NULL;
    free(raw);
    cJSON *items = get(old, "items"), *next = get(j, "components");
    if (!cJSON_IsArray(items)) {
        cJSON_Delete(old);
        return false;
    }
    cJSON *row;
    int index = 0;
    cJSON_ArrayForEach(row, items) {
        cJSON *file;
        const char *target = str(row, "path", "");
        bool managed = false;
        cJSON_ArrayForEach(file, get(j, "files")) if (!strcmp(target, str(file, "target", "")))
            managed = true;
        if (managed) {
            cJSON *replacement = NULL, *candidate;
            cJSON_ArrayForEach(
                candidate, next) if (!strcmp(str(candidate, "name", ""), str(row, "name", ""))) {
                if (replacement) {
                    cJSON_Delete(old);
                    return false;
                }
                replacement = candidate;
            }
            if (!replacement || strcmp(str(replacement, "path", ""), target) ||
                strcmp(str(replacement, "kind", ""), str(row, "kind", ""))) {
                cJSON_Delete(old);
                return false;
            }
            bool matches = false;
            cJSON_ArrayForEach(
                file, get(j, "files")) if (!strcmp(target, str(file, "target", "")) &&
                                           !strcmp(str(file, "sha256", ""),
                                                   str(replacement, "sha256", ""))) matches = true;
            if (!matches) {
                cJSON_Delete(old);
                return false;
            }
            /* Replacing in place would invalidate iteration; copy fields after validation. */
            char *text = cJSON_PrintUnformatted(replacement);
            cJSON *copy = text ? strict_json(text) : NULL;
            free(text);
            if (!copy) {
                cJSON_Delete(old);
                return false;
            }
            cJSON_ReplaceItemInArray(items, index, copy);
            row = copy;
        }
        index++;
    }
    char p[256];
    snprintf(p, sizeof p, "%s/release.next.json", stage);
    char *text = cJSON_PrintUnformatted(old);
    bool ok = text && atomic_write(p, text);
    free(text);
    cJSON_Delete(old);
    return ok;
}

static bool wu_allowed_profiles(const char *stage, cJSON *j) {
    cJSON *profiles = get(j, "compatible_profiles"), *entry;
    if (!cJSON_IsArray(profiles) || !cJSON_GetArraySize(profiles) ||
        cJSON_GetArraySize(profiles) > 64)
        return false;
    char text[64 * 65 + 1], p[256];
    size_t used = 0;
    cJSON_ArrayForEach(entry, profiles) {
        if (!cJSON_IsString(entry) || !update_tag_valid(entry->valuestring))
            return false;
        int n = snprintf(text + used, sizeof text - used, "%s\n", entry->valuestring);
        if (n < 0 || (size_t)n >= sizeof text - used)
            return false;
        used += (size_t)n;
    }
    snprintf(p, sizeof p, "%s/allowed-profiles", stage);
    return atomic_write(p, text);
}

static void wu_install(const char *stage, cJSON *j) {
    const char *error = "update_checksum";
    char p[512], target[512], hash[65];
    cJSON *row;
    int index = 0, runtime_changes = 0;
    cJSON_ArrayForEach(row, get(j, "files")) {
        snprintf(p, sizeof p, "%s/%d.data", stage, index++);
        char message[256];
        snprintf(message, sizeof message, "Verifying source %s", str(row, "source", ""));
        wu_log(stage, message);
        if (cJSON_IsTrue(get(row, "unchanged")))
            snprintf(p, sizeof p, "%s", str(row, "target", ""));
        if (!num(row, "size", 0)) {
            int empty = open(p, O_WRONLY | O_CREAT | O_EXCL, 0600);
            if (empty >= 0)
                close(empty);
        }
        struct stat st;
        if (lstat(p, &st) || st.st_size != num(row, "size", -1) || !release_digest(p, hash) ||
            strcmp(hash, str(row, "sha256", "")))
            goto fail;
        char installed[65];
        if (!wu_regular_path(str(row, "target", ""), false) ||
            !release_digest(str(row, "target", ""), installed) || strcmp(installed, hash) ||
            lstat(str(row, "target", ""), &st) ||
            (st.st_mode & 0777) != (mode_t)strtoul(str(row, "mode", ""), NULL, 8))
            runtime_changes++;
    }
    wu_log(stage, "All received runtime files match SHA256SUMS.");
    if (!runtime_changes) {
        setnum(j, "changed", 0);
        setstr(j, "phase", "up-to-date");
        if (!wu_save(stage, j))
            goto fail;
        wu_log(stage, "Already up to date: all package runtime files match. No installation or service restart needed.");
        return;
    }
    error = "update_idle";
    if (!wu_idle())
        goto fail;
    error = "update_storage";
    size_t largest = 65536, backup_bytes = 0, incoming_bytes = 0;
    cJSON_ArrayForEach(row, get(j, "files")) {
        if (cJSON_IsTrue(get(row, "unchanged")))
            continue;
        size_t size = (size_t)num(row, "size", 0);
        if (size > largest)
            largest = size;
        incoming_bytes += size;
        struct stat st;
        const char *file = str(row, "target", "");
        if (!lstat(file, &st) && S_ISREG(st.st_mode))
            backup_bytes += (size_t)st.st_size;
    }
    if (!wu_space(largest + 2 * 1024 * 1024, wu_base) ||
        !wu_space(largest + 2 * 1024 * 1024, "/root") ||
        !wu_space(backup_bytes + incoming_bytes + 8 * 1024 * 1024, "/tmp") ||
        !wu_memory(backup_bytes + incoming_bytes + 8 * 1024 * 1024))
        goto fail;
    error = "update_manifest";
    if (!wu_inventory(stage, j))
        goto fail;
    snprintf(p, sizeof p, "%s/files.list", stage);
    FILE *listing = fopen(p, "w");
    if (!listing) {
        error = "update_storage";
        goto fail;
    }
    index = 0;
    bool ok = true;
    cJSON_ArrayForEach(row, get(j, "files")) {
        snprintf(p, sizeof p, "%s/%d.data", stage, index);
        if (cJSON_IsTrue(get(row, "unchanged")))
            snprintf(p, sizeof p, "%s", str(row, "target", ""));
        char message[640];
        snprintf(message, sizeof message, "Preparing target %s", str(row, "target", ""));
        wu_log(stage, message);
        if (!wu_plan_file(stage, listing, index++, p, str(row, "target", ""), str(row, "mode", ""),
                          str(row, "sha256", ""))) {
            ok = false;
            break;
        }
    }
    snprintf(p, sizeof p, "%s/release.next.json", stage);
    snprintf(target, sizeof target, "%s/release.json", wu_base);
    if (ok)
        ok = wu_plan_file(stage, listing, index, p, target, "0600", NULL);
    if (fclose(listing))
        ok = false;
    error = "update_prepare";
    if (!ok)
        goto fail;
    snprintf(p, sizeof p, "%s/files.list", stage);
    char *changed = read_file(p, 65536);
    int count = 0;
    if (!changed)
        goto fail;
    for (const char *s = changed; *s; s++)
        if (*s == '\n')
            count++;
    free(changed);
    setnum(j, "changed", count);
    snprintf(p, sizeof p, "%s/transaction.sh", stage);
    if (!atomic_write(p, web_update_transaction))
        goto fail;
    snprintf(p, sizeof p, "%s/firmware-check.sh", stage);
    if (!atomic_write(p, web_update_firmware))
        goto fail;
    if (!wu_allowed_profiles(stage, j))
        goto fail;
    snprintf(p, sizeof p, "%s/supervisor.sh", stage);
    if (!atomic_write(p, web_update_supervisor))
        goto fail;
    snprintf(p, sizeof p, "%s/probe", stage);
    if (!wu_copy("/proc/self/exe", p))
        goto fail;
    char *boot = read_file("/proc/sys/kernel/random/boot_id", 128);
    snprintf(p, sizeof p, "%s/boot", stage);
    ok = boot && atomic_write(p, boot);
    free(boot);
    if (!ok)
        goto fail;
    snprintf(p, sizeof p, "%s/installer-version.txt", stage);
    if (!atomic_write(p, str(j, "version", "")))
        goto fail;
    setstr(j, "phase", "installing");
    if (!wu_save(stage, j))
        goto fail;
    wu_log(stage, "Backups prepared; starting independent installer and rollback supervisor.");
    snprintf(p, sizeof p, "%s/supervisor.sh", stage);
    execl("/bin/sh", "sh", p, stage, (char *)NULL);
    error = "update_prepare";
fail:
    setstr(j, "phase", "failed");
    wu_save(stage, j);
    wu_log(stage, error);
}

static void wu_api(int fd, const char *op, cJSON *input) {
    if (!strcmp(op, "start")) {
        wu_start(fd, input);
        return;
    }
    char stage[128];
    cJSON *j = wu_stage(stage) ? wu_read(stage) : NULL;
    if (!j || strcmp(str(j, "id", ""), str(input, "id", ""))) {
        cJSON_Delete(j);
        error_response(fd, 409, "update_session");
        return;
    }
    if (!strcmp(op, "chunk"))
        wu_chunk(fd, stage, j, input);
    else if (!strcmp(op, "install")) {
        if (strcmp(str(j, "phase", ""), "uploading") || !wu_idle()) {
            wu_log(stage,
                   "Installation refused: robot must be idle with recent error-free status.");
            error_response(fd, 409, "update_idle");
        } else {
            setstr(j, "phase", "preparing");
            if (!wu_save(stage, j))
                error_response(fd, 503, "update_storage");
            else {
                pid_t child = fork();
                if (!child) {
                    setsid();
                    int null = open("/dev/null", O_RDWR);
                    if (null >= 0) {
                        dup2(null, 0);
                        dup2(null, 1);
                        dup2(null, 2);
                    }
                    long limit = sysconf(_SC_OPEN_MAX);
                    if (limit < 0)
                        limit = 1024;
                    for (int n = 3; n < limit; n++)
                        close(n);
                    wu_install(stage, j);
                    cJSON_Delete(j);
                    _exit(1);
                }
                if (child < 0) {
                    setstr(j, "phase", "failed");
                    wu_save(stage, j);
                    wu_log(stage, "Cannot fork installer");
                    error_response(fd, 503, "update_prepare");
                } else {
                    wu_pid = child;
                    json_response(fd, 200, wu_status());
                }
            }
        }
    } else if (!strcmp(op, "cancel") && !strcmp(str(j, "phase", ""), "uploading")) {
        setstr(j, "phase", "cancelled");
        wu_save(stage, j);
        wu_log(stage, "Upload cancelled; installed files unchanged.");
        char p[256];
        for (int i = 0; i < cJSON_GetArraySize(get(j, "files")); i++) {
            snprintf(p, sizeof p, "%s/%d.data", stage, i);
            unlink(p);
        }
        json_response(fd, 200, wu_status());
    } else
        error_response(fd, 409, "update_busy");
    cJSON_Delete(j);
}

static bool wu_installing(void) {
    char stage[128];
    cJSON *j = wu_stage(stage) ? wu_read(stage) : NULL;
    bool active = j && (!strcmp(str(j, "phase", ""), "preparing") ||
                        (!strcmp(str(j, "phase", ""), "installing") && wu_busy(stage, j)));
    cJSON_Delete(j);
    return active;
}

static void wu_reap(void) {
    if (wu_pid <= 0)
        return;
    int status;
    if (waitpid(wu_pid, &status, WNOHANG) != wu_pid)
        return;
    wu_pid = 0;
    char stage[128];
    cJSON *j = wu_stage(stage) ? wu_read(stage) : NULL;
    if (j && !strcmp(str(j, "phase", ""), "preparing")) {
        setstr(j, "phase", "failed");
        wu_save(stage, j);
        wu_log(stage, "Installer preparation stopped before starting the transaction.");
    }
    if (j &&
        (!strcmp(str(j, "phase", ""), "failed") || !strcmp(str(j, "phase", ""), "up-to-date") ||
         !strcmp(str(j, "phase", ""), "cancelled")))
        wu_release_payload(stage, j);
    cJSON_Delete(j);
}

static void wu_download_log(int fd) {
    char stage[128], p[256];
    if (!wu_stage(stage)) {
        error_response(fd, 404, "update_session");
        return;
    }
    snprintf(p, sizeof p, "%s/installer.log", stage);
    char *log = read_file(p, 1024 * 1024);
    if (!log) {
        error_response(fd, 404, "update_session");
        return;
    }
    response(fd, 200, "text/plain; charset=utf-8", log, strlen(log));
    free(log);
}
#endif
