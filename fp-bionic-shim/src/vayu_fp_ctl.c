#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#define SOCK_PATH "/opt/android-fp/data/vayu-fp.sock"
#define TPL_PATH "/var/lib/tz-qsee-fingerprintd/templates/finger_0_0.so"
#define TPL_BAK  "/var/lib/tz-qsee-fingerprintd/templates/finger_0_0_bak.so"

static int sock_connect(void) {
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", SOCK_PATH);
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static int stream_cmd(const char *cmd) {
    int fd = sock_connect();
    if (fd < 0) {
        fprintf(stdout, "ERR DAEMON_DOWN\n");
        fflush(stdout);
        return 2;
    }
    if (write(fd, cmd, strlen(cmd)) < 0) {
        close(fd);
        fprintf(stdout, "ERR WRITE\n");
        fflush(stdout);
        return 3;
    }
    char buf[256];
    ssize_t n;
    while ((n = read(fd, buf, sizeof(buf) - 1)) > 0) {
        buf[n] = '\0';
        fputs(buf, stdout);
        fflush(stdout);
    }
    close(fd);
    return 0;
}

int main(int argc, char **argv) {
    if (setgid(0) != 0 || setuid(0) != 0)
        return 126;

    const char *op = (argc > 1) ? argv[1] : "status";

    if (strcmp(op, "status") == 0) {
        int has_tpl = (access(TPL_PATH, F_OK) == 0);
        int daemon_ok = 0;
        int fd = sock_connect();
        if (fd >= 0) {
            if (write(fd, "PING\n", 5) == 5) {
                char b[16] = {0};
                if (read(fd, b, sizeof(b) - 1) > 0 && strncmp(b, "PONG", 4) == 0)
                    daemon_ok = 1;
            }
            close(fd);
        }
        printf("enrolled=%d daemon=%d\n", has_tpl, daemon_ok);
        return 0;
    }

    if (strcmp(op, "auth") == 0) {
        return stream_cmd("AUTH 10\n");
    }

    if (strcmp(op, "remove") == 0) {
        unlink(TPL_PATH);
        unlink(TPL_BAK);
        return stream_cmd("REMOVE\n");
    }

    if (strcmp(op, "enroll") == 0) {
        /* Clear old template before enrolling a new one */
        unlink(TPL_PATH);
        unlink(TPL_BAK);
        return stream_cmd("ENROLL 90\n");
    }

    fprintf(stderr, "Usage: %s {status|auth|enroll|remove}\n", argv[0]);
    return 1;
}
