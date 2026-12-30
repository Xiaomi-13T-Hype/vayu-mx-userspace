#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

static pthread_mutex_t g_qsee_mtx = PTHREAD_MUTEX_INITIALIZER;

/* Matches include/uapi/linux/qseecom_mobile.h */
#define QSEECOM_MOBILE_DEV_NAME "/dev/qseecom_mobile"
#define QSEECOM_MOBILE_IOC_MAGIC 'Q'

struct qseecom_mobile_load_app {
    char app_name[64];
    uint32_t app_id;
};

struct qseecom_mobile_send_cmd {
    uint32_t app_id;
    uint32_t req_len;
    uint64_t req_ptr;
    uint32_t rsp_len;
    uint64_t rsp_ptr;
};

struct qseecom_mobile_send_mod_cmd {
    uint32_t app_id;
    uint32_t req_len;
    uint64_t req_ptr;
    uint32_t rsp_len;
    uint64_t rsp_ptr;
    uint32_t fd_offset;
    uint32_t sb_len;
    uint64_t sb_ptr;
};

#define QSEECOM_MOBILE_IOC_LOAD_APP \
    _IOWR(QSEECOM_MOBILE_IOC_MAGIC, 1, struct qseecom_mobile_load_app)
#define QSEECOM_MOBILE_IOC_UNLOAD_APP \
    _IOW(QSEECOM_MOBILE_IOC_MAGIC, 2, uint32_t)
#define QSEECOM_MOBILE_IOC_SEND_CMD \
    _IOWR(QSEECOM_MOBILE_IOC_MAGIC, 3, struct qseecom_mobile_send_cmd)
#define QSEECOM_MOBILE_IOC_SEND_MOD_CMD \
    _IOWR(QSEECOM_MOBILE_IOC_MAGIC, 8, struct qseecom_mobile_send_mod_cmd)

/* Public CAF QSEEComAPI.h ABI */
struct QSEECom_handle {
    unsigned char *ion_sbuffer;
};

struct QSEECom_ion_fd_data {
    int32_t fd;
    uint32_t cmd_buf_offset;
};

struct QSEECom_ion_fd_info {
    struct QSEECom_ion_fd_data data[4];
};

struct shim_handle {
    unsigned char *ion_sbuffer; /* must be first! */
    int qsee_fd;
    uint32_t app_id;
    uint32_t sbuf_len;
    char app_name[64];
};

int QSEECom_start_app(struct QSEECom_handle **clnt_handle, const char *path,
                      const char *fname, uint32_t sb_size) {
    if (!clnt_handle || !fname) return -EINVAL;
    setvbuf(stderr, NULL, _IONBF, 0);
    fprintf(stderr, "[qsee_shim] QSEECom_start_app(path='%s', fname='%s', sb_size=%u)\n",
            path ? path : "", fname, sb_size);

    int fd = open(QSEECOM_MOBILE_DEV_NAME, O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        fprintf(stderr, "[qsee_shim] open(%s) failed: %s\n",
                QSEECOM_MOBILE_DEV_NAME, strerror(errno));
        return -errno;
    }

    struct qseecom_mobile_load_app req;
    memset(&req, 0, sizeof(req));
    snprintf(req.app_name, sizeof(req.app_name), "%s", fname);

    if (ioctl(fd, QSEECOM_MOBILE_IOC_LOAD_APP, &req) < 0) {
        int e = -errno;
        fprintf(stderr, "[qsee_shim] LOAD_APP('%s') failed: %s\n", fname, strerror(-e));
        close(fd);
        return e;
    }

    uint32_t alloc_sz = (sb_size + 4095U) & ~4095U;
    if (alloc_sz == 0) alloc_sz = 4096;

    struct shim_handle *h = calloc(1, sizeof(*h));
    if (!h) {
        uint32_t id = req.app_id;
        ioctl(fd, QSEECOM_MOBILE_IOC_UNLOAD_APP, &id);
        close(fd);
        return -ENOMEM;
    }

    h->ion_sbuffer = calloc(1, alloc_sz);
    if (!h->ion_sbuffer) {
        uint32_t id = req.app_id;
        ioctl(fd, QSEECOM_MOBILE_IOC_UNLOAD_APP, &id);
        close(fd);
        free(h);
        return -ENOMEM;
    }

    h->qsee_fd = fd;
    h->app_id = req.app_id;
    h->sbuf_len = alloc_sz;
    snprintf(h->app_name, sizeof(h->app_name), "%s", fname);

    *clnt_handle = (struct QSEECom_handle *)h;
    fprintf(stderr, "[qsee_shim] QSEECom_start_app('%s') OK -> app_id=%u sbuf=%p (%u bytes)\n",
            fname, h->app_id, h->ion_sbuffer, alloc_sz);
    return 0;
}

