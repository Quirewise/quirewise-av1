/* Public API contract tests: version/ABI, status strings, invalid arguments,
 * ownership helpers and option validation. */

#include "test_util.h"

static void test_version(QwTestState *st)
{
    QW_CHECK(st, strcmp(qwav1_version_string(), QWAV1_VERSION_STRING) == 0,
             "version string mismatch");
    QW_CHECK(st, qwav1_abi_version() == QWAV1_ABI_VERSION, "ABI mismatch");
    QW_CHECK(st, QWAV1_VERSION_MAJOR == 0 && QWAV1_VERSION_MINOR == 1 &&
                     QWAV1_VERSION_PATCH == 0,
             "header version macros");
    for (int code = 0; code >= -10; --code)
        QW_CHECK(st, qwav1_status_string(code) != NULL, "status string %d", code);
    QW_CHECK(st, qwav1_status_string(12345) != NULL, "unknown status string");
}

static void test_argument_checks(QwTestState *st)
{
    uint8_t junk[16] = { 0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a,
                         0, 0, 0, 0, 0, 0, 0, 0 };
    QwAv1Image image;
    QwAv1StreamInfo info;
    uint8_t *buf = NULL;
    size_t size = 0;
    uint8_t rgb[64];
    QwAv1EncodeOptions opts = QWAV1_ENCODE_OPTIONS_INIT;

    QW_CHECK(st, qwav1_probe(NULL, 0) == 0, "probe NULL");
    QW_CHECK(st, qwav1_probe(junk, sizeof(junk)) == 0, "probe PNG junk");

    QW_CHECK(st, qwav1_parse(NULL, 0, &info) == QWAV1_ERR_INVALID_ARGUMENT,
             "parse NULL");
    QW_CHECK(st, qwav1_parse(junk, sizeof(junk), NULL) == QWAV1_ERR_INVALID_ARGUMENT,
             "parse NULL info");
    memset(&info, 0, sizeof(info));
    QW_CHECK(st, qwav1_parse(junk, sizeof(junk), &info) == QWAV1_ERR_MALFORMED,
             "parse junk");
    QW_CHECK(st, qwav1_parse(junk, 1, &info) < 0, "parse one byte");
    QW_CHECK(st, qwav1_parse(junk, sizeof(junk), &info) < 0, "parse junk again");

    memset(&image, 0, sizeof(image));
    QW_CHECK(st, qwav1_decode(NULL, 0, &image) == QWAV1_ERR_INVALID_ARGUMENT,
             "decode NULL");
    QW_CHECK(st, qwav1_decode(junk, sizeof(junk), &image) == QWAV1_ERR_MALFORMED,
             "decode junk");
    QW_CHECK(st, qwav1_decode(junk, sizeof(junk), NULL) == QWAV1_ERR_INVALID_ARGUMENT,
             "decode NULL out");
    QW_CHECK(st, qwav1_decode_rgb8(junk, sizeof(junk), NULL, NULL, NULL) ==
                     QWAV1_ERR_INVALID_ARGUMENT,
             "decode_rgb8 NULL out");
    QW_CHECK(st, qwav1_decode_rgb8(NULL, 0, &buf, NULL, NULL) ==
                     QWAV1_ERR_INVALID_ARGUMENT,
             "decode_rgb8 NULL data");
    QW_CHECK(st, buf == NULL, "decode_rgb8 cleared out on failure");

    QW_CHECK(st, qwav1_yuv_to_rgb8(NULL, rgb, sizeof(rgb)) ==
                     QWAV1_ERR_INVALID_ARGUMENT,
             "yuv_to_rgb8 NULL image");
    memset(&image, 0, sizeof(image));
    image.width = 8;
    image.height = 8;
    image.bit_depth = 8;
    image.num_planes = 1;
    image.strides[0] = 8;
    image.planes[0] = (uint16_t *)calloc(64, sizeof(uint16_t));
    QW_CHECK(st, qwav1_yuv_to_rgb8(&image, rgb, sizeof(rgb)) ==
                     QWAV1_ERR_BUFFER_TOO_SMALL,
             "yuv_to_rgb8 small buffer");
    QW_CHECK(st, qwav1_yuv_to_rgb8(&image, NULL, sizeof(rgb)) ==
                     QWAV1_ERR_INVALID_ARGUMENT,
             "yuv_to_rgb8 NULL rgb");
    free(image.planes[0]);

    image.width = 0;
    memset(&image, 0, sizeof(image));
    QW_CHECK(st, qwav1_yuv_to_rgb8(&image, rgb, sizeof(rgb)) ==
                     QWAV1_ERR_INVALID_ARGUMENT,
             "yuv_to_rgb8 empty image");

    QW_CHECK(st, qwav1_encode(NULL, &opts, &buf, &size) ==
                     QWAV1_ERR_INVALID_ARGUMENT,
             "encode NULL src");
    QW_CHECK(st, qwav1_encode_rgb8(NULL, 0, 8, 8, &opts, &buf, &size) ==
                     QWAV1_ERR_INVALID_ARGUMENT,
             "encode_rgb8 NULL");
    QW_CHECK(st, qwav1_encode_rgb8(junk, 16, 8, 8, &opts, &buf, &size) ==
                     QWAV1_ERR_INVALID_ARGUMENT,
             "encode_rgb8 small input");
    QW_CHECK(st, buf == NULL && size == 0, "encode failure clears outputs");

    qwav1_image_free(NULL);
    qwav1_buffer_free(NULL);
    memset(&image, 0, sizeof(image));
    qwav1_image_free(&image);
    QW_CHECK(st, image.planes[0] == NULL && image.width == 0,
             "image_free zeroes structure");
}

