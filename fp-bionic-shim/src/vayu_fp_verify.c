#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#define SOCK_PATH "/opt/android-fp/data/vayu-fp.sock"

int main(int argc, char **argv) {
  if (setgid(0) != 0 || setuid(0) != 0)
    return 126;

  if (access("/var/lib/tz-qsee-fingerprintd/templates/finger_0_0.so", F_OK) !=
      0)
    return 1;

    int wait_sec = 10;
    if (argc > 1) {
        int t = atoi(argv[1]);
        if (t >= 1 && t <= 60)
            wait_sec = t;
    }

  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0)
    return 2;

  struct sockaddr_un addr;
  memset(&addr, 0, sizeof(addr));
  addr.sun_family = AF_UNIX;
  snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", SOCK_PATH);

  if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
    close(fd);
    return 3;
  }

    char req[32];
    int rlen = snprintf(req, sizeof(req), "AUTH %d\n", wait_sec);
    if (rlen <= 0 || write(fd, req, (size_t)rlen) < 0) {
        close(fd);
        return 4;
    }

    char resp[16] = {0};
    ssize_t n = read(fd, resp, sizeof(resp) - 1);
    close(fd);
    return 4;
  }

  char resp[16] = {0};
  ssize_t n = read(fd, resp, sizeof(resp) - 1);
  close(fd);

  if (n >= 2 && resp[0] == 'O' && resp[1] == 'K')
    return 0;
  return 1;
}
