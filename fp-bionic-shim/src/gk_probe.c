#include <dlfcn.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef void *(*fetch_fn_t)(const char *name);
typedef int (*gk_enroll_t)(void *self, uint32_t uid,
                           const uint8_t *cur_handle, uint32_t cur_handle_len,
                           const uint8_t *cur_pw, uint32_t cur_pw_len,
                           const uint8_t *new_pw, uint32_t new_pw_len,
                           uint8_t **out_handle, uint32_t *out_handle_len);
typedef int (*gk_verify_t)(void *self, uint32_t uid, uint64_t challenge,
                           const uint8_t *handle, uint32_t handle_len,
                           const uint8_t *pw, uint32_t pw_len,
                           uint8_t **out_token, uint32_t *out_token_len,
                           bool *request_reenroll);

static void dump_hex(const char *label, const uint8_t *buf, uint32_t len) {
    fprintf(stderr, "[gk_probe] %s (%u bytes):", label, len);
    for (uint32_t i = 0; i < len && i < 128; i++)
        fprintf(stderr, " %02x", buf[i]);
    if (len > 128) fprintf(stderr, " ...");
    fprintf(stderr, "\n");
}

int main(int argc, char **argv) {
    setvbuf(stderr, NULL, _IONBF, 0);
    const char *lib = "/vendor/lib64/android.hardware.gatekeeper@1.0-impl-qti.so";
    void *h = dlopen(lib, RTLD_NOW | RTLD_GLOBAL);
    if (!h) {
        fprintf(stderr, "[gk_probe] dlopen(%s) FAILED: %s\n", lib, dlerror());
        return 1;
    }
    fprintf(stderr, "[gk_probe] dlopen OK: %p\n", h);

    fetch_fn_t fetch = (fetch_fn_t)dlsym(h, "HIDL_FETCH_IGatekeeper");
    gk_enroll_t enroll_fn = (gk_enroll_t)dlsym(h, "_ZN19GatekeeperHalDevice6enrollEjPKhjS1_jS1_jPPhPj");
    gk_verify_t verify_fn = (gk_verify_t)dlsym(h, "_ZN19GatekeeperHalDevice6verifyEjmPKhjS1_jPPhPjPb");
    typedef int (*gk_del_user_t)(void *self, uint32_t uid);
    typedef int (*gk_del_all_t)(void *self);
    gk_del_user_t del_user = (gk_del_user_t)dlsym(h, "_ZN19GatekeeperHalDevice11delete_userEj");
    gk_del_all_t del_all = (gk_del_all_t)dlsym(h, "_ZN19GatekeeperHalDevice16delete_all_usersEv");
    fprintf(stderr, "[gk_probe] fetch=%p enroll=%p verify=%p del_user=%p del_all=%p\n",
            fetch, enroll_fn, verify_fn, del_user, del_all);

    if (!enroll_fn || !verify_fn) return 2;

    if (argc > 1 && strcmp(argv[1], "test") == 0) {
        void *obj = fetch ? fetch("default") : NULL;
        fprintf(stderr, "[gk_probe] HIDL_FETCH_IGatekeeper('default') -> %p\n", obj);
        if (!obj) return 3;

        void *vt = dlsym(h, "_ZTV19GatekeeperHalDevice");
        uint8_t *gk = NULL;
        uint64_t *q = (uint64_t *)obj;
        uint64_t target_vt = ((uint64_t)(uintptr_t)vt + 16) & 0xffffffffffffULL;
        for (int i = 0; i < 8; i++) {
            uint64_t cand = q[i];
            if ((cand & 0xffffffffffffULL) == target_vt) {
                gk = (uint8_t *)obj + i * 8;
                fprintf(stderr, "[gk_probe] Found GatekeeperHalDevice inline at obj+%d (%p)\n", i * 8, gk);
                break;
            }
            if ((cand >> 48) == 0xb400) {
                uint64_t *p = (uint64_t *)(uintptr_t)cand;
                if ((p[0] & 0xffffffffffffULL) == target_vt) {
                    gk = (uint8_t *)p;
                    fprintf(stderr, "[gk_probe] Found GatekeeperHalDevice via ptr obj+%d -> %p\n", i * 8, gk);
                    break;
                }
            }
        }
        if (!gk) return 4;

        if (del_user) {
            int drc = del_user(gk, 0);
            fprintf(stderr, "[gk_probe] delete_user(0) -> %d\n", drc);
        }
        if (argc > 2 && strcmp(argv[2], "reset") == 0 && del_all) {
            int drc = del_all(gk);
            fprintf(stderr, "[gk_probe] delete_all_users() -> %d\n", drc);
        }

        const uint8_t pw[] = "1234";
        uint8_t *handle = NULL;
        uint32_t handle_len = 0;
        int rc = enroll_fn(gk, 0, NULL, 0, NULL, 0, pw, 4, &handle, &handle_len);
        fprintf(stderr, "[gk_probe] enroll(uid=0) -> %d handle=%p len=%u\n", rc, handle, handle_len);
        if (rc != 0) {
            rc = enroll_fn(gk, 1000, NULL, 0, NULL, 0, pw, 4, &handle, &handle_len);
            fprintf(stderr, "[gk_probe] enroll(uid=1000) -> %d handle=%p len=%u\n", rc, handle, handle_len);
        }
        if (rc == 0 && handle && handle_len > 0) {
            dump_hex("pw_handle", handle, handle_len);
            uint8_t *hat = NULL;
            uint32_t hat_len = 0;
            bool reenroll = false;
            uint64_t ch = 0x1122334455667788ULL;
            rc = verify_fn(gk, 0, ch, handle, handle_len, pw, 4, &hat, &hat_len, &reenroll);
            fprintf(stderr, "[gk_probe] verify() -> %d hat=%p len=%u reenroll=%d\n",
                    rc, hat, hat_len, (int)reenroll);
            if (rc == 0 && hat && hat_len > 0) {
                dump_hex("hw_auth_token", hat, hat_len);
            }
        }
    }
    return 0;
}
