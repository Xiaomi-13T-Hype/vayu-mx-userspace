#define _GNU_SOURCE
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/wait.h>
#include <unistd.h>

/* Minimal Linux-PAM ABI (matches <security/pam_modules.h>) */
#define PAM_SUCCESS 0
#define PAM_IGNORE 25
#define PAM_CONV 5
#define PAM_TEXT_INFO 4

typedef void pam_handle_t;

struct pam_message {
    int msg_style;
    const char *msg;
};

struct pam_response {
    char *resp;
    int resp_retcode;
};

struct pam_conv {
    int (*conv)(int num_msg, const struct pam_message **msg,
                struct pam_response **resp, void *appdata_ptr);
    void *appdata_ptr;
};

extern int pam_get_item(const pam_handle_t *pamh, int item_type, const void **item);

static void pam_info(pam_handle_t *pamh, const char *text) {
    const void *item = NULL;
    if (pam_get_item(pamh, PAM_CONV, &item) != PAM_SUCCESS || !item)
        return;
    const struct pam_conv *conv = (const struct pam_conv *)item;
    if (!conv->conv) return;
    struct pam_message msg = { .msg_style = PAM_TEXT_INFO, .msg = text };
    const struct pam_message *pmsg = &msg;
    struct pam_response *resp = NULL;
    conv->conv(1, &pmsg, &resp, conv->appdata_ptr);
    if (resp) {
        free(resp->resp);
        free(resp);
    }
}

int pam_sm_authenticate(pam_handle_t *pamh, int flags, int argc, const char **argv) {
    (void)flags;

    const char *timeout_arg = "10";
    for (int i = 0; i < argc; i++) {
        if (argv[i] && strncmp(argv[i], "timeout=", 8) == 0) {
            timeout_arg = argv[i] + 8;
        }
    }

    /* Use setuid-root helper so unprivileged callers (kscreenlocker_worker) work too */
    if (access("/usr/local/libexec/vayu-fp-verify", X_OK) != 0)
        return PAM_IGNORE;

    /* Note: for root/sudo we also guard concurrency via flock when writable */
    int lfd = open("/run/vayu-fp.lock", O_CREAT | O_RDWR | O_CLOEXEC, 0666);
    if (lfd >= 0 && flock(lfd, LOCK_EX | LOCK_NB) < 0) {
        close(lfd);
        return PAM_IGNORE;
    }

    pam_info(pamh, "Приложите палец к сканеру...");

    pid_t pid = fork();
    if (pid < 0) {
        if (lfd >= 0) close(lfd);
        return PAM_IGNORE;
    }
    if (pid == 0) {
        char *const args[] = { "/usr/local/libexec/vayu-fp-verify", (char *)timeout_arg, NULL };
        execv("/usr/local/libexec/vayu-fp-verify", args);
        _exit(127);
    }

    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (lfd >= 0) close(lfd);
        return PAM_IGNORE;
    }
    if (lfd >= 0) close(lfd);

    if (WIFEXITED(status) && WEXITSTATUS(status) == 0)
        return PAM_SUCCESS;
    return PAM_IGNORE;
}

int pam_sm_setcred(pam_handle_t *pamh, int flags, int argc, const char **argv) {
    (void)pamh; (void)flags; (void)argc; (void)argv;
    return PAM_SUCCESS;
}

int pam_sm_acct_mgmt(pam_handle_t *pamh, int flags, int argc, const char **argv) {
    (void)pamh; (void)flags; (void)argc; (void)argv;
    return PAM_SUCCESS;
}
