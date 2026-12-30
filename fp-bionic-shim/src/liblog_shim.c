#include <stdarg.h>
#include <stdio.h>

static char prio_char(int prio) {
    switch (prio) {
        case 2: return 'V';
        case 3: return 'D';
        case 4: return 'I';
        case 5: return 'W';
        case 6: return 'E';
        case 7: return 'F';
        default: return '?';
    }
}

int __android_log_print(int prio, const char *tag, const char *fmt, ...) {
    va_list ap;
    fprintf(stderr, "[HAL %c/%s] ", prio_char(prio), tag ? tag : "?");
    va_start(ap, fmt);
    int r = vfprintf(stderr, fmt ? fmt : "", ap);
    va_end(ap);
    fputc('\n', stderr);
    return r;
}

int __android_log_vprint(int prio, const char *tag, const char *fmt, va_list ap) {
    fprintf(stderr, "[HAL %c/%s] ", prio_char(prio), tag ? tag : "?");
    int r = vfprintf(stderr, fmt ? fmt : "", ap);
    fputc('\n', stderr);
    return r;
}

int __android_log_write(int prio, const char *tag, const char *msg) {
    return fprintf(stderr, "[HAL %c/%s] %s\n", prio_char(prio), tag ? tag : "?", msg ? msg : "");
}

int __android_log_buf_print(int bufID, int prio, const char *tag, const char *fmt, ...) {
    (void)bufID;
    va_list ap;
    fprintf(stderr, "[HAL %c/%s] ", prio_char(prio), tag ? tag : "?");
    va_start(ap, fmt);
    int r = vfprintf(stderr, fmt ? fmt : "", ap);
    va_end(ap);
    fputc('\n', stderr);
    return r;
}

int __android_log_buf_write(int bufID, int prio, const char *tag, const char *msg) {
    (void)bufID;
    return fprintf(stderr, "[HAL %c/%s] %s\n", prio_char(prio), tag ? tag : "?", msg ? msg : "");
}

void __android_log_assert(const char *cond, const char *tag, const char *fmt, ...) {
    fprintf(stderr, "[HAL A/%s] ASSERT(%s): ", tag ? tag : "?", cond ? cond : "");
    if (fmt) {
        va_list ap;
        va_start(ap, fmt);
        vfprintf(stderr, fmt, ap);
        va_end(ap);
    }
    fputc('\n', stderr);
}

int __android_log_is_loggable(int prio, const char *tag, int def) {
    (void)prio; (void)tag; (void)def;
    return 1;
}

int __android_log_is_loggable_len(int prio, const char *tag, size_t len, int def) {
    (void)prio; (void)tag; (void)len; (void)def;
    return 1;
}

int __android_log_error_write(int tag, const char *subTag, int32_t uid, const char *data, uint32_t dataLen) {
    (void)tag; (void)subTag; (void)uid; (void)data; (void)dataLen;
    return 0;
}

int android_logger_list_alloc(int mode, unsigned int tail, pid_t pid) { (void)mode; (void)tail; (void)pid; return 0; }
