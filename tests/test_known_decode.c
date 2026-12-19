/* Decoder validation against independent known AV1 streams.
 *
 * The twelve `.obu` streams are the AV1 payloads extracted from the AVIF
 * still-image fixtures in the Quirewise Image repository.  They were produced
 * by independent encoders (libaom, rav1e, SVT-AV1) before this repository
 * existed, and the `.rgb24` files are the expected pixels recorded by the
 * Image test matrix.  This test therefore checks the decoder against inputs
 * that the migrated encoder did not produce.
 */

#include "test_util.h"

typedef struct QwKnownCase {
    const char *name;
    int width;
    int height;
    int subsampling_x;
    int subsampling_y;
    int matrix_coefficients;
    int full_range;
} QwKnownCase;

static const QwKnownCase qw_known_cases[] = {
    { "avif_420_matrix6_32x24", 32, 24, 1, 1, 6, 1 },
    { "avif_aom444_64x48", 64, 48, 0, 0, 2, 0 },
    { "avif_cdef_fi_32x24", 32, 24, 0, 0, 0, 1 },
    { "avif_lossless_32x24", 32, 24, 0, 0, 0, 1 },
    { "avif_lr_64x64", 64, 64, 0, 0, 0, 1 },
    { "avif_plain_32x24", 32, 24, 0, 0, 0, 1 },
    { "avif_ramp_256x256", 256, 256, 0, 0, 0, 1 },
    { "avif_rav1e420_64x48", 64, 48, 1, 1, 2, 0 },
    { "avif_rav1e_128x96", 128, 96, 0, 0, 2, 0 },
    { "avif_sgr_96x96", 96, 96, 0, 0, 0, 1 },
    { "avif_svt_128x96", 128, 96, 1, 1, 2, 0 },
    { "avif_svt_64x64", 64, 64, 1, 1, 2, 0 }
};

