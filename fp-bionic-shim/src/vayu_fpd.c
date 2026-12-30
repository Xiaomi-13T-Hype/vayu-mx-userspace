#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <ucontext.h>
#include <unistd.h>

static void on_crash(int sig, siginfo_t *si, void *ucv) {
    ucontext_t *uc = (ucontext_t *)ucv;
    void *pc = (void *)(uintptr_t)uc->uc_mcontext.pc;
    void *lr = (void *)(uintptr_t)uc->uc_mcontext.regs[30];
    Dl_info dpc = {0}, dlr = {0};
    dladdr(pc, &dpc);
    dladdr(lr, &dlr);
    fprintf(stderr, "\n[vayu_fpd CRASH sig=%d addr=%p] pc=%p (%s+0x%lx) lr=%p (%s+0x%lx)\n",
            sig, si->si_addr,
            pc, dpc.dli_fname ? dpc.dli_fname : "?",
            dpc.dli_fbase ? (long)((uintptr_t)pc - (uintptr_t)dpc.dli_fbase) : 0L,
            lr, dlr.dli_fname ? dlr.dli_fname : "?",
            dlr.dli_fbase ? (long)((uintptr_t)lr - (uintptr_t)dlr.dli_fbase) : 0L);
    fflush(stderr);
    _exit(139);
}

#define SOCK_PATH "/data/vayu-fp.sock"

typedef struct {
    uint32_t tag;
    uint32_t version;
    void *module;
    uint64_t reserved[12];
    int (*close)(void *dev);
} hw_device_t_min;

typedef struct { uint32_t gid; uint32_t fid; } fp_finger_id_t;

typedef struct {
    int32_t type;
    uint32_t _pad;
    union {
        int32_t error;
        struct { fp_finger_id_t finger; uint32_t samples_remaining; uint64_t msg; } enroll;
        struct { fp_finger_id_t finger; uint32_t remaining; } iter;
        struct { int32_t acquired_info; } acquired;
        struct { fp_finger_id_t finger; uint8_t hat[69]; } authenticated;
        uint8_t raw[128];
    } data;
} fp_msg_t;

typedef void (*fp_notify_t)(const fp_msg_t *msg);

typedef struct fp_dev {
    hw_device_t_min common;
    fp_notify_t notify;
    int (*set_notify)(struct fp_dev *dev, fp_notify_t notify);
    uint64_t (*pre_enroll)(struct fp_dev *dev);
    int (*enroll)(struct fp_dev *dev, const void *hat, uint32_t gid, uint32_t timeout_sec);
    int (*post_enroll)(struct fp_dev *dev);
    uint64_t (*get_authenticator_id)(struct fp_dev *dev);
    int (*cancel)(struct fp_dev *dev);
    int (*enumerate)(struct fp_dev *dev);
    int (*remove)(struct fp_dev *dev, uint32_t gid, uint32_t fid);
    int (*set_active_group)(struct fp_dev *dev, uint32_t gid, const char *store_path);
    int (*authenticate)(struct fp_dev *dev, uint64_t operation_id, uint32_t gid);
} fp_dev_t;

static volatile sig_atomic_t g_stop = 0;
static volatile int g_done = 0;
static volatile uint32_t g_fid = 0;
static volatile int g_client_fd = -1;
static volatile int g_enroll_mode = 0;
static volatile int g_enroll_total = 0;
static volatile int g_enroll_rem = -1;

static void on_sig(int sig) {
    (void)sig;
    g_stop = 1;
}

static void send_line(int fd, const char *line) {
    if (fd >= 0 && line) {
        ssize_t n = write(fd, line, strlen(line));
        (void)n;
    }
}

