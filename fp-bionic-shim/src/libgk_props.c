#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

int property_get(const char *key, char *value, const char *default_value) {
    const char *res = default_value ? default_value : "";
    if (key) {
        if (strcmp(key, "vendor.gatekeeper.disable_spu") == 0 ||
            strcmp(key, "vendor.sys.listeners.registered") == 0 ||
            strcmp(key, "sys.listeners.registered") == 0) {
            res = "true";
        } else if (strcmp(key, "ro.build.version.release") == 0) {
            res = "16";
        } else if (strcmp(key, "ro.vendor.build.security_patch") == 0 ||
                   strcmp(key, "ro.build.version.security_patch") == 0) {
            res = "2026-09-01";
        } else if (strcmp(key, "ro.vendor.extension_library") == 0) {
            res = "/vendor/lib64/libqti-perfd-client.so";
        }
    }
    size_t len = strlen(res);
    if (len >= 92) len = 91;
    memcpy(value, res, len);
    value[len] = '\0';
    fprintf(stderr, "[prop] %s -> '%s'\n", key ? key : "(null)", value);
    return (int)len;
}

bool _ZN7android4base23WaitForPropertyCreationERKNSt3__112basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEENS1_6chrono8durationIxNS1_5ratioILl1ELl1000EEEEE(
    const void *key, int64_t timeout_ms) {
    (void)key;
    (void)timeout_ms;
    return true;
}
