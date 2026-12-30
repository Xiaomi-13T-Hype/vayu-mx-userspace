#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <unistd.h>

typedef int (*rpmb_init_t)(void);
typedef int (*rpmb_ufs_init_t)(void *info);
typedef int (*rpmb_start_t)(uint32_t listener_id, uint32_t sb_len);

int main(void) {
    setvbuf(stderr, NULL, _IONBF, 0);
    void *h = dlopen("/vendor/lib64/librpmb.so", RTLD_NOW | RTLD_GLOBAL);
    if (!h) {
        fprintf(stderr, "[rpmb_daemon] dlopen FAILED: %s\n", dlerror());
        return 1;
    }
    rpmb_init_t init_fn = (rpmb_init_t)dlsym(h, "rpmb_init_service");
    rpmb_ufs_init_t ufs_init = (rpmb_ufs_init_t)dlsym(h, "rpmb_ufs_init");
    rpmb_start_t start_fn = (rpmb_start_t)dlsym(h, "rpmb_start");
    fprintf(stderr, "[rpmb_daemon] init_svc=%p ufs_init=%p start_fn=%p\n",
            init_fn, ufs_init, start_fn);
    if (!init_fn) return 2;

    int rc = init_fn();
    fprintf(stderr, "[rpmb_daemon] rpmb_init_service() -> %d\n", rc);

    if (ufs_init) {
        static uint8_t info[1024];
        rc = ufs_init(info);
        fprintf(stderr, "[rpmb_daemon] rpmb_ufs_init(info) -> %d\n", rc);
    }

    if (start_fn) {
        rc = start_fn(0x2000, 25600);
        fprintf(stderr, "[rpmb_daemon] rpmb_start(0x2000, 25600) -> %d\n", rc);
    }
    for (;;) pause();
    return 0;
}