int QSEECom_shutdown_app(struct QSEECom_handle **clnt_handle) {
    if (!clnt_handle || !*clnt_handle) return -EINVAL;
    struct shim_handle *h = (struct shim_handle *)(*clnt_handle);
    fprintf(stderr, "[qsee_shim] QSEECom_shutdown_app('%s', app_id=%u)\n",
            h->app_name, h->app_id);
    uint32_t id = h->app_id;
    if (strcmp(h->app_name, "keymaster64") != 0 && strcmp(h->app_name, "gfvayu") != 0)
        ioctl(h->qsee_fd, QSEECOM_MOBILE_IOC_UNLOAD_APP, &id);
    close(h->qsee_fd);
    free(h->ion_sbuffer);
    free(h);
    *clnt_handle = NULL;
    return 0;
}

int QSEECom_send_cmd(struct QSEECom_handle *clnt_handle, void *send_buf,
                     uint32_t sbuf_len, void *rcv_buf, uint32_t rbuf_len) {
    if (!clnt_handle || !send_buf || !rcv_buf) return -EINVAL;
    struct shim_handle *h = (struct shim_handle *)clnt_handle;
    struct qseecom_mobile_send_cmd sc;
    memset(&sc, 0, sizeof(sc));
    sc.app_id = h->app_id;
    sc.req_len = sbuf_len;
    sc.req_ptr = (uint64_t)(uintptr_t)send_buf;
    sc.rsp_len = rbuf_len;
    sc.rsp_ptr = (uint64_t)(uintptr_t)rcv_buf;

    fprintf(stderr, "[qsee_shim] QSEECom_send_cmd(app=%u req_len=%u rsp_len=%u)\n",
            h->app_id, sbuf_len, rbuf_len);
    {
        const unsigned char *b = (const unsigned char *)send_buf;
        fprintf(stderr, "[qsee_shim]   IN :");
        for (uint32_t i = 0; i < sbuf_len && i < 32; i++) fprintf(stderr, " %02x", b[i]);
        fprintf(stderr, "\n");
    }
    pthread_mutex_lock(&g_qsee_mtx);
    if (ioctl(h->qsee_fd, QSEECOM_MOBILE_IOC_SEND_CMD, &sc) < 0) {
        int e = -errno;
        pthread_mutex_unlock(&g_qsee_mtx);
        fprintf(stderr, "[qsee_shim] SEND_CMD failed: %s\n", strerror(-e));
        return e;
    }
    pthread_mutex_unlock(&g_qsee_mtx);
    {
        const unsigned char *b = (const unsigned char *)rcv_buf;
        fprintf(stderr, "[qsee_shim]   OUT:");
        for (uint32_t i = 0; i < rbuf_len && i < 32; i++) fprintf(stderr, " %02x", b[i]);
        fprintf(stderr, "\n");
    }
    return 0;
}