static void run_case(QwTestState *st, const char *dir, const QwKnownCase *c)
{
    char path[1024];
    size_t obu_size = 0;
    size_t rgb_size = 0;
    uint8_t *obu;
    uint8_t *expected;
    QwAv1StreamInfo info;
    QwAv1Image image;
    uint8_t *decoded_rgb = NULL;
    int32_t rgb_w = 0;
    int32_t rgb_h = 0;
    int rc;
    int mismatch;
    uint64_t sad;
    size_t rgb_bytes;

    {
        char obu_name[256];
        snprintf(obu_name, sizeof(obu_name), "%s.obu", c->name);
        obu = qw_test_read_file(qw_test_path(path, sizeof(path), dir,
                                             obu_name), &obu_size);
    }
    if (!obu) {
        QW_CHECK(st, 0, "%s: cannot read input", c->name);
        return;
    }
    snprintf(path, sizeof(path), "%s/%s", dir, "");
    {
        char rgb_name[256];
        snprintf(rgb_name, sizeof(rgb_name), "%s.rgb24", c->name);
        expected = qw_test_read_file(qw_test_path(path, sizeof(path), dir,
                                                  rgb_name), &rgb_size);
    }
    if (!expected) {
        QW_CHECK(st, 0, "%s: cannot read reference rgb24", c->name);
        free(obu);
        return;
    }
    rgb_bytes = (size_t)c->width * (size_t)c->height * 3u;
    QW_CHECK(st, rgb_size == rgb_bytes, "%s: reference size %zu != %zu",
             c->name, rgb_size, rgb_bytes);

    /* Probe and header parse. */
    QW_CHECK(st, qwav1_probe(obu, obu_size) == 1, "%s: probe failed", c->name);
    memset(&info, 0, sizeof(info));
    info.struct_size = (uint32_t)sizeof(info);
    rc = qwav1_parse(obu, obu_size, &info);
    QW_CHECK(st, rc == QWAV1_OK, "%s: parse rc=%d (%s)", c->name, rc,
             qwav1_status_string(rc));
    if (rc == QWAV1_OK) {
        QW_CHECK(st, info.width == c->width && info.height == c->height,
                 "%s: parsed %dx%d", c->name, info.width, info.height);
        QW_CHECK(st, info.bit_depth == 8, "%s: bit depth %d", c->name,
                 info.bit_depth);
        QW_CHECK(st, info.matrix_coefficients == c->matrix_coefficients,
                 "%s: matrix %d (expected %d)", c->name,
                 info.matrix_coefficients, c->matrix_coefficients);
        QW_CHECK(st, info.full_range == c->full_range,
                 "%s: full_range %d (expected %d)", c->name, info.full_range,
                 c->full_range);
        QW_CHECK(st, info.subsampling_x == c->subsampling_x &&
                         info.subsampling_y == c->subsampling_y,
                 "%s: subsampling %d/%d", c->name, info.subsampling_x,
                 info.subsampling_y);
        QW_CHECK(st, info.tile_count == 1, "%s: tile count %d", c->name,
                 info.tile_count);
        QW_CHECK(st, info.frame_type == 0, "%s: frame type %d", c->name,
                 info.frame_type);
    }

    /* Full planar decode. */
    memset(&image, 0, sizeof(image));
    rc = qwav1_decode(obu, obu_size, &image);
    QW_CHECK(st, rc == QWAV1_OK, "%s: decode rc=%d (%s)", c->name, rc,
             qwav1_status_string(rc));
    if (rc != QWAV1_OK) {
        free(obu);
        free(expected);
        return;
    }
    QW_CHECK(st, image.width == c->width && image.height == c->height,
             "%s: decoded %dx%d", c->name, image.width, image.height);
    QW_CHECK(st, image.bit_depth == 8 && image.num_planes == 3,
             "%s: format %d-bit/%d planes", c->name, image.bit_depth,
             image.num_planes);
    QW_CHECK(st, image.subsampling_x == c->subsampling_x &&
                     image.subsampling_y == c->subsampling_y,
             "%s: decoded subsampling %d/%d", c->name, image.subsampling_x,
             image.subsampling_y);
    {
        int cw = (c->width + c->subsampling_x) >> c->subsampling_x;
        int ch = (c->height + c->subsampling_y) >> c->subsampling_y;
        QW_CHECK(st, image.strides[0] == c->width, "%s: luma stride %d",
                 c->name, image.strides[0]);
        QW_CHECK(st, image.strides[1] == cw && image.strides[2] == cw,
                 "%s: chroma stride %d/%d (expected %d)", c->name,
                 image.strides[1], image.strides[2], cw);
        QW_CHECK(st, image.planes[0] && image.planes[1] && image.planes[2],
                 "%s: missing plane", c->name);
        (void)ch;
        /* Plane samples must stay in the 8-bit range and (for known streams)
         * the luma plane must not be a constant placeholder. */
        {
            int nonzero = 0;
            size_t count = (size_t)c->width * (size_t)c->height;
            for (size_t i = 0; i < count; i += 37)
                if (image.planes[0][i] != image.planes[0][0]) nonzero = 1;
            QW_CHECK(st, nonzero || c->width * c->height <= 16,
                     "%s: luma plane is constant", c->name);
        }
    }

    /* YUV -> RGB24 must reproduce the Image reference bytes exactly. */
    {
        uint8_t *rgb = (uint8_t *)malloc(rgb_bytes);
        QW_CHECK(st, rgb != NULL, "%s: out of memory", c->name);
        if (rgb) {
            rc = qwav1_yuv_to_rgb8(&image, rgb, rgb_bytes);
            QW_CHECK(st, rc == QWAV1_OK, "%s: yuv_to_rgb8 rc=%d", c->name, rc);
            mismatch = 0;
            sad = 0;
            if (rc == QWAV1_OK) {
                mismatch = (int)qw_test_compare_rgb(rgb, expected, rgb_bytes,
                                                    NULL, &sad);
            }
            QW_CHECK(st, mismatch == 0,
                     "%s: RGB mismatch count=%d sad=%llu", c->name, mismatch,
                     (unsigned long long)sad);
            free(rgb);
        }
    }

    /* Convenience wrapper must produce identical RGB24 bytes. */
    rc = qwav1_decode_rgb8(obu, obu_size, &decoded_rgb, &rgb_w, &rgb_h);
    QW_CHECK(st, rc == QWAV1_OK, "%s: decode_rgb8 rc=%d", c->name, rc);
    if (rc == QWAV1_OK) {
        QW_CHECK(st, rgb_w == c->width && rgb_h == c->height,
                 "%s: rgb8 %dx%d", c->name, rgb_w, rgb_h);
        QW_CHECK(st, decoded_rgb && memcmp(decoded_rgb, expected, rgb_bytes) == 0,
                 "%s: decode_rgb8 bytes differ", c->name);
        qwav1_buffer_free(decoded_rgb);
    }

    /* Identity (GBR) streams expose Y/U/V directly: plane 0 = green,
     * plane 1 = blue, plane 2 = red, and each equals the reference RGB
     * channel bit-exactly.  This is an independent YUV expectation. */
    if (c->matrix_coefficients == 0 && !c->subsampling_x && !c->subsampling_y) {
        size_t count = (size_t)c->width * (size_t)c->height;
        size_t bad = 0;
        for (size_t i = 0; i < count; ++i) {
            if (image.planes[1][i] != expected[i * 3u + 2u]) ++bad; /* B */
            if (image.planes[0][i] != expected[i * 3u + 1u]) ++bad; /* G */
            if (image.planes[2][i] != expected[i * 3u + 0u]) ++bad; /* R */
        }
        QW_CHECK(st, bad == 0, "%s: identity YUV mismatch (%zu)", c->name,
                 bad);
    }

    qwav1_image_free(&image);
    free(obu);
    free(expected);
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : "data/known";
    QwTestState st;
    size_t cases = sizeof(qw_known_cases) / sizeof(qw_known_cases[0]);
    memset(&st, 0, sizeof(st));
    for (size_t i = 0; i < cases; ++i) {
        run_case(&st, dir, &qw_known_cases[i]);
    }
    printf("known_decode: %d checks, %d failures\n", st.checks, st.failures);
    return st.failures == 0 ? 0 : 1;
}
