/* Hostname selection and real child argv; temporary files, no network commands. */
#define _POSIX_C_SOURCE 200809L
#include <unistd.h>
static int fixture_gethostname(char *name, size_t size);
#define gethostname fixture_gethostname
#define main network_program_main
#include "../src/zigma_network.c"
#undef main
#undef gethostname
#include <assert.h>

static const char *kernel_name = "system-robot";
static bool kernel_error;
static unsigned kernel_reads;

static int fixture_gethostname(char *name, size_t size) {
    kernel_reads++;
    if (kernel_error)
        return -1;
    size_t n = strlen(kernel_name);
    if (n >= size) {
        memcpy(name, kernel_name, size);
        return 0; /* POSIX permits a successful but unterminated truncated result. */
    }
    memcpy(name, kernel_name, n + 1);
    return 0;
}

static void write_bytes(const char *file, const void *bytes, size_t size) {
    FILE *f = fopen(file, "wb");
    assert(f);
    assert(fwrite(bytes, 1, size, f) == size);
    assert(!fclose(f));
}

static void expect_option(const char *expected) {
    char option[DHCP_HOSTNAME_OPTION_SIZE];
    dhcp_hostname_option(option);
    assert(!strcmp(option, expected));
}

static void expect_argv(const char *file, const char *expected) {
    pid_t pid = start_dhcp();
    assert(pid > 0);
    int status;
    assert(waitpid(pid, &status, 0) == pid);
    assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    FILE *f = fopen(file, "r");
    assert(f);
    char actual[1024], wanted[1024];
    size_t n = fread(actual, 1, sizeof actual - 1, f);
    assert(feof(f) && !ferror(f));
    actual[n] = '\0';
    assert(!fclose(f));
    snprintf(wanted, sizeof wanted,
             "-f\n-i\nfixture0\n-s\n/fixture/hook\n-p\n/fixture/pid\n-x\n%s\n", expected);
    assert(!strcmp(actual, wanted));
}

int main(void) {
    char folder[] = "/tmp/zigma-network-hostname.XXXXXX";
    assert(mkdtemp(folder));
    char saved[1024], client[1024], argv_file[1024];
    assert(join(saved, sizeof saved, folder, "hostname"));
    assert(join(client, sizeof client, folder, "dhcp-client"));
    assert(join(argv_file, sizeof argv_file, folder, "argv"));
    hostname_file = saved;
    dhcp = client;
    iface = "fixture0";
    hook = "/fixture/hook";
    snprintf(dhcp_path, sizeof dhcp_path, "/fixture/pid");
    const char script[] = "#!/bin/sh\nprintf '%s\\n' \"$@\" > \"$ZIGMA_TEST_DHCP_ARGS\"\n";
    write_bytes(client, script, sizeof script - 1);
    assert(!chmod(client, 0700));
    assert(!setenv("ZIGMA_TEST_DHCP_ARGS", argv_file, 1));

    write_bytes(saved, "vacuum-one\n", strlen("vacuum-one\n"));
    expect_argv(argv_file, "hostname:vacuum-one");
    assert(kernel_reads == 0); /* Persisted name takes precedence over the kernel. */
    write_bytes(saved, "vacuum-two", strlen("vacuum-two"));
    expect_argv(argv_file, "hostname:vacuum-two"); /* A later DHCP start re-reads it. */
    write_bytes(saved, "9-robot-980\n", strlen("9-robot-980\n"));
    expect_option("hostname:9-robot-980");

    char maximum[DHCP_HOSTNAME_MAX + 2], expected[DHCP_HOSTNAME_OPTION_SIZE + 1];
    memset(maximum, 'a', DHCP_HOSTNAME_MAX);
    maximum[DHCP_HOSTNAME_MAX] = '\0';
    snprintf(expected, sizeof expected, "hostname:%s", maximum);
    maximum[DHCP_HOSTNAME_MAX] = '\n';
    write_bytes(saved, maximum, DHCP_HOSTNAME_MAX + 1);
    expect_argv(argv_file, expected);

    const char *invalid[] = {
        "",           "\n",      "-robot",        "robot-",        "ROBOT",     "robot.local",
        "two robots", " robot",  "robot\nsecond", "robot\n\n",     "robot\r\n", "$(id)",
        "robot;id",   "robot/1", "vacuum_1",      "vacuum\xc3\xb1"};
    for (size_t i = 0; i < sizeof invalid / sizeof invalid[0]; i++) {
        write_bytes(saved, invalid[i], strlen(invalid[i]));
        expect_option("hostname:system-robot");
    }
    memset(maximum, 'a', sizeof maximum);
    write_bytes(saved, maximum, DHCP_HOSTNAME_MAX + 1);
    expect_option("hostname:system-robot");
    write_bytes(saved, maximum, sizeof maximum);
    expect_option("hostname:system-robot"); /* Never accept a truncated valid prefix. */
    const char embedded_null[] = "robot\0ignored";
    write_bytes(saved, embedded_null, sizeof embedded_null - 1);
    expect_option("hostname:system-robot");
    assert(!unlink(saved));
    expect_argv(argv_file, "hostname:system-robot");
    hostname_file = folder;
    expect_option("hostname:system-robot");
    hostname_file = saved;
    assert(!mkfifo(saved, 0600));
    expect_option("hostname:system-robot"); /* A malformed hostname file cannot block DHCP. */
    assert(!unlink(saved));

    kernel_name = "";
    expect_option("hostname:ROBOT");
    kernel_name = "invalid host";
    expect_option("hostname:ROBOT");
    maximum[DHCP_HOSTNAME_MAX] = '\0';
    kernel_name = maximum;
    expect_option(expected);
    char unterminated[DHCP_HOSTNAME_MAX + 2];
    memset(unterminated, 'b', sizeof unterminated - 1);
    unterminated[sizeof unterminated - 1] = '\0';
    kernel_name = unterminated;
    expect_option("hostname:ROBOT");
    kernel_error = true;
    expect_argv(argv_file, "hostname:ROBOT");
    write_bytes(saved, "saved-still-wins\n", strlen("saved-still-wins\n"));
    expect_option("hostname:saved-still-wins");

    assert(!unlink(saved));
    assert(!unlink(client));
    assert(!unlink(argv_file));
    assert(!rmdir(folder));
    puts("DHCP hostname PASS: saved/system/fallback order, validation, bounds, rereads and actual "
         "udhcpc argv");
    return 0;
}