int QSEECom_send_modified_cmd(struct QSEECom_handle *clnt_handle, void *send_buf,
                              uint32_t sbuf_len, void *rcv_buf, uint32_t rbuf_len,
                              struct QSEECom_ion_fd_info *ifd_data) {
    if (!clnt_handle || !send_buf || !rcv_buf) return -EINVAL;
    if (!ifd_data || ifd_data->data[0].fd <= 0)
        return QSEECom_send_cmd(clnt_handle, send_buf, sbuf_len, rcv_buf, rbuf_len);

    struct shim_handle *h = (struct shim_handle *)clnt_handle;
    int mfd = ifd_data->data[0].fd;
    uint32_t off = ifd_data->data[0].cmd_buf_offset;
    off_t fsz = lseek(mfd, 0, SEEK_END);
    if (fsz <= 0) {
        fprintf(stderr, "[qsee_shim] send_modified_cmd: invalid fd=%d size=%ld\n", mfd, (long)fsz);
        return -EINVAL;
    }

    void *map = mmap(NULL, (size_t)fsz, PROT_READ | PROT_WRITE, MAP_SHARED, mfd, 0);
    if (map == MAP_FAILED) {
        int e = -errno;
        fprintf(stderr, "[qsee_shim] send_modified_cmd: mmap fd=%d failed: %s\n", mfd, strerror(-e));
        return e;
    }

    struct qseecom_mobile_send_mod_cmd mc;
    memset(&mc, 0, sizeof(mc));
    mc.app_id = h->app_id;
    mc.req_len = sbuf_len;
    mc.req_ptr = (uint64_t)(uintptr_t)send_buf;
    mc.rsp_len = rbuf_len;
    mc.rsp_ptr = (uint64_t)(uintptr_t)rcv_buf;
    mc.fd_offset = off;
    mc.sb_len = (uint32_t)fsz;
    mc.sb_ptr = (uint64_t)(uintptr_t)map;

    fprintf(stderr, "[qsee_shim] send_mod_cmd(app=%u req=%u rsp=%u fd=%d off=%u sb_len=%u)\n",
            h->app_id, sbuf_len, rbuf_len, mfd, off, (uint32_t)fsz);
    {
        uint32_t *q32 = (uint32_t *)send_buf;
        uint32_t *s32 = (uint32_t *)map;
        fprintf(stderr, "[qsee_shim]   IN  req[0..3]=%08x %08x %08x %08x  sb[0..5]=%08x %08x %08x %08x %08x %08x\n",
                q32[0], q32[1], q32[2], q32[3],
                s32[0], s32[1], s32[2], s32[3], s32[4], s32[5]);
    }

    int rc = 0;
    pthread_mutex_lock(&g_qsee_mtx);
    if (ioctl(h->qsee_fd, QSEECOM_MOBILE_IOC_SEND_MOD_CMD, &mc) < 0) {
        rc = -errno;
        pthread_mutex_unlock(&g_qsee_mtx);
        fprintf(stderr, "[qsee_shim] SEND_MOD_CMD failed: %s\n", strerror(-rc));
    } else {
        pthread_mutex_unlock(&g_qsee_mtx);
        uint32_t *r32 = (uint32_t *)rcv_buf;
        uint32_t *s32 = (uint32_t *)map;
        fprintf(stderr, "[qsee_shim]   rsp[0..3]=%08x %08x %08x %08x  sb[0..7]=%08x %08x %08x %08x %08x %08x %08x %08x\n",
                r32[0], r32[1], r32[2], r32[3],
                s32[0], s32[1], s32[2], s32[3], s32[4], s32[5], s32[6], s32[7]);
        /* Print any printable ASCII from sb+24 (build info string) */
        const unsigned char *sb = (const unsigned char *)map;
        if (s32[4] == 5 && s32[5] > 0 && s32[5] < 1024)
            fprintf(stderr, "[qsee_shim]   sb_str='%.*s'\n", (int)s32[5], sb + 24);
    }
    munmap(map, (size_t)fsz);
    return rc;
}

int QSEECom_send_modified_cmd_64(struct QSEECom_handle *clnt_handle, void *send_buf,
                                 uint32_t sbuf_len, void *rcv_buf, uint32_t rbuf_len,
                                 struct QSEECom_ion_fd_info *ifd_data) {
    if (ifd_data) {
        for (int i = 1; i < 4; i++) {
            if (ifd_data->data[i].fd > 0) {
                fprintf(stderr, "[qsee_shim] WARNING: send_modified_cmd_64 extra fd[%d]=%d off=%u (not yet supported)\n",
                        i, ifd_data->data[i].fd, ifd_data->data[i].cmd_buf_offset);
            }
        }
    }
    fprintf(stderr, "[qsee_shim] QSEECom_send_modified_cmd_64 -> send_modified_cmd\n");
    return QSEECom_send_modified_cmd(clnt_handle, send_buf, sbuf_len, rcv_buf, rbuf_len, ifd_data);
}

struct qseecom_mobile_reg_listener { uint32_t listener_id; uint32_t sb_size; };
struct qseecom_mobile_listener_req { uint32_t listener_id; uint32_t buf_len; uint64_t buf_ptr; };
struct qseecom_mobile_listener_resp { uint32_t listener_id; int32_t status; uint32_t buf_len; uint64_t buf_ptr; };

#define QSEECOM_MOBILE_IOC_REGISTER_LISTENER \
    _IOW(QSEECOM_MOBILE_IOC_MAGIC, 4, struct qseecom_mobile_reg_listener)
#define QSEECOM_MOBILE_IOC_UNREGISTER_LISTENER \
    _IOW(QSEECOM_MOBILE_IOC_MAGIC, 5, uint32_t)
#define QSEECOM_MOBILE_IOC_WAIT_LISTENER \
    _IOWR(QSEECOM_MOBILE_IOC_MAGIC, 6, struct qseecom_mobile_listener_req)
#define QSEECOM_MOBILE_IOC_RESPOND_LISTENER \
    _IOW(QSEECOM_MOBILE_IOC_MAGIC, 7, struct qseecom_mobile_listener_resp)

