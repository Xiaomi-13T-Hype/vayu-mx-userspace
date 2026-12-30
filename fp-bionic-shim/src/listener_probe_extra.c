#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define QSEECOM_MOBILE_IOC_MAGIC 'Q'
struct qseecom_mobile_reg_listener { uint32_t listener_id; uint32_t sb_size; };
struct qseecom_mobile_listener_req { uint32_t listener_id; uint32_t buf_len; uint64_t buf_ptr; };
struct qseecom_mobile_listener_resp { uint32_t listener_id; int32_t status; uint32_t buf_len; uint64_t buf_ptr; };

#define QSEECOM_MOBILE_IOC_REGISTER_LISTENER \
    _IOW(QSEECOM_MOBILE_IOC_MAGIC, 4, struct qseecom_mobile_reg_listener)
#define QSEECOM_MOBILE_IOC_WAIT_LISTENER \
    _IOWR(QSEECOM_MOBILE_IOC_MAGIC, 6, struct qseecom_mobile_listener_req)
#define QSEECOM_MOBILE_IOC_RESPOND_LISTENER \
    _IOW(QSEECOM_MOBILE_IOC_MAGIC, 7, struct qseecom_mobile_listener_resp)

static int g_fd = -1;

struct lst_arg { uint32_t id; uint32_t sz; };

static void *lst_thread(void *p) {
    struct lst_arg *a = p;
    uint8_t *buf = calloc(1, a->sz);
    if (!buf) return NULL;
    struct qseecom_mobile_reg_listener reg = { .listener_id = a->id, .sb_size = a->sz };
    if (ioctl(g_fd, QSEECOM_MOBILE_IOC_REGISTER_LISTENER, &reg) < 0) {
        fprintf(stderr, "[lst %u] register failed: %s\n", a->id, strerror(errno));
        free(buf);
        return NULL;
    }
    fprintf(stderr, "[lst %u] registered (%u bytes)\n", a->id, a->sz);
    fflush(stderr);
    for (;;) {
        struct qseecom_mobile_listener_req rq = { .listener_id = a->id, .buf_len = a->sz, .buf_ptr = (uint64_t)(uintptr_t)buf };
        if (ioctl(g_fd, QSEECOM_MOBILE_IOC_WAIT_LISTENER, &rq) < 0) {
            fprintf(stderr, "[lst %u] wait ended: %s\n", a->id, strerror(errno));
            break;
        }
        uint32_t *u = (uint32_t *)buf;
        fprintf(stderr, "[lst %u] REQ buf_len=%u:", a->id, rq.buf_len);
        for (int i = 0; i < 16; i++) {
            if (i % 4 == 0) fprintf(stderr, "\n  +%02x:", i * 4);
            fprintf(stderr, " %08x", u[i]);
        }
        fprintf(stderr, "\n");
        fflush(stderr);
        struct qseecom_mobile_listener_resp rs = { .listener_id = a->id, .status = 0, .buf_len = 0, .buf_ptr = 0 };
        ioctl(g_fd, QSEECOM_MOBILE_IOC_RESPOND_LISTENER, &rs);
    }
    free(buf);
    return NULL;
}

int main(void) {
    g_fd = open("/dev/qseecom_mobile", O_RDWR | O_CLOEXEC);
    if (g_fd < 0) { perror("open"); return 1; }
    struct lst_arg args[] = {
        { 11, 4096 },     /* TIME_SERVICES */
        { 0x2000, 4096 }, /* RPMB */
        { 0x3000, 4096 }, /* SFS/MISC */
    };
    pthread_t th[3];
    for (int i = 0; i < 3; i++) pthread_create(&th[i], NULL, lst_thread, &args[i]);
    for (int i = 0; i < 3; i++) pthread_join(th[i], NULL);
    close(g_fd);
    return 0;
}
