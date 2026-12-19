/* Small shared helpers for the quirewise-av1 test programs (C11, no deps). */

#ifndef QUIREWISE_AV1_TEST_UTIL_H
#define QUIREWISE_AV1_TEST_UTIL_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/av1/av1.h"

typedef struct QwTestState {
    int checks;
    int failures;
} QwTestState;

#define QW_CHECK(st, cond, ...)                                              \
    do {                                                                     \
        (st)->checks++;                                                      \
        if (!(cond)) {                                                       \
            (st)->failures++;                                                \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);             \
            fprintf(stderr, __VA_ARGS__);                                    \
            fprintf(stderr, "\n");                                           \
        }                                                                    \
    } while (0)

static inline uint8_t *qw_test_read_file(const char *path, size_t *out_size)
{
    FILE *handle;
    long length;
    uint8_t *data;
    if (out_size) *out_size = 0;
    handle = fopen(path, "rb");
    if (!handle) return NULL;
    if (fseek(handle, 0, SEEK_END) != 0) {
        fclose(handle);
        return NULL;
    }
    length = ftell(handle);
    if (length < 0) {
        fclose(handle);
        return NULL;
    }
    if (fseek(handle, 0, SEEK_SET) != 0) {
        fclose(handle);
        return NULL;
    }
    data = (uint8_t *)malloc((size_t)length ? (size_t)length : 1u);
    if (!data) {
        fclose(handle);
        return NULL;
    }
    if (length > 0 && fread(data, 1, (size_t)length, handle) != (size_t)length) {
        free(data);
        fclose(handle);
        return NULL;
    }
    fclose(handle);
    if (out_size) *out_size = (size_t)length;
    return data;
}

static inline int qw_test_write_file(const char *path, const void *data,
                                     size_t size)
{
    FILE *handle = fopen(path, "wb");
    if (!handle) return 0;
    if (size > 0 && fwrite(data, 1, size, handle) != size) {
        fclose(handle);
        return 0;
    }
    fclose(handle);
    return 1;
}

/* Builds a path "<dir>/<name>" into buf. */
static inline const char *qw_test_path(char *buf, size_t cap, const char *dir,
                                       const char *name)
{
    snprintf(buf, cap, "%s/%s", dir, name);
    return buf;
}

/* Compares two RGB24 images.  Returns the number of differing bytes and
 * stores the maximum absolute channel difference and the sum of absolute
 * differences. */
static inline size_t qw_test_compare_rgb(const uint8_t *a, const uint8_t *b,
                                         size_t bytes, int *out_max,
                                         uint64_t *out_sad)
{
    size_t mismatches = 0;
    int max_diff = 0;
    uint64_t sad = 0;
    for (size_t i = 0; i < bytes; ++i) {
        int diff = (int)a[i] - (int)b[i];
        if (diff != 0) ++mismatches;
        if (diff < 0) diff = -diff;
        if (diff > max_diff) max_diff = diff;
        sad += (uint64_t)diff;
    }
    if (out_max) *out_max = max_diff;
    if (out_sad) *out_sad = sad;
    return mismatches;
}

/* Compares two uint16_t planes. */
static inline size_t qw_test_compare_plane_u16(const uint16_t *a,
                                               const uint16_t *b, size_t count,
                                               int *out_max)
{
    size_t mismatches = 0;
    int max_diff = 0;
    for (size_t i = 0; i < count; ++i) {
        int diff = (int)a[i] - (int)b[i];
        if (diff != 0) ++mismatches;
        if (diff < 0) diff = -diff;
        if (diff > max_diff) max_diff = diff;
    }
    if (out_max) *out_max = max_diff;
    return mismatches;
}

#endif /* QUIREWISE_AV1_TEST_UTIL_H */