int QSEECom_register_listener(struct QSEECom_handle **lhandle, uint32_t lstnr_id,
                              uint32_t sb_length, uint32_t flags) {
    (void)flags;
    if (!lhandle || sb_length == 0) return -EINVAL;
    setvbuf(stderr, NULL, _IONBF, 0);
    int fd = open(QSEECOM_MOBILE_DEV_NAME, O_RDWR | O_CLOEXEC);
    if (fd < 0) return -errno;

    uint32_t alloc_sz = (sb_length + 4095U) & ~4095U;
    struct qseecom_mobile_reg_listener reg = { .listener_id = lstnr_id, .sb_size = alloc_sz };
    if (ioctl(fd, QSEECOM_MOBILE_IOC_REGISTER_LISTENER, &reg) < 0) {
        int e = -errno;
        fprintf(stderr, "[qsee_shim] register_listener(%u, %u [aligned %u]) failed: %s\n",
                lstnr_id, sb_length, alloc_sz, strerror(-e));
        close(fd);
        return e;
    }

    struct shim_handle *h = calloc(1, sizeof(*h));
    if (!h) { close(fd); return -ENOMEM; }
    h->ion_sbuffer = calloc(1, alloc_sz);
    if (!h->ion_sbuffer) { free(h); close(fd); return -ENOMEM; }
    h->qsee_fd = fd;
    h->app_id = lstnr_id;
    h->sbuf_len = alloc_sz;
    snprintf(h->app_name, sizeof(h->app_name), "lst_%u", lstnr_id);
    *lhandle = (struct QSEECom_handle *)h;
    fprintf(stderr, "[qsee_shim] QSEECom_register_listener(%u, %u [aligned %u]) OK\n",
            lstnr_id, sb_length, alloc_sz);
    return 0;
}

int QSEECom_unregister_listener(struct QSEECom_handle *lhandle) {
    if (!lhandle) return -EINVAL;
    struct shim_handle *h = (struct shim_handle *)lhandle;
    uint32_t id = h->app_id;
    ioctl(h->qsee_fd, QSEECOM_MOBILE_IOC_UNREGISTER_LISTENER, &id);
    close(h->qsee_fd);
    free(h->ion_sbuffer);
    free(h);
    return 0;
}

int QSEECom_receive_req(struct QSEECom_handle *lhandle, void *buf, uint32_t len) {
    if (!lhandle || !buf) return -EINVAL;
    struct shim_handle *h = (struct shim_handle *)lhandle;
    struct qseecom_mobile_listener_req rq = {
        .listener_id = h->app_id,
        .buf_len = len,
        .buf_ptr = (uint64_t)(uintptr_t)buf,
    };
    if (ioctl(h->qsee_fd, QSEECOM_MOBILE_IOC_WAIT_LISTENER, &rq) < 0) {
        return -errno;
    }
    fprintf(stderr, "[qsee_shim] receive_req(lst=%u len=%u) -> %08x %08x %08x %08x\n",
            h->app_id, len,
            ((uint32_t *)buf)[0], ((uint32_t *)buf)[1],
            ((uint32_t *)buf)[2], ((uint32_t *)buf)[3]);
    return 0;
}

int QSEECom_send_resp(struct QSEECom_handle *lhandle, void *send_buf, uint32_t len) {
    if (!lhandle) return -EINVAL;
    struct shim_handle *h = (struct shim_handle *)lhandle;
    fprintf(stderr, "[qsee_shim] send_resp(lst=%u len=%u same=%d copy=%u):",
            h->app_id, len, (int)(send_buf == h->ion_sbuffer),
            (send_buf == h->ion_sbuffer) ? h->sbuf_len : len);
    if (send_buf && len > 0) {
        const uint32_t *u = (const uint32_t *)send_buf;
        for (uint32_t i = 0; i < (len / 4) && i < 8; i++)
            fprintf(stderr, " %08x", u[i]);
    }
    fprintf(stderr, "\n");
    uint32_t copy_len = (send_buf == h->ion_sbuffer) ? h->sbuf_len : len;
    struct qseecom_mobile_listener_resp rs = {
        .listener_id = h->app_id,
        .status = 0,
        .buf_len = send_buf ? copy_len : 0,
        .buf_ptr = send_buf ? (uint64_t)(uintptr_t)send_buf : 0,
    };
    if (ioctl(h->qsee_fd, QSEECOM_MOBILE_IOC_RESPOND_LISTENER, &rs) < 0) {
        return -errno;
    }
    return 0;
}
