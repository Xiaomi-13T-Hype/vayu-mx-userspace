#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "tzfp_listener.h"

static volatile sig_atomic_t g_stop = 0;

static void on_sig(int sig) {
    (void)sig;
    g_stop = 1;
}

int main(int argc, char **argv) {
    const char *root = (argc > 1) ? argv[1] : "/var/lib/tz-qsee-fingerprintd/templates";
    int fd = open("/dev/qseecom_mobile", O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        perror("open(/dev/qseecom_mobile)");
        return 1;
    }

    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);

    if (tzfp_listener_start(fd, root) < 0) {
        fprintf(stderr, "tzfp_listener_start('%s') failed\n", root);
        close(fd);
        return 2;
    }
    fprintf(stderr, "[tz_listener_daemon] active (FS=10, GPFS=28672, root=%s)\n", root);
    fflush(stderr);

    while (!g_stop)
        pause();

    tzfp_listener_stop(fd);
    close(fd);
    return 0;
}
