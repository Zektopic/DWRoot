#include <errno.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdio.h>

int main(int argc, char **argv) {
    if (argc < 3 || strcmp(argv[1], "-c") != 0) {
        fprintf(stderr, "usage: %s -c command\n", argv[0]);
        return 2;
    }
    const char *cmd = argv[2];
    size_t len = strlen(cmd);
    if (len == 0 || len > 65535) return 2;
    int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (s < 0) { perror("socket"); return 10; }
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    memcpy(sa.sun_path + 1, "dwrootd", 7);
    if (connect(s, (struct sockaddr *)&sa, 2 + 1 + 7) < 0) { perror("connect"); return 11; }
    uint32_t l = (uint32_t)len;
    if (write(s, &l, 4) != 4 || write(s, cmd, len) != (ssize_t)len) { perror("write"); return 12; }
    char buf[8192];
    int eof = 0, have = 0;
    unsigned char tail[4];
    for (;;) {
        ssize_t r = read(s, buf, sizeof(buf));
        if (r < 0) { if (r == -1 && errno == EINTR) continue; break; }
        if (r == 0) { eof = 1; break; }
        ssize_t emit = r;
        if (r >= 4) {
            /* keep last 4 bytes as potential status; flush previous tail */
            if (have) { if (write(1, tail, 4) != 4) {} }
            emit = r - 4;
            if (emit > 0 && write(1, buf, (size_t)emit) != emit) {}
            memcpy(tail, buf + emit, 4);
            have = 1;
        } else {
            /* small read: combine with tail logic roughly: buffer to stdout except keep last 4 bytes */
            unsigned char tmp[8196];
            int n = 0;
            if (have) { memcpy(tmp, tail, 4); n = 4; have = 0; }
            memcpy(tmp + n, buf, (size_t)r);
            n += (int)r;
            if (n >= 4) {
                if (n - 4 > 0 && write(1, tmp, (size_t)(n - 4)) != n - 4) {}
                memcpy(tail, tmp + n - 4, 4);
                have = 1;
            }
        }
    }
    if (eof && have) {
        uint32_t rc;
        memcpy(&rc, tail, 4);
        return (int)(rc & 0xff);
    }
    return 1;
}
