/* Minimal direct-call example: encode RGB24 to a raw AV1 OBU stream.
 *
 * Usage: qwav1_encode_demo <input.rgb24> <width> <height> <qindex> <output.obu>
 *   qindex == 0 selects lossless 4:4:4 identity coding; the output can be
 *   decoded back to the exact input bytes with qwav1_decode_demo.
 *   qindex 1..255 selects lossy 4:2:0 full-range BT.601 coding.
 * Build: linked against Quirewise::av1 (see README.md). */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/av1/av1.h"

int main(int argc, char **argv)
{
    FILE *handle;
    long length;
    unsigned char *rgb;
    unsigned char *obu = NULL;
    size_t obu_size = 0;
    QwAv1EncodeOptions options = QWAV1_ENCODE_OPTIONS_INIT;
    int width;
    int height;
    int rc;

    if (argc != 6) {
        fprintf(stderr,
                "usage: %s <input.rgb24> <width> <height> <qindex> <output.obu>\n",
                argv[0]);
        return 2;
    }
    width = atoi(argv[2]);
    height = atoi(argv[3]);
    options.qindex = atoi(argv[4]);
    handle = fopen(argv[1], "rb");
    if (!handle) {
        fprintf(stderr, "cannot open %s\n", argv[1]);
        return 1;
    }
    fseek(handle, 0, SEEK_END);
    length = ftell(handle);
    fseek(handle, 0, SEEK_SET);
    if (width <= 0 || height <= 0 || length != (long)width * (long)height * 3L) {
        fprintf(stderr, "input size does not match %dx%d RGB24\n", width, height);
        fclose(handle);
        return 1;
    }
    rgb = (unsigned char *)malloc((size_t)length);
    if (!rgb) {
        fclose(handle);
        return 1;
    }
    if (fread(rgb, 1, (size_t)length, handle) != (size_t)length) {
        fprintf(stderr, "read failed\n");
        free(rgb);
        fclose(handle);
        return 1;
    }
    fclose(handle);

    rc = qwav1_encode_rgb8(rgb, (size_t)length, width, height, &options, &obu,
                           &obu_size);
    if (rc != QWAV1_OK) {
        fprintf(stderr, "encode failed: %d (%s)\n", rc,
                qwav1_status_string(rc));
        free(rgb);
        return 1;
    }
    printf("encoded: %dx%d, qindex %d, %zu bytes\n", width, height,
           options.qindex, obu_size);
    handle = fopen(argv[5], "wb");
    if (!handle) {
        fprintf(stderr, "cannot write %s\n", argv[5]);
        qwav1_buffer_free(obu);
        free(rgb);
        return 1;
    }
    fwrite(obu, 1, obu_size, handle);
    fclose(handle);
    qwav1_buffer_free(obu);
    free(rgb);
    return 0;
}