static void on_fp_event(const fp_msg_t *msg) {
    char buf[128];
    int cfd = g_client_fd;

    switch (msg->type) {
    case 1:
        if (g_enroll_mode && cfd >= 0) {
            int info = msg->data.acquired.acquired_info;
            if (info == 1025 || info == 1029 || info == 1026 || info == 1028) {
                snprintf(buf, sizeof(buf), "HINT %d\n", info);
                send_line(cfd, buf);
            }
        }
        break;
    case 3: {
        uint32_t fid = msg->data.enroll.finger.fid;
        uint32_t rem = msg->data.enroll.samples_remaining;
        if (g_enroll_total == 0 && rem > 0)
            g_enroll_total = (int)rem + 1;
        g_enroll_rem = (int)rem;
        g_fid = fid;
        fprintf(stderr, "[vayu_fpd] ENROLL fid=%u rem=%u/%d\n", fid, rem, g_enroll_total);
        if (g_enroll_mode && cfd >= 0) {
            snprintf(buf, sizeof(buf), "PROGRESS %u %d\n", rem, g_enroll_total);
            send_line(cfd, buf);
        }
        if (rem == 0)
            g_done = 1;
        break;
    }
    case 5:
        fprintf(stderr, "[vayu_fpd] AUTHENTICATED gid=%u fid=%u\n",
                msg->data.authenticated.finger.gid, msg->data.authenticated.finger.fid);
        if (msg->data.authenticated.finger.fid > 0) {
            g_fid = msg->data.authenticated.finger.fid;
            g_done = 1;
        }
        break;
    case -1:
        fprintf(stderr, "[vayu_fpd] ERROR code=%d\n", msg->data.error);
        break;
    default:
        break;
    }
    fflush(stderr);
}

typedef void *(*gk_fetch_fn_t)(const char *);
typedef int (*gk_enroll_t)(void *, uint32_t, const uint8_t *, uint32_t,
                           const uint8_t *, uint32_t, const uint8_t *, uint32_t,
                           uint8_t **, uint32_t *);
typedef int (*gk_verify_t)(void *, uint32_t, uint64_t, const uint8_t *, uint32_t,
                           const uint8_t *, uint32_t, uint8_t **, uint32_t *, bool *);
typedef int (*gk_del_t)(void *, uint32_t);

static void *g_gh = NULL;
static uint8_t *g_gk = NULL;
static gk_enroll_t g_gk_enroll = NULL;
static gk_verify_t g_gk_verify = NULL;

static int init_gatekeeper_once(void) {
    if (g_gk) return 0;
    g_gh = dlopen("/vendor/lib64/android.hardware.gatekeeper@1.0-impl-qti.so", RTLD_NOW | RTLD_GLOBAL);
    if (!g_gh) { fprintf(stderr, "[vayu_fpd] gk dlopen failed: %s\n", dlerror()); return -1; }
    gk_fetch_fn_t fetch = (gk_fetch_fn_t)dlsym(g_gh, "HIDL_FETCH_IGatekeeper");
    g_gk_enroll = (gk_enroll_t)dlsym(g_gh, "_ZN19GatekeeperHalDevice6enrollEjPKhjS1_jS1_jPPhPj");
    g_gk_verify = (gk_verify_t)dlsym(g_gh, "_ZN19GatekeeperHalDevice6verifyEjmPKhjS1_jPPhPjPb");
    void *vt = dlsym(g_gh, "_ZTV19GatekeeperHalDevice");
    if (!fetch || !g_gk_enroll || !g_gk_verify || !vt) return -2;

    void *obj = fetch("default");
    if (!obj) return -3;
    uint64_t *q = (uint64_t *)obj;
    uint64_t target_vt = ((uint64_t)(uintptr_t)vt + 16) & 0xffffffffffffULL;
    for (int i = 0; i < 8; i++) {
        uint64_t cand = q[i];
        if ((cand & 0xffffffffffffULL) == target_vt) { g_gk = (uint8_t *)obj + i * 8; break; }
        if ((cand >> 48) == 0xb400) {
            uint64_t *p = (uint64_t *)(uintptr_t)cand;
            if ((p[0] & 0xffffffffffffULL) == target_vt) { g_gk = (uint8_t *)p; break; }
        }
    }
    if (!g_gk) return -4;
    fprintf(stderr, "[vayu_fpd] GatekeeperHalDevice initialized at %p\n", g_gk);
    return 0;
}

