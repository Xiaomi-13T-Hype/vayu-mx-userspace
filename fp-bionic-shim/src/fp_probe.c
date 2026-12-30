#include <dlfcn.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ucontext.h>
#include <unistd.h>

static void on_crash(int sig, siginfo_t *si, void *ucv) {
    ucontext_t *uc = (ucontext_t *)ucv;
    void *pc = (void *)(uintptr_t)uc->uc_mcontext.pc;
    void *lr = (void *)(uintptr_t)uc->uc_mcontext.regs[30];
    Dl_info dpc = {0}, dlr = {0};
    dladdr(pc, &dpc);
    dladdr(lr, &dlr);
    fprintf(stderr, "\n[CRASH sig=%d addr=%p] pc=%p (%s:%s+0x%lx) lr=%p (%s:%s+0x%lx)\n",
            sig, si->si_addr,
            pc, dpc.dli_fname ? dpc.dli_fname : "?", dpc.dli_sname ? dpc.dli_sname : "?",
            dpc.dli_fbase ? (long)((uintptr_t)pc - (uintptr_t)dpc.dli_fbase) : 0L,
            lr, dlr.dli_fname ? dlr.dli_fname : "?", dlr.dli_sname ? dlr.dli_sname : "?",
            dlr.dli_fbase ? (long)((uintptr_t)lr - (uintptr_t)dlr.dli_fbase) : 0L);
    _exit(139);
}

typedef struct {
    uint32_t tag;
    uint32_t version;
    void *module;
    uint64_t reserved[12];
    int (*close)(void *dev);
} hw_device_t_min;

typedef struct {
    uint32_t gid;
    uint32_t fid;
} fp_finger_id_t;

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

static volatile int got_events = 0;
static volatile int g_auth_done = 0;
static volatile uint32_t g_auth_fid = 0;

static void on_fp_event(const fp_msg_t *msg) {
    got_events++;
    fprintf(stderr, ">>> [FP EVENT #%d] type=%d ", got_events, msg->type);
    switch (msg->type) {
    case 1:
        fprintf(stderr, "ACQUIRED info=%d\n", msg->data.acquired.acquired_info);
        break;
    case 3:
        fprintf(stderr, "ENROLL gid=%u fid=%u remaining=%u\n",
                msg->data.enroll.finger.gid, msg->data.enroll.finger.fid,
                msg->data.enroll.samples_remaining);
        if (msg->data.enroll.samples_remaining == 0) g_auth_done = 1;
        break;
    case 4:
        fprintf(stderr, "REMOVED gid=%u fid=%u rem=%u\n",
                msg->data.iter.finger.gid, msg->data.iter.finger.fid,
                msg->data.iter.remaining);
        break;
    case 5:
        fprintf(stderr, "AUTHENTICATED gid=%u fid=%u\n",
                msg->data.authenticated.finger.gid, msg->data.authenticated.finger.fid);
        if (msg->data.authenticated.finger.fid > 0) {
            g_auth_fid = msg->data.authenticated.finger.fid;
            g_auth_done = 1;
        }
        break;
    case 6:
        fprintf(stderr, "ENUMERATED gid=%u fid=%u rem=%u\n",
                msg->data.iter.finger.gid, msg->data.iter.finger.fid,
                msg->data.iter.remaining);
        break;
    case -1:
        fprintf(stderr, "ERROR code=%d\n", msg->data.error);
        break;
    default:
        fprintf(stderr, "\n");
        break;
    }
    fflush(stderr);
}

static int get_gatekeeper_hat(uint64_t challenge, uint8_t out_hat[69]) {
    void *gh = dlopen("/vendor/lib64/android.hardware.gatekeeper@1.0-impl-qti.so", RTLD_NOW | RTLD_GLOBAL);
    if (!gh) { fprintf(stderr, "[fp_probe] gk dlopen failed: %s\n", dlerror()); return -1; }
    typedef void *(*fetch_fn_t)(const char *);
    typedef int (*gk_enroll_t)(void *, uint32_t, const uint8_t *, uint32_t,
                               const uint8_t *, uint32_t, const uint8_t *, uint32_t,
                               uint8_t **, uint32_t *);
    typedef int (*gk_verify_t)(void *, uint32_t, uint64_t, const uint8_t *, uint32_t,
                               const uint8_t *, uint32_t, uint8_t **, uint32_t *, bool *);
    fetch_fn_t fetch = (fetch_fn_t)dlsym(gh, "HIDL_FETCH_IGatekeeper");
    gk_enroll_t gk_enroll = (gk_enroll_t)dlsym(gh, "_ZN19GatekeeperHalDevice6enrollEjPKhjS1_jS1_jPPhPj");
    gk_verify_t gk_verify = (gk_verify_t)dlsym(gh, "_ZN19GatekeeperHalDevice6verifyEjmPKhjS1_jPPhPjPb");
    void *vt = dlsym(gh, "_ZTV19GatekeeperHalDevice");
    if (!fetch || !gk_enroll || !gk_verify || !vt) return -2;

    void *obj = fetch("default");
    if (!obj) return -3;
    uint64_t *q = (uint64_t *)obj;
    uint64_t target_vt = ((uint64_t)(uintptr_t)vt + 16) & 0xffffffffffffULL;
    uint8_t *gk = NULL;
    for (int i = 0; i < 8; i++) {
        uint64_t cand = q[i];
        if ((cand & 0xffffffffffffULL) == target_vt) { gk = (uint8_t *)obj + i * 8; break; }
        if ((cand >> 48) == 0xb400) {
            uint64_t *p = (uint64_t *)(uintptr_t)cand;
            if ((p[0] & 0xffffffffffffULL) == target_vt) { gk = (uint8_t *)p; break; }
        }
    }
    if (!gk) return -4;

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
        int rc = gk_enroll(gk, 0, NULL, 0, NULL, 0, pw, 4, &handle, &handle_len);
        fprintf(stderr, "[fp_probe] gk_enroll() -> %d len=%u\n", rc, handle_len);
        if (rc != 0) {
            typedef int (*gk_del_t)(void *, uint32_t);
            gk_del_t del_user = (gk_del_t)dlsym(gh, "_ZN19GatekeeperHalDevice11delete_userEj");
            if (del_user) {
                fprintf(stderr, "[fp_probe] delete_user(0) -> %d\n", del_user(gk, 0));
                rc = gk_enroll(gk, 0, NULL, 0, NULL, 0, pw, 4, &handle, &handle_len);
                fprintf(stderr, "[fp_probe] gk_enroll() retry -> %d len=%u\n", rc, handle_len);
            }
        }
        if (rc != 0 || !handle || handle_len == 0) return -5;
        f = fopen(hpath, "wb");
        if (f) { fwrite(handle, 1, handle_len, f); fclose(f); }
    }
    uint8_t *hat = NULL;
    uint32_t hat_len = 0;
    bool reenroll = false;
    int rc = gk_verify(gk, 0, challenge, handle, handle_len, pw, 4, &hat, &hat_len, &reenroll);
    fprintf(stderr, "[fp_probe] gk_verify(ch=0x%llx) -> %d len=%u\n",
            (unsigned long long)challenge, rc, hat_len);
    if (rc != 0 || !hat || hat_len != 69) return -6;
    memcpy(out_hat, hat, 69);
    return 0;
}

