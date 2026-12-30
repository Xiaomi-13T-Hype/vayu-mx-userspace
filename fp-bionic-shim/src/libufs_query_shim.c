#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define UFS_IOCTL_QUERY 0x5388

struct ufs_ioctl_query_data {
    uint32_t opcode;
    uint8_t idn;
    uint16_t buf_size;
    uint8_t buffer[0];
};

static uint64_t read_sysfs_hex(const char *path, uint64_t fallback) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return fallback;
    char buf[64];
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) return fallback;
    buf[n] = '\0';
    return strtoull(buf, NULL, 0);
}

int ioctl(int fd, int req, ...) {
    va_list ap;
    va_start(ap, req);
    void *arg = va_arg(ap, void *);
    va_end(ap);

    static int (*real_ioctl)(int, int, ...) = NULL;
    if (!real_ioctl) {
        real_ioctl = dlsym(RTLD_NEXT, "ioctl");
    }

    if ((unsigned int)req == UFS_IOCTL_QUERY && arg != NULL) {
        char linkp[64], target[256];
        snprintf(linkp, sizeof(linkp), "/proc/self/fd/%d", fd);
        ssize_t rl = readlink(linkp, target, sizeof(target) - 1);
        if (rl > 0) {
            target[rl] = '\0';
            if (strcmp(target, "/dev/sg1") != 0) {
                errno = EINVAL;
                return -1;
            }
        }
        struct ufs_ioctl_query_data *q = (struct ufs_ioctl_query_data *)arg;
        fprintf(stderr, "[ufs_shim] UFS_IOCTL_QUERY(fd=%d opcode=0x%x idn=0x%x buf_size=%u)\n",
                fd, q->opcode, q->idn, q->buf_size);

        /* UPIU_QUERY_OPCODE_READ_DESC = 0x01 */
        if (q->opcode == 0x01) {
            uint8_t *b = q->buffer;
            memset(b, 0, q->buf_size);
            if (q->idn == 0x07 && q->buf_size >= 0x18) {
                /* GEOMETRY_DESC */
                b[0] = (q->buf_size < 0x48) ? (uint8_t)q->buf_size : 0x48;
                b[1] = 0x07;
                b[0x17] = (uint8_t)read_sysfs_hex(
                    "/sys/devices/platform/soc@0/1d84000.ufshc/geometry_descriptor/rpmb_rw_size", 0x20);
                fprintf(stderr, "[ufs_shim]   -> GEOMETRY rpmb_rw_size=0x%02x\n", b[0x17]);
                return 0;
            }
            if (q->idn == 0x02 && q->buf_size >= 0x13) {
                /* RPMB UNIT_DESC (0xC4) */
                uint64_t lbc = read_sysfs_hex(
                    "/sys/bus/scsi/devices/0:0:0:49476/unit_descriptor/logical_block_count", 0x10000ULL);
                uint8_t lbs = (uint8_t)read_sysfs_hex(
                    "/sys/bus/scsi/devices/0:0:0:49476/unit_descriptor/logical_block_size", 0x08);
                uint8_t en = (uint8_t)read_sysfs_hex(
                    "/sys/bus/scsi/devices/0:0:0:49476/unit_descriptor/lu_enable", 0x01);
                b[0] = (q->buf_size < 0x23) ? (uint8_t)q->buf_size : 0x23;
                b[1] = 0x02;
                b[2] = 0xC4; /* W_LUN_RPMB */
                b[3] = en;
                b[0x0A] = lbs;
                for (int i = 0; i < 8; i++)
                    b[0x0B + i] = (uint8_t)((lbc >> (56 - 8 * i)) & 0xff);
                fprintf(stderr, "[ufs_shim]   -> UNIT_DESC RPMB en=%u lbs=%u lbc=0x%llx\n",
                        en, lbs, (unsigned long long)lbc);
                return 0;
            }
            if (q->idn == 0x00 && q->buf_size >= 0x10) {
                /* DEVICE_DESC */
                b[0] = (q->buf_size < 0x40) ? (uint8_t)q->buf_size : 0x40;
                b[1] = 0x00;
                b[0x06] = (uint8_t)read_sysfs_hex(
                    "/sys/devices/platform/soc@0/1d84000.ufshc/device_descriptor/number_of_luns", 6);
                b[0x07] = (uint8_t)read_sysfs_hex(
                    "/sys/devices/platform/soc@0/1d84000.ufshc/device_descriptor/number_of_wluns", 3);
                fprintf(stderr, "[ufs_shim]   -> DEVICE_DESC luns=%u wluns=%u\n", b[0x06], b[0x07]);
                return 0;
            }
        }
    }

    return real_ioctl(fd, req, arg);
}