static void test_encode_validation(QwTestState *st)
{
    uint16_t y[64 * 64];
    uint16_t u[32 * 32];
    uint16_t v[32 * 32];
    QwAv1Image img;
    QwAv1EncodeOptions opts = QWAV1_ENCODE_OPTIONS_INIT;
    uint8_t *obu = NULL;
    size_t obu_size = 0;
    uint8_t *rgb = (uint8_t *)calloc(8 * 8 * 3, 1);

    for (int i = 0; i < 64 * 64; ++i) y[i] = (uint16_t)(i & 0x3f);
    for (int i = 0; i < 32 * 32; ++i) { u[i] = 128; v[i] = 128; }
    memset(&img, 0, sizeof(img));
    img.width = 8;
    img.height = 8;
    img.bit_depth = 8;
    img.num_planes = 3;
    img.subsampling_x = 1;
    img.subsampling_y = 1;
    img.full_range = 1;
    img.matrix_coefficients = 6;
    img.planes[0] = y;
    img.planes[1] = u;
    img.planes[2] = v;
    img.strides[0] = 8;
    img.strides[1] = 4;
    img.strides[2] = 4;

    /* Invalid qindex. */
    opts.qindex = 256;
    QW_CHECK(st, qwav1_encode(&img, &opts, &obu, &obu_size) ==
                     QWAV1_ERR_INVALID_ARGUMENT,
             "qindex 256");
    opts.qindex = -1;
    QW_CHECK(st, qwav1_encode(&img, &opts, &obu, &obu_size) ==
                     QWAV1_ERR_INVALID_ARGUMENT,
             "qindex -1");
    opts.qindex = 80;

    /* Unsupported 4:2:2 input. */
    img.subsampling_x = 1;
    img.subsampling_y = 0;
    QW_CHECK(st, qwav1_encode(&img, &opts, &obu, &obu_size) ==
                     QWAV1_ERR_UNSUPPORTED_FEATURE,
             "4:2:2 encode rejected");
    img.subsampling_x = 1;
    img.subsampling_y = 1;

    /* Identity matrix with subsampling is invalid. */
    img.matrix_coefficients = 0;
    QW_CHECK(st, qwav1_encode(&img, &opts, &obu, &obu_size) ==
                     QWAV1_ERR_INVALID_ARGUMENT,
             "identity 4:2:0 rejected");
    /* Identity matrix with limited range is invalid. */
    img.matrix_coefficients = 0;
    img.subsampling_x = 0;
    img.subsampling_y = 0;
    img.full_range = 0;
    img.strides[1] = 8;
    img.strides[2] = 8;
    QW_CHECK(st, qwav1_encode(&img, &opts, &obu, &obu_size) ==
                     QWAV1_ERR_INVALID_ARGUMENT,
             "identity limited range rejected");
    img.matrix_coefficients = 6;
    img.full_range = 1;
    img.subsampling_x = 1;
    img.subsampling_y = 1;
    img.strides[1] = 4;
    img.strides[2] = 4;

    /* Missing plane. */
    img.planes[2] = NULL;
    QW_CHECK(st, qwav1_encode(&img, &opts, &obu, &obu_size) ==
                     QWAV1_ERR_INVALID_ARGUMENT,
             "missing plane rejected");
    img.planes[2] = v;

    /* Stride smaller than the plane width. */
    img.strides[0] = 7;
    QW_CHECK(st, qwav1_encode(&img, &opts, &obu, &obu_size) ==
                     QWAV1_ERR_INVALID_ARGUMENT,
             "small stride rejected");
    img.strides[0] = 8;

    /* Unsupported bit depth in encode input. */
    img.bit_depth = 10;
    QW_CHECK(st, qwav1_encode(&img, &opts, &obu, &obu_size) ==
                     QWAV1_ERR_INVALID_ARGUMENT,
             "10-bit encode input rejected");
    img.bit_depth = 8;

    /* Dimension and single-tile limits (checked before touching planes). */
    img.width = 4097;
    img.height = 8;
    img.strides[0] = 4097;
    QW_CHECK(st, qwav1_encode(&img, &opts, &obu, &obu_size) ==
                     QWAV1_ERR_LIMIT_EXCEEDED,
             "width limit");
    img.width = 4096;
    img.height = 4096;
    img.strides[0] = 4096;
    QW_CHECK(st, qwav1_encode(&img, &opts, &obu, &obu_size) ==
                     QWAV1_ERR_LIMIT_EXCEEDED,
             "pixel limit");
    {
        /* Within the pixel budget, but requiring more than 2304 single-tile
         * superblocks (63 x 37 = 2331). */
        static uint16_t dummy = 0;
        QwAv1Image big;
        memset(&big, 0, sizeof(big));
        big.width = 4000;
        big.height = 2350;
        big.bit_depth = 8;
        big.num_planes = 3;
        big.subsampling_x = 1;
        big.subsampling_y = 1;
        big.full_range = 1;
        big.matrix_coefficients = 6;
        big.planes[0] = &dummy;
        big.planes[1] = &dummy;
        big.planes[2] = &dummy;
        big.strides[0] = 4000;
        big.strides[1] = 2000;
        big.strides[2] = 2000;
        QW_CHECK(st, qwav1_encode(&big, &opts, &obu, &obu_size) ==
                         QWAV1_ERR_LIMIT_EXCEEDED,
                 "single-tile superblock limit");
    }

    /* NULL options selects documented defaults (lossy qindex 80). */
    img.width = 8;
    img.height = 8;
    img.strides[0] = 8;
    QW_CHECK(st, qwav1_encode(&img, NULL, &obu, &obu_size) == QWAV1_OK,
             "NULL options defaults");
    if (obu) {
        QwAv1StreamInfo info;
        memset(&info, 0, sizeof(info));
        info.struct_size = (uint32_t)sizeof(info);
        QW_CHECK(st, qwav1_parse(obu, obu_size, &info) == QWAV1_OK &&
                         info.base_q_idx == 80,
                 "NULL options qindex default=%d", info.base_q_idx);
        qwav1_buffer_free(obu);
        obu = NULL;
    }

    free(rgb);
}

int main(void)
{
    QwTestState st;
    memset(&st, 0, sizeof(st));
    test_version(&st);
    test_argument_checks(&st);
    test_encode_validation(&st);
    printf("api: %d checks, %d failures\n", st.checks, st.failures);
    return st.failures == 0 ? 0 : 1;
}
