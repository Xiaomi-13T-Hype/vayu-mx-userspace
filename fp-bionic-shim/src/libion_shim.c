#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/dma-heap.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

static int next_ion_fd = 1;

int ion_open(void) {
    int fd = open("/dev/dma_heap/system", O_RDWR | O_CLOEXEC);
    if (fd < 0)
        fprintf(stderr, "[ion_shim] open(/dev/dma_heap/system) failed: %s\n", strerror(errno));
    else
        fprintf(stderr, "[ion_shim] ion_open() -> %d (/dev/dma_heap/system)\n", fd);
    return fd;
}

int ion_close(int fd) {
    fprintf(stderr, "[ion_shim] ion_close(%d)\n", fd);
    if (fd >= 0) close(fd);
    return 0;
}

int ion_alloc_fd(int fd, size_t len, size_t align, unsigned int heap_mask,
                 unsigned int flags, int *handle_fd) {
    (void)align; (void)heap_mask; (void)flags;
    if (fd < 0 || !handle_fd || len == 0) return -EINVAL;
    size_t sz = (len + 4095) & ~4095UL;
    struct dma_heap_allocation_data data = {
        .len = sz,
        .fd = 0,
        .fd_flags = O_RDWR | O_CLOEXEC,
        .heap_flags = 0,
    };
    if (ioctl(fd, DMA_HEAP_IOCTL_ALLOC, &data) < 0) {
        int e = -errno;
        fprintf(stderr, "[ion_shim] DMA_HEAP_IOCTL_ALLOC(len=%zu) failed: %s\n", sz, strerror(-e));
        return e;
    }
    *handle_fd = (int)data.fd;
    fprintf(stderr, "[ion_shim] ion_alloc_fd(len=%zu -> sz=%zu) -> dmabuf fd=%d (n=%d)\n",
            len, sz, (int)data.fd, next_ion_fd++);
    return 0;
}
