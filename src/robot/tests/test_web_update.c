#define main agent_program_main
#include "../src/zigma_agent.c"
#undef main
#include <assert.h>

static cJSON *call(const char *op, cJSON *input, int expected) {
    int pair[2];
    assert(!socketpair(AF_UNIX, SOCK_STREAM, 0, pair));
    wu_api(pair[0], op, input);
    shutdown(pair[0], SHUT_WR);
    char response_text[32768];
    ssize_t n = read(pair[1], response_text, sizeof response_text - 1);
    assert(n > 0);
    response_text[n] = 0;
    char prefix[32];
    snprintf(prefix, sizeof prefix, "HTTP/1.1 %d ", expected);
    assert(!strncmp(response_text, prefix, strlen(prefix)));
    char *body = strstr(response_text, "\r\n\r\n");
    assert(body);
    cJSON *out = strict_json(body + 4);
    assert(out);
    close(pair[0]);
    close(pair[1]);
    return out;
}

static void http_request(const char *request, int expected) {
    int pair[2];
    assert(!socketpair(AF_UNIX, SOCK_STREAM, 0, pair));
    send_all(pair[1], request, strlen(request));
    shutdown(pair[1], SHUT_WR);
    handle(pair[0]);
    shutdown(pair[0], SHUT_WR);
    char buf[8192];
    ssize_t n = read(pair[1], buf, sizeof buf - 1);
    assert(n > 0);
    buf[n] = 0;
    char prefix[32];
    snprintf(prefix, sizeof prefix, "HTTP/1.1 %d ", expected);
    if (strncmp(buf, prefix, strlen(prefix)))
        fprintf(stderr, "Expected HTTP %d; got %.80s\n", expected, buf);
    assert(!strncmp(buf, prefix, strlen(prefix)));
    if (strstr(request, "GET /images/new-picture.bin ")) {
        char *body = strstr(buf, "\r\n\r\n");
        assert(body && n - (body + 4 - buf) == 3 && !memcmp(body + 4, "a\0b", 3));
    }
    close(pair[0]);
    close(pair[1]);
}

static cJSON *metadata(const char *folder) {
    const char *manifest = "{\"format_version\":1,\"project\":\"zigma-free\",\"version\":\"test\","
                           "\"compatible_profiles\":[\"fixture\"],\"checksums\":\"SHA256SUMS\","
                           "\"destination_roots\":{\"runtime\":\"/root/zigma-free\",\"web\":\"/"
                           "root/zigma-free/src\",\"bin\":\"/root/bin\"},"
                           "\"files\":[{\"source\":\"web/src/app.js\",\"destination\":\"web/"
                           "app.js\",\"mode\":\"0644\"}],\"components\":[],\"remove\":[]}";
    char p[512], hash[65], datahash[65], sums[256];
    snprintf(p, sizeof p, "%s/incoming", folder);
    assert(atomic_write(p, manifest));
    assert(release_digest(p, hash));
    assert(atomic_write(p, "payload"));
    assert(release_digest(p, datahash));
    snprintf(sums, sizeof sums, "%s  update-manifest.json\n%s  web/src/app.js\n", hash, datahash);
    cJSON *input = cJSON_CreateObject();
    setstr(input, "manifest", manifest);
    setstr(input, "checksums", sums);
    cJSON *sizes = cJSON_AddObjectToObject(input, "sizes");
    setnum(sizes, "web/src/app.js", 7);
    return input;
}

static void cleanup(const char *stage) {
    assert(wu_stage_valid(stage));
    DIR *dir = opendir(stage);
    assert(dir);
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."))
            continue;
        char p[512];
        snprintf(p, sizeof p, "%s/%s", stage, entry->d_name);
        assert(!unlink(p));
    }
    closedir(dir);
    assert(!rmdir(stage));
}

