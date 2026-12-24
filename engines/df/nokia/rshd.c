#include <sys/types.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <stdint.h>
#include <signal.h>
#include <stdio.h>
#include <fcntl.h>

#define OUT_PATH "/data/local/tmp/.dwroot_out"
#define OUT_TMP  "/data/local/tmp/.dwroot_out.tmp"

static int read_full(int fd, void *buf, size_t n) {
    size_t got = 0;
    while (got < n) {
        ssize_t r = read(fd, (char *)buf + got, n - got);
        if (r <= 0) return -1;
        got += (size_t)r;
    }
    return 0;
}
static int write_full(int fd, const void *buf, size_t n) {
    size_t sent = 0;
    while (sent < n) {
        ssize_t w = write(fd, (const char *)buf + sent, n - sent);
        if (w <= 0) return -1;
        sent += (size_t)w;
    }
    return 0;
}
static void handle(int c) {
    uint32_t len = 0;
    if (read_full(c, &len, 4) < 0 || len == 0 || len > 65535) { close(c); _exit(1); }
    char *cmd = malloc(len + 1);
    if (!cmd) { close(c); _exit(1); }
    if (read_full(c, cmd, len) < 0) { free(cmd); close(c); _exit(1); }
    cmd[len] = 0;
    pid_t pid = fork();
    if (pid == 0) {
        dup2(c, 0); dup2(c, 1); dup2(c, 2);
        if (c > 2) close(c);
        execl("/system/bin/sh", "sh", "-c", cmd, (char *)0);
        _exit(127);
    }
    int st = 0;
    if (pid > 0) waitpid(pid, &st, 0);
    uint32_t rc = (pid > 0 && WIFEXITED(st)) ? (uint32_t)WEXITSTATUS(st) : 127;
    write_full(c, &rc, 4);
    free(cmd);
    close(c);
    _exit(0);
}

/* App command box bridge: logcat tag DWRootCmd:I carries "<id>\t<command>";
 * output is written to OUT_PATH as "<id>\n<output>\n[exit N]\n". */
static char g_last_id[128];
static void run_logcat_command(const char *id, const char *cmd) {
    char full[4096];
    snprintf(full, sizeof(full), "%s 2>&1", cmd);
    FILE *p = popen(full, "r");
    if (!p) return;
    int fd = open(OUT_TMP, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
    if (fd < 0) { pclose(p); return; }
    fchmod(fd, 0666);
    dprintf(fd, "%s\n", id);
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), p)) > 0)
        write_full(fd, buf, n);
    int st = pclose(p);
    int rc = WIFEXITED(st) ? WEXITSTATUS(st) : 127;
    dprintf(fd, "\n[exit %d]\n", rc);
    close(fd);
    rename(OUT_TMP, OUT_PATH);
}
static void logcat_loop(void) {
    int first = 1;
    for (;;) {
        FILE *p = popen("/system/bin/logcat -d -v raw -s DWRootCmd:I 2>/dev/null", "r");
        if (p) {
            char line[4096];
            while (fgets(line, sizeof(line), p)) {
                size_t l = strlen(line);
                while (l && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = 0;
                char *tab = strchr(line, '\t');
                if (!tab) continue;
                *tab = 0;
                const char *id = line;
                const char *cmd = tab + 1;
                if (!id[0]) continue;
                if (first) { snprintf(g_last_id, sizeof(g_last_id), "%s", id); continue; }
                if (strcmp(id, g_last_id) == 0) continue;
                snprintf(g_last_id, sizeof(g_last_id), "%s", id);
                if (cmd[0]) run_logcat_command(id, cmd);
            }
            pclose(p);
            first = 0;
        }
        usleep(300000);
    }
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (s < 0) return 10;
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    memcpy(sa.sun_path + 1, "dwrootd", 7);
    if (bind(s, (struct sockaddr *)&sa, 2 + 1 + 7) < 0) return 11;
    if (listen(s, 8) < 0) return 12;
    pid_t lp = fork();
    if (lp == 0) { logcat_loop(); _exit(0); }
    for (;;) {
        int c = accept4(s, NULL, NULL, SOCK_CLOEXEC);
        if (c < 0) { if (errno == EINTR) continue; return 13; }
        pid_t p = fork();
        if (p == 0) { close(s); handle(c); }
        if (p > 0) close(c);
    }
}