static int get_gatekeeper_hat(uint64_t challenge, uint8_t out_hat[69]) {
    if (!g_gk && init_gatekeeper_once() != 0)
        return -1;

    const uint8_t pw[] = "1234";
    uint8_t *handle = NULL;
    uint32_t handle_len = 0;
    const char *hpath = "/data/gk_handle.bin";
    FILE *f = fopen(hpath, "rb");
    if (f) {
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (sz > 0 && sz <= 256) {
            handle = malloc((size_t)sz);
            if (handle && fread(handle, 1, (size_t)sz, f) == (size_t)sz)
                handle_len = (uint32_t)sz;
        }
        fclose(f);
    }
    if (!handle || handle_len == 0) {
        int rc = g_gk_enroll(g_gk, 0, NULL, 0, NULL, 0, pw, 4, &handle, &handle_len);
        if (rc != 0) {
            gk_del_t del_user = (gk_del_t)dlsym(g_gh, "_ZN19GatekeeperHalDevice11delete_userEj");
            if (del_user) {
                del_user(g_gk, 0);
                rc = g_gk_enroll(g_gk, 0, NULL, 0, NULL, 0, pw, 4, &handle, &handle_len);
            }
        }
        if (rc != 0 || !handle || handle_len == 0) return -5;
        f = fopen(hpath, "wb");
        if (f) { fwrite(handle, 1, handle_len, f); fclose(f); }
    }

    uint8_t *hat = NULL;
    uint32_t hat_len = 0;
    bool reenroll = false;
    int rc = g_gk_verify(g_gk, 0, challenge, handle, handle_len, pw, 4, &hat, &hat_len, &reenroll);
    if (rc != 0 || !hat || hat_len != 69) return -6;
    memcpy(out_hat, hat, 69);
    return 0;
}

