/* Minimal C11 consumer for quirewise-av1.
 *
 * Built only against the installed public header and installed CMake package
 * (no source-tree includes, no Image/PDF/SDK/CLI).  Encodes a deterministic
 * gradient losslessly as RGB24, decodes it back and checks the pixels. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <quirewise/av1/av1.h>

int main(void)
{
    enum { W = 32, H = 24 };
    uint8_t rgb[W * H * 3];
    uint8_t *obu = NULL;
    size_t obu_size = 0;
    uint8_t *decoded = NULL;
    int32_t dw = 0;
    int32_t dh = 0;
    QwAv1EncodeOptions opts = QWAV1_ENCODE_OPTIONS_INIT;
    QwAv1StreamInfo info;
    int rc;

    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            uint8_t *p = rgb + ((size_t)y * W + (size_t)x) * 3u;
            p[0] = (uint8_t)(x * 8);
            p[1] = (uint8_t)(y * 10);
            p[2] = (uint8_t)((x + y) * 4);
        }
    opts.qindex = 0;
    rc = qwav1_encode_rgb8(rgb, sizeof(rgb), W, H, &opts, &obu, &obu_size);
    if (rc != QWAV1_OK) {
        fprintf(stderr, "encode failed: %d (%s)\n", rc, qwav1_status_string(rc));
        return 1;
    }
    memset(&info, 0, sizeof(info));
    info.struct_size = (uint32_t)sizeof(info);
    rc = qwav1_parse(obu, obu_size, &info);
    if (rc != QWAV1_OK || info.width != W || info.height != H ||
        info.coded_lossless != 1) {
        fprintf(stderr, "parse failed: rc=%d %dx%d lossless=%d\n", rc,
                info.width, info.height, info.coded_lossless);
        qwav1_buffer_free(obu);
        return 1;
    }
    rc = qwav1_decode_rgb8(obu, obu_size, &decoded, &dw, &dh);
    if (rc != QWAV1_OK || dw != W || dh != H || !decoded) {
        fprintf(stderr, "decode failed: rc=%d %dx%d\n", rc, dw, dh);
        qwav1_buffer_free(obu);
        return 1;
    }
    if (memcmp(decoded, rgb, sizeof(rgb)) != 0) {
        fprintf(stderr, "pixel mismatch after lossless round-trip\n");
        qwav1_buffer_free(decoded);
        qwav1_buffer_free(obu);
        return 1;
    }
    printf("consumer ok: quirewise-av1 %s (ABI %u), %dx%d, %zu OBU bytes\n",
           qwav1_version_string(), (unsigned)qwav1_abi_version(), dw, dh,
           obu_size);
    qwav1_buffer_free(decoded);
    qwav1_buffer_free(obu);
    return 0;
}