int main(void) {
    char folder[] = "/tmp/wu-fixture.XXXXXX";
    assert(mkdtemp(folder));
    snprintf(data_dir, sizeof data_dir, "%s", folder);
    wu_base = folder;
    cJSON *capabilities = wu_capabilities();
    assert(num(capabilities, "updater_version", 0) == 2);
    assert(!strcmp(str(capabilities, "first_release", ""), "v1.2.1"));
    cJSON_Delete(capabilities);
    char language_target[512];
    assert(wu_target("web/lang-pl.json", language_target));
    assert(wu_target("web/lang-fr.json", language_target));
    assert(wu_target("web/lang-p1.json", language_target));
    assert(!wu_target("web/lang-../x.json", language_target));
    assert(wu_target("web/images/new-robot.png", language_target));
    assert(wu_target("runtime/helpers/new-worker", language_target));
    assert(wu_target("bin/new-tool", language_target));
    assert(wu_target("system/root/etc/new-config.json", language_target));
    assert(!wu_target("system/dev/mtd2", language_target));
    assert(!wu_target("system/proc/sys/kernel/core_pattern", language_target));
    assert(!wu_target("web/images/../access.token", language_target));
    assert(!wu_target("web/images/./test.png", language_target));
    assert(!wu_target("web/escape.zigma-upgrade-new", language_target));

    char profile[512], release[512], web[512];
    snprintf(profile, sizeof profile, "%s/installer-firmware", folder);
    assert(atomic_write(profile, "fixture /root/bin /root/lib\n"));
    snprintf(release, sizeof release, "%s/release.json", folder);
    release_file = release;
    assert(atomic_write(release, "{\"items\":[]}"));
    snprintf(web, sizeof web, "%s/src", folder);
    assert(!mkdir(web, 0700));
    cJSON *input = metadata(folder), *reply = call("start", input, 200);
    assert(!strcmp(str(reply, "phase", ""), "uploading"));
    char stage[128], id[32];
    assert(wu_stage(stage));
    snprintf(id, sizeof id, "%s", str(reply, "id", ""));
    cJSON_Delete(reply);
    snprintf(token, sizeof token, "synthetic-update-test-key");
    char credential[512];
    snprintf(credential, sizeof credential, "%s/access.token", folder);
    assert(atomic_write(credential, token));
    mode = "commands";
    http_request("GET /api/update/log HTTP/1.1\r\nHost: 127.0.0.1:8765\r\n\r\n", 401);
    http_request("GET /api/update/log HTTP/1.1\r\nHost: 127.0.0.1:8765\r\nAuthorization: Bearer "
                 "synthetic-update-test-key\r\n\r\n",
                 200);
    http_request(
        "GET /api/update/log HTTP/1.1\r\nHost: 127.0.0.1:8765\r\nOrigin: "
        "https://untrusted.invalid\r\nAuthorization: Bearer synthetic-update-test-key\r\n\r\n",
        403);
    http_request(
        "POST /api/update/upload/cancel HTTP/1.1\r\nHost: 127.0.0.1:8765\r\nAuthorization: Bearer "
        "synthetic-update-test-key\r\nContent-Type: application/json\r\nContent-Length: "
        "2\r\n\r\n{}",
        415);
    char assets[1024], picture[1024];
    snprintf(assets, sizeof assets, "%s/images", web);
    assert(!mkdir(assets, 0700));
    snprintf(picture, sizeof picture, "%s/images/new-picture.bin", web);
    int picture_fd = open(picture, O_CREAT | O_WRONLY | O_EXCL, 0600);
    assert(picture_fd >= 0 && write(picture_fd, "a\0b", 3) == 3);
    close(picture_fd);
    char old_web_dir[512];
    snprintf(old_web_dir, sizeof old_web_dir, "%s", web_dir);
    snprintf(web_dir, sizeof web_dir, "%s", web);
    http_request("GET /images/new-picture.bin HTTP/1.1\r\nHost: 127.0.0.1:8765\r\n\r\n", 200);
    http_request("GET /images/../access.token HTTP/1.1\r\nHost: 127.0.0.1:8765\r\n\r\n", 404);
    snprintf(web_dir, sizeof web_dir, "%s", old_web_dir);
    unlink(picture);
    rmdir(assets);
    mode = "demo";
    reply = call("start", input, 409);
    assert(!strcmp(str(reply, "error", ""), "update_busy"));
    cJSON_Delete(reply);
    cJSON *chunk = cJSON_CreateObject();
    setstr(chunk, "id", id);
    setnum(chunk, "index", 0);
    setnum(chunk, "offset", 0);
    setstr(chunk, "data", "7061796c6f6164");
    reply = call("chunk", chunk, 200);
    assert(num(reply, "offset", 0) == 7);
    cJSON_Delete(reply);
    reply = call("chunk", chunk, 200);
    cJSON_Delete(reply); /* lost-response retry */
    setstr(chunk, "data", "00000000000000");
    reply = call("chunk", chunk, 409);
    cJSON_Delete(reply);
    setnum(chunk, "index", 99);
    reply = call("chunk", chunk, 400);
    cJSON_Delete(reply);
    cJSON *session = wu_read(stage);
    assert(session && wu_inventory(stage, session));
    char source[512], target[512], list[512];
    snprintf(source, sizeof source, "%s/0.data", stage);
    snprintf(target, sizeof target, "%s/src/app.js", folder);
    assert(atomic_write(target, "previous"));
    snprintf(list, sizeof list, "%s/files.list", stage);
    FILE *f = fopen(list, "w");
    assert(f);
    assert(wu_plan_file(stage, f, 0, source, target, "0644",
                        str(cJSON_GetArrayItem(get(session, "files"), 0), "sha256", "")));
    assert(!fclose(f));
    char *listing = read_file(list, 2048);
    assert(listing && strstr(listing, target));
    free(listing);
    assert(!unlink(target));
    assert(!symlink(source, target));
    assert(!wu_regular_path(target, true));
    assert(!unlink(target));
    assert(!wu_target("runtime/../../access.token", target));
    assert(!wu_target("runtime/data/access.token", target));
    /* Preserve unmanaged inventory entries and replace only matching managed rows. */
    cJSON *inventory = cJSON_CreateObject(), *items = cJSON_AddArrayToObject(inventory, "items");
    cJSON *component = cJSON_CreateObject();
    setstr(component, "name", "fixture");
    setstr(component, "kind", "script");
    snprintf(target, sizeof target, "%s/src/app.js", folder);
    setstr(component, "path", target);
    setstr(component, "sha256", str(cJSON_GetArrayItem(get(session, "files"), 0), "sha256", ""));
    setstr(component, "version", "new");
    cJSON_AddItemToArray(get(session, "components"), component);
    cJSON_AddItemToArray(items, cJSON_Duplicate(component, 1));
    setstr(cJSON_GetArrayItem(items, 0), "version", "old");
    cJSON *unmanaged = cJSON_CreateObject();
    setstr(unmanaged, "name", "unmanaged");
    setstr(unmanaged, "version", "keep");
    cJSON_AddItemToArray(items, unmanaged);
    char *inventory_text = cJSON_PrintUnformatted(inventory);
    assert(atomic_write(release, inventory_text));
    free(inventory_text);
    cJSON_Delete(inventory);
    assert(wu_inventory(stage, session));
    snprintf(list, sizeof list, "%s/release.next.json", stage);
    inventory_text = read_file(list, 65536);
    assert(inventory_text);
    inventory = strict_json(inventory_text);
    free(inventory_text);
    assert(!strcmp(str(cJSON_GetArrayItem(get(inventory, "items"), 0), "version", ""), "new"));
    assert(!strcmp(str(cJSON_GetArrayItem(get(inventory, "items"), 1), "version", ""), "keep"));
    cJSON_Delete(inventory);
    cJSON_Delete(session);
    reply = call("install", chunk, 409);
    assert(!strcmp(str(reply, "error", ""), "update_idle"));
    cJSON_Delete(reply);
    reply = call("cancel", chunk, 200);
    assert(!strcmp(str(reply, "phase", ""), "cancelled"));
    assert(cJSON_IsTrue(get(reply, "log_available")));
    cJSON_Delete(reply);
    snprintf(list, sizeof list, "%s/installer.log", stage);
    listing = read_file(list, 65536);
    assert(listing && !strstr(listing, token));
    free(listing);
    assert(access(source, F_OK));
    cleanup(stage);
    snprintf(target, sizeof target, "%s/src/app.js", folder);
    assert(atomic_write(target, "payload"));
    assert(!chmod(target, 0644));
    reply = call("start", input, 200);
    assert(cJSON_IsTrue(get(cJSON_GetArrayItem(get(reply, "files"), 0), "unchanged")));
    setstr(chunk, "id", str(reply, "id", ""));
    setnum(chunk, "index", 0);
    cJSON_Delete(reply);
    assert(wu_stage(stage));
    reply = call("chunk", chunk, 400);
    cJSON_Delete(reply);
    session = wu_read(stage);
    wu_install(stage, session);
    reply = wu_status();
    assert(!strcmp(str(reply, "phase", ""), "up-to-date"));
    assert(num(reply, "changed", -1) == 0);
    cJSON_Delete(reply);
    snprintf(list, sizeof list, "%s/transaction.sh", stage);
    assert(access(list, F_OK));
    snprintf(list, sizeof list, "%s/files.list", stage);
    assert(access(list, F_OK));
    listing = read_file(target, 64);
    assert(listing && !strcmp(listing, "payload"));
    free(listing);
    setstr(session, "phase", "installing");
    assert(wu_save(stage, session));
    snprintf(list, sizeof list, "%s/state", stage);
    assert(atomic_write(list, "rolled-back\n"));
    reply = wu_status();
    assert(!strcmp(str(reply, "phase", ""), "rolled-back"));
    cJSON_Delete(reply);
    assert(!wu_busy(stage, session));
    assert(atomic_write(list, "rollback-failed\n"));
    assert(wu_busy(stage, session));
    unlink(list);
    setstr(session, "phase", "uploading");
    assert(wu_save(stage, session));
    cJSON_Delete(session);
    reply = call("cancel", chunk, 200);
    cJSON_Delete(reply);
    cleanup(stage);
    unlink(target);
    /* Legacy installs legitimately lack the descriptive installer marker. */
    assert(!unlink(profile));
    reply = call("start", input, 200);
    setstr(chunk, "id", str(reply, "id", ""));
    cJSON_Delete(reply);
    assert(wu_stage(stage));
    session = wu_read(stage);
    assert(wu_allowed_profiles(stage, session));
    snprintf(list, sizeof list, "%s/allowed-profiles", stage);
    listing = read_file(list, 4096);
    assert(listing && !strcmp(listing, "fixture\n"));
    free(listing);
    cJSON *allowed = get(session, "compatible_profiles");
    cJSON_AddItemToArray(allowed, cJSON_CreateString("invalid\nprofile"));
    assert(!wu_allowed_profiles(stage, session));
    cJSON_Delete(session);
    snprintf(list, sizeof list, "%s/installer.log", stage);
    listing = read_file(list, 65536);
    assert(listing && strstr(listing, "installer-firmware is absent"));
    free(listing);
    assert(access(profile, F_OK) != 0); /* Do not fabricate a trusted profile. */
    reply = call("cancel", chunk, 200);
    cJSON_Delete(reply);
    cleanup(stage);
    assert(atomic_write(profile, "different /root/bin /root/lib\n"));
    reply = call("start", input, 400);
    assert(!strcmp(str(reply, "error", ""), "update_incompatible"));
    cJSON_Delete(reply);
    assert(wu_stage(stage));
    cleanup(stage);
    assert(atomic_write(profile, ""));
    reply = call("start", input, 400);
    assert(!strcmp(str(reply, "error", ""), "update_incompatible"));
    cJSON_Delete(reply);
    assert(wu_stage(stage));
    cleanup(stage);
    assert(!unlink(profile));
    assert(!mkdir(profile, 0700));
    reply = call("start", input, 400);
    assert(!strcmp(str(reply, "error", ""), "update_incompatible"));
    cJSON_Delete(reply);
    assert(wu_stage(stage));
    cleanup(stage);
    assert(!rmdir(profile));
    assert(atomic_write(profile, "fixture /root/bin /root/lib\n"));
    setstr(input, "checksums", "invalid");
    reply = call("start", input, 400);
    cJSON_Delete(reply);
    assert(wu_stage(stage));
    reply = wu_status();
    assert(!strcmp(str(reply, "phase", ""), "failed") && cJSON_IsTrue(get(reply, "log_available")));
    cJSON_Delete(reply);
    cleanup(stage);
    /* Final receipts release RAM payloads; active/failed rollback keeps them. */
    cJSON_Delete(input);
    input = metadata(folder);
    reply = call("start", input, 200);
    cJSON_Delete(reply);
    assert(wu_stage(stage));
    session = wu_read(stage);
    setstr(session, "phase", "installing");
    assert(wu_save(stage, session));
    const char *working[] = {"0.data", "0.old.gz", "0.new.gz", "probe"};
    for (size_t i = 0; i < sizeof working / sizeof *working; i++) {
        snprintf(list, sizeof list, "%s/%s", stage, working[i]);
        assert(atomic_write(list, "temporary payload"));
    }
    snprintf(list, sizeof list, "%s/state", stage);
    assert(atomic_write(list, "ready\n"));
    reply = wu_status();
    cJSON_Delete(reply);
    snprintf(list, sizeof list, "%s/0.old.gz", stage);
    assert(!access(list, F_OK));
    snprintf(list, sizeof list, "%s/state", stage);
    assert(atomic_write(list, "rollback-failed\n"));
    reply = wu_status();
    cJSON_Delete(reply);
    snprintf(list, sizeof list, "%s/0.old.gz", stage);
    assert(!access(list, F_OK));
    snprintf(list, sizeof list, "%s/state", stage);
    assert(atomic_write(list, "accepted\n"));
    reply = wu_status();
    cJSON_Delete(reply);
    snprintf(list, sizeof list, "%s/0.old.gz", stage);
    assert(!access(list, F_OK));
    snprintf(list, sizeof list, "%s/done", stage);
    assert(atomic_write(list, "done\n"));
    reply = wu_status();
    assert(!strcmp(str(reply, "phase", ""), "success"));
    cJSON_Delete(reply);
    for (size_t i = 0; i < sizeof working / sizeof *working; i++) {
        snprintf(list, sizeof list, "%s/%s", stage, working[i]);
        assert(access(list, F_OK));
    }
    snprintf(list, sizeof list, "%s/installer.log", stage);
    assert(!access(list, F_OK));
    snprintf(list, sizeof list, "%s/upload.json", stage);
    assert(!access(list, F_OK));
    cJSON_Delete(session);
    cleanup(stage);
    const char *future_manifest = "{\"format_version\":1,\"project\":\"zigma-free\",\"version\":\"v1.2.7\","
        "\"checksums\":\"SHA256SUMS\",\"files\":[{}],\"components\":[],\"remove\":[],"
        "\"compatible_profiles\":[\"fixture\"],\"updater_requirement\":{\"version\":3,\"first_release\":\"v1.2.5\"}}";
    setstr(input, "manifest", future_manifest);
    reply = call("start", input, 400);
    assert(!strcmp(str(reply, "error", ""), "update_updater_incompatible"));
    assert(!strcmp(str(reply, "required_release", ""), "v1.2.5"));
    assert(num(reply, "updater_version", 0) == 2);
    cJSON_Delete(reply);
    assert(wu_stage(stage));
    session = wu_read(stage);
    assert(!strcmp(str(session, "required_release", ""), "v1.2.5"));
    assert(!get(session, "files"));
    cJSON_Delete(session);
    cleanup(stage);
    setstr(input, "failure", "update_zip");
    reply = call("start", input, 200);
    assert(!strcmp(str(reply, "phase", ""), "failed"));
    cJSON_Delete(reply);
    assert(wu_stage(stage));
    cleanup(stage);
    cJSON_Delete(input);
    cJSON_Delete(chunk);
    unlink(profile);
    unlink(release);
    unlink(credential);
    rmdir(web);
    char p[512];
    snprintf(p, sizeof p, "%s/incoming", folder);
    unlink(p);
    snprintf(p, sizeof p, "%s/web-update.json", folder);
    unlink(p);
    rmdir(folder);
    puts("web update PASS: metadata integrity, upload chunks/retries, fixed destinations, backups, "
         "cancellation and failure logs");
    return 0;
}
