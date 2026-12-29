#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#include <assert.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "../src/zigma_telegram_temp.h"

static const char *png = "0123456789abcdef0123456789abcdef.png";

static void file(const char *dir, const char *name) {
    char path[512];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    assert(fd >= 0);
    assert(write(fd, "payload", 7) == 7);
    close(fd);
}

static void erase(const char *root) {
    DIR *dir = opendir(root);
    assert(dir);
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."))
            continue;
        char path[1024];
        snprintf(path, sizeof path, "%s/%s", root, entry->d_name);
        struct stat st;
        assert(!lstat(path, &st));
        if (S_ISDIR(st.st_mode))
            erase(path);
        else
            assert(!unlink(path));
    }
    closedir(dir);
    assert(!rmdir(root));
}

int main(void) {
    char root[] = "/tmp/tg-temp-test-XXXXXX", proc[512], dir[512], owner[1024], peer[1024];
    int lockfd;
    assert(mkdtemp(root));
    snprintf(proc, sizeof proc, "%s/proc", root);
    assert(!mkdir(proc, 0700));
    assert(tg_tmp_create(root, dir, sizeof dir, &lockfd));
    file(dir, png);
    file(dir, "body.json");
    assert(fcntl(lockfd, F_GETFD) & FD_CLOEXEC);
    assert(tg_tmp_sweep(root, proc) == 0);
    assert(!access(dir, F_OK));
    close(lockfd);
    assert(tg_tmp_sweep(root, proc) == 1);
    assert(access(dir, F_OK));
    /* Legacy folders remain untouched if another agent or HTTPS client exists. */
    assert(tg_tmp_create(root, dir, sizeof dir, &lockfd));
    close(lockfd);
    snprintf(owner, sizeof owner, "%s/.owner", dir);
    assert(!unlink(owner));
    file(dir, png);
    snprintf(peer, sizeof peer, "%s/987654", proc);
    assert(!mkdir(peer, 0700));
    char exe[1200];
    snprintf(exe, sizeof exe, "%s/exe", peer);
    for (unsigned i = 0; i < 2; i++) {
        assert(!symlink(i ? "/root/zigma-free/zigma-curl-arm"
                          : "/root/zigma-free/free-zigma-agent-arm (deleted)",
                        exe));
        assert(!tg_tmp_legacy_idle(proc));
        assert(tg_tmp_sweep(root, proc) == 0);
        assert(!unlink(exe));
    }
    assert(!rmdir(peer));
    assert(tg_tmp_sweep(root, proc) == 1);
    /* Unknown files, symlinks, subdirectories and unsafe modes are preserved. */
    assert(tg_tmp_create(root, dir, sizeof dir, &lockfd));
    close(lockfd);
    file(dir, png);
    file(dir, "keep.db");
    assert(tg_tmp_sweep(root, proc) == 0);
    snprintf(owner, sizeof owner, "%s/%s", dir, png);
    assert(!access(owner, F_OK));
    erase(dir);
    assert(tg_tmp_create(root, dir, sizeof dir, &lockfd));
    close(lockfd);
    snprintf(owner, sizeof owner, "%s/child", dir);
    assert(!mkdir(owner, 0700));
    assert(tg_tmp_sweep(root, proc) == 0);
    erase(dir);
    assert(tg_tmp_create(root, dir, sizeof dir, &lockfd));
    close(lockfd);
    assert(!chmod(dir, 0777));
    assert(tg_tmp_sweep(root, proc) == 0);
    assert(!chmod(dir, 0700));
    erase(dir);
    char outside[512], link[512];
    snprintf(outside, sizeof outside, "%s/other", root);
    assert(!mkdir(outside, 0700));
    file(outside, png);
    snprintf(link, sizeof link, "%s/zigma-telegram-Abc123", root);
    assert(!symlink(outside, link));
    assert(tg_tmp_sweep(root, proc) == 0);
    assert(!unlink(link));
    assert(tg_tmp_create(root, dir, sizeof dir, &lockfd));
    close(lockfd);
    snprintf(owner, sizeof owner, "%s/%s", dir, png);
    assert(!symlink(outside, owner));
    assert(tg_tmp_sweep(root, proc) == 0);
    erase(dir);
    /* A real HTTPS-style exec retains the lock after its parent closes its copy. */
    assert(tg_tmp_create(root, dir, sizeof dir, &lockfd));
    file(dir, png);
    pid_t child = fork();
    assert(child >= 0);
    if (!child) {
        assert(!fcntl(lockfd, F_SETFD, 0));
        execl("/bin/sleep", "sleep", "10", (char *)NULL);
        _exit(127);
    }
    close(lockfd);
    char process[128], target[512];
    snprintf(process, sizeof process, "/proc/%ld/exe", (long)child);
    bool executed = false;
    for (int i = 0; i < 100; i++) {
        ssize_t n = readlink(process, target, sizeof target - 1);
        if (n > 0) {
            target[n] = 0;
            if (strstr(target, "/sleep")) {
                executed = true;
                break;
            }
        }
        struct timespec t = {0, 1000000};
        nanosleep(&t, NULL);
    }
    assert(executed);
    assert(tg_tmp_sweep(root, proc) == 0);
    assert(!access(dir, F_OK));
    assert(!kill(child, SIGKILL));
    assert(waitpid(child, NULL, 0) == child);
    assert(tg_tmp_sweep(root, proc) == 1);
    /* Crash recovery: SIGKILL bypasses normal cleanup but releases the owner lock. */
    int pipefd[2];
    assert(!pipe(pipefd));
    child = fork();
    assert(child >= 0);
    if (!child) {
        close(pipefd[0]);
        assert(tg_tmp_create(root, dir, sizeof dir, &lockfd));
        file(dir, png);
        assert(write(pipefd[1], dir, strlen(dir) + 1) > 0);
        close(pipefd[1]);
        for (;;)
            pause();
    }
    close(pipefd[1]);
    assert(read(pipefd[0], dir, sizeof dir) > 0);
    close(pipefd[0]);
    assert(tg_tmp_sweep(root, proc) == 0);
    assert(!kill(child, SIGKILL));
    assert(waitpid(child, NULL, 0) == child);
    assert(tg_tmp_sweep(root, proc) == 1);
    assert(access(dir, F_OK));
    assert(!strncmp(root, "/tmp/tg-temp-test-", 18));
    erase(root);
    puts("Telegram temp cleanup PASS: live owner/exec lock, SIGKILL recovery, legacy peers and "
         "safe paths");
}
