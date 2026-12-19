/* Minimal direct-call example: decode a raw AV1 OBU stream to RGB24.
 *
 * Usage: qwav1_decode_demo <input.obu> <output.rgb24>
 * Build: linked against Quirewise::av1 (see README.md). */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/av1/av1.h"

int main(int argc, char **argv)
{
    FILE *handle;
    long length;
    unsigned char *data;
    size_t size;
    QwAv1StreamInfo info;
    unsigned char *rgb = NULL;
    int32_t width = 0;
    int32_t height = 0;
    int rc;

    if (argc != 3) {
        fprintf(stderr, "usage: %s <input.obu> <output.rgb24>\n", argv[0]);
        return 2;
    }
    handle = fopen(argv[1], "rb");
    if (!handle) {
        fprintf(stderr, "cannot open %s\n", argv[1]);
        return 1;
    }
    fseek(handle, 0, SEEK_END);
    length = ftell(handle);
    fseek(handle, 0, SEEK_SET);
    if (length <= 0) {
        fprintf(stderr, "empty input\n");
        fclose(handle);
        return 1;
    }
    size = (size_t)length;
    data = (unsigned char *)malloc(size);
    if (!data) {
        fclose(handle);
        return 1;
    }
    if (fread(data, 1, size, handle) != size) {
        fprintf(stderr, "read failed\n");
        free(data);
        fclose(handle);
        return 1;
    }
    fclose(handle);

    memset(&info, 0, sizeof(info));
    info.struct_size = (uint32_t)sizeof(info);
    rc = qwav1_parse(data, size, &info);
    if (rc != QWAV1_OK) {
        fprintf(stderr, "parse failed: %d (%s)\n", rc,
                qwav1_status_string(rc));
        free(data);
        return 1;
    }
    printf("stream: %dx%d, %d-bit, profile %d, matrix %d, range %s, qindex %d\n",
           info.width, info.height, info.bit_depth, info.profile,
           info.matrix_coefficients, info.full_range ? "full" : "limited",
           info.base_q_idx);

    rc = qwav1_decode_rgb8(data, size, &rgb, &width, &height);
    if (rc != QWAV1_OK) {
        fprintf(stderr, "decode failed: %d (%s)\n", rc,
                qwav1_status_string(rc));
        free(data);
        return 1;
    }
    printf("decoded rgb24: %dx%d, %d bytes\n", width, height, width * height * 3);
    handle = fopen(argv[2], "wb");
    if (!handle) {
        fprintf(stderr, "cannot write %s\n", argv[2]);
        qwav1_buffer_free(rgb);
        free(data);
        return 1;
    }
    fwrite(rgb, 1, (size_t)width * (size_t)height * 3u, handle);
    fclose(handle);
    qwav1_buffer_free(rgb);
    free(data);
    return 0;
}