int main(void) {
    int lfd = open("/data/vayu-fpd.log", O_CREAT | O_WRONLY | O_APPEND, 0600);
    if (lfd >= 0) {
        dup2(lfd, 2);
        if (lfd > 2) close(lfd);
    }
    setvbuf(stderr, NULL, _IONBF, 0);
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = on_crash;
    sa.sa_flags = SA_SIGINFO;
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGABRT, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    signal(SIGTERM, on_sig);
    signal(SIGINT, on_sig);

    /* Initialize Gatekeeper/keymaster64 ONCE before opening gfvayu to avoid TZ races */
    init_gatekeeper_once();

    dlopen("/vendor/lib64/libqti-perfd-client.so", RTLD_NOW | RTLD_GLOBAL);
    void *h = dlopen("/vendor/lib64/hw/fingerprint.goodix.default.so", RTLD_NOW | RTLD_GLOBAL);
    if (!h) {
        fprintf(stderr, "[vayu_fpd] dlopen failed: %s\n", dlerror());
        return 1;
    }
    {
        void *gl = dlopen("/vendor/lib64/libgf_hal.so", RTLD_NOW | RTLD_GLOBAL);
        int (*perf_init)(void) = gl ? dlsym(gl, "goodix_perf_lock_init") : NULL;
        if (perf_init) fprintf(stderr, "[vayu_fpd] goodix_perf_lock_init() -> %d\n", perf_init());
    }
    void *hmi = dlsym(h, "HMI");
    void **methods = hmi ? *(void ***)((uint8_t *)hmi + 32) : NULL;
    typedef int (*open_fn_t)(const void *, const char *, void **);
    fp_dev_t *dev = NULL;
    int rc = ((open_fn_t)methods[0])(hmi, "fingerprint", (void **)&dev);
    fprintf(stderr, "[vayu_fpd] open() -> %d dev=%p\n", rc, dev);
    if (rc != 0 || !dev) return 2;

    dev->set_notify(dev, on_fp_event);
    dev->set_active_group(dev, 0, "/data/vendor/goodix");

    unlink(SOCK_PATH);
    int srv = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (srv < 0) return 3;
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", SOCK_PATH);
    if (bind(srv, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(srv);
        return 4;
    }
    chmod(SOCK_PATH, 0600);
    if (listen(srv, 4) < 0) {
        close(srv);
        return 5;
    }
    fprintf(stderr, "[vayu_fpd] listening on %s\n", SOCK_PATH);

    while (!g_stop) {
        int cfd = accept(srv, NULL, NULL);
        if (cfd < 0) {
            if (errno == EINTR) continue;
            break;
        }
        char cmd[64] = {0};
        ssize_t n = read(cfd, cmd, sizeof(cmd) - 1);
        if (n <= 0) {
            close(cfd);
            continue;
        }

        if (strncmp(cmd, "PING", 4) == 0) {
            send_line(cfd, "PONG\n");
            close(cfd);
            continue;
        }

        if (strncmp(cmd, "REMOVE", 6) == 0) {
            uint32_t fid = g_fid;
            if (dev->remove)
                dev->remove(dev, 0, fid);
            send_line(cfd, "DELETED\n");
            close(cfd);
            usleep(250000);
            continue;
        }

        if (strncmp(cmd, "ENROLL", 6) == 0) {
            int wait_sec = 90;
            int t = atoi(cmd + 6);
            if (t >= 10 && t <= 180) wait_sec = t;

            g_done = 0;
            g_fid = 0;
            g_enroll_mode = 1;
            g_enroll_total = 0;
            g_enroll_rem = -1;
            g_client_fd = cfd;

            uint64_t ch = dev->pre_enroll(dev);
            uint8_t hat[69];
            memset(hat, 0, sizeof(hat));
            int hrc = get_gatekeeper_hat(ch, hat);
            if (hrc != 0) {
                fprintf(stderr, "[vayu_fpd] get_gatekeeper_hat FAILED: %d\n", hrc);
                dev->post_enroll(dev);
                send_line(cfd, "ERR HAT\n");
                g_client_fd = -1;
                g_enroll_mode = 0;
                close(cfd);
                continue;
            }

            rc = dev->enroll(dev, hat, 0, (uint32_t)wait_sec);
            fprintf(stderr, "[vayu_fpd] enroll() -> %d (timeout=%ds)\n", rc, wait_sec);
            if (rc != 0) {
                dev->post_enroll(dev);
                send_line(cfd, "ERR ENROLL\n");
                g_client_fd = -1;
                g_enroll_mode = 0;
                close(cfd);
                continue;
            }

            send_line(cfd, "START\n");
            for (int i = 0; i < wait_sec * 20 && !g_done && !g_stop; i++) {
                usleep(50000);
                char peek;
                ssize_t pr = recv(cfd, &peek, 1, MSG_PEEK | MSG_DONTWAIT);
                if (pr == 0) {
                    fprintf(stderr, "[vayu_fpd] enroll client disconnected, canceling\n");
                    break;
                }
            }
            if (!g_done)
                dev->cancel(dev);
            dev->post_enroll(dev);

            if (g_done && g_enroll_rem == 0) {
                send_line(cfd, "DONE\n");
            } else {
                send_line(cfd, "ERR TIMEOUT\n");
            }
            g_client_fd = -1;
            g_enroll_mode = 0;
            close(cfd);
            usleep(400000);
            continue;
        }

        /* Default: AUTH <sec> */
        int wait_sec = 10;
        if (strncmp(cmd, "AUTH", 4) == 0) {
            int t = atoi(cmd + 4);
            if (t >= 1 && t <= 60) wait_sec = t;
        }

        g_done = 0;
        g_fid = 0;
        g_enroll_mode = 0;
        g_client_fd = cfd;
        rc = dev->authenticate(dev, 0, 0);
        fprintf(stderr, "[vayu_fpd] authenticate() -> %d (timeout=%ds)\n", rc, wait_sec);
        if (rc != 0) {
            send_line(cfd, "ERR\n");
            g_client_fd = -1;
            close(cfd);
            continue;
        }

        for (int i = 0; i < wait_sec * 20 && !g_done && !g_stop; i++) {
            usleep(50000);
            char peek;
            ssize_t pr = recv(cfd, &peek, 1, MSG_PEEK | MSG_DONTWAIT);
            if (pr == 0) {
                fprintf(stderr, "[vayu_fpd] client disconnected, canceling\n");
                break;
            }
        }
        if (!g_done)
            dev->cancel(dev);

        if (g_done && g_fid > 0) {
            fprintf(stderr, "[vayu_fpd] -> OK fid=%u\n", g_fid);
            send_line(cfd, "OK\n");
        } else {
            fprintf(stderr, "[vayu_fpd] -> NO\n");
            send_line(cfd, "NO\n");
        }
        g_client_fd = -1;
        close(cfd);
        usleep(350000);
    }

    close(srv);
    unlink(SOCK_PATH);
    dev->common.close(dev);
    return 0;
}