int main(int argc, char **argv) {
    const char *mode = (argc > 1) ? argv[1] : "auth";
    int wait_sec = (argc > 2) ? atoi(argv[2]) : 10;

    setvbuf(stderr, NULL, _IONBF, 0);
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = on_crash;
    sa.sa_flags = SA_SIGINFO;
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGABRT, &sa, NULL);
    dlopen("/vendor/lib64/libqti-perfd-client.so", RTLD_NOW | RTLD_GLOBAL);
    void *h = dlopen("/vendor/lib64/hw/fingerprint.goodix.default.so", RTLD_NOW | RTLD_GLOBAL);
    if (!h) { fprintf(stderr, "dlopen failed: %s\n", dlerror()); return 1; }
    {
        void *gl = dlopen("/vendor/lib64/libgf_hal.so", RTLD_NOW | RTLD_GLOBAL);
        int (*perf_init)(void) = gl ? dlsym(gl, "goodix_perf_lock_init") : NULL;
        if (perf_init) fprintf(stderr, "[fp_probe] goodix_perf_lock_init() -> %d\n", perf_init());
    }
    void *hmi = dlsym(h, "HMI");
    void **methods = hmi ? *(void ***)((uint8_t *)hmi + 32) : NULL;
    typedef int (*open_fn_t)(const void *, const char *, void **);
    fp_dev_t *dev = NULL;
    int rc = ((open_fn_t)methods[0])(hmi, "fingerprint", (void **)&dev);
    fprintf(stderr, "[fp_probe] open() -> %d dev=%p\n", rc, dev);
    if (rc != 0 || !dev) return 1;

    dev->set_notify(dev, on_fp_event);
    dev->set_active_group(dev, 0, "/data/vendor/goodix");

    int exit_code = 0;
    if (strcmp(mode, "enroll") == 0) {
        uint64_t ch = dev->pre_enroll(dev);
        fprintf(stderr, "[fp_probe] pre_enroll() -> 0x%llx\n", (unsigned long long)ch);
        uint8_t hat[69];
        memset(hat, 0, sizeof(hat));
        int hrc = get_gatekeeper_hat(ch, hat);
        if (hrc != 0) {
            fprintf(stderr, "[fp_probe] get_gatekeeper_hat FAILED: %d\n", hrc);
            dev->post_enroll(dev);
            dev->common.close(dev);
            return 2;
        }
        rc = dev->enroll(dev, hat, 0, (uint32_t)wait_sec);
        fprintf(stderr, "[fp_probe] enroll() -> %d; TOUCH & LIFT REPEATEDLY (%ds)...\n", rc, wait_sec);
        for (int i = 0; i < wait_sec * 10 && !g_auth_done; i++) usleep(100000);
        dev->cancel(dev);
        dev->post_enroll(dev);
        exit_code = g_auth_done ? 0 : 1;
    } else {
        rc = dev->authenticate(dev, 0, 0);
        fprintf(stderr, "[fp_probe] authenticate(0, 0) -> %d; TOUCH SENSOR (%ds)...\n", rc, wait_sec);
        for (int i = 0; i < wait_sec * 10 && !g_auth_done; i++) usleep(100000);
        dev->cancel(dev);
        if (g_auth_done && g_auth_fid > 0) {
            fprintf(stderr, "[fp_probe] MATCH fid=%u\n", g_auth_fid);
            exit_code = 0;
        } else {
            fprintf(stderr, "[fp_probe] NO_MATCH\n");
            exit_code = 1;
        }
    }
    dev->common.close(dev);
    return exit_code;
}
