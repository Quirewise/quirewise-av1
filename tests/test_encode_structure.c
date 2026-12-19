/* Producer-side structural validation: OBU framing of our own streams,
 * header fields reported by the parser, determinism, compression and the
 * lossless/lossy metadata distinction. */

#include "test_util.h"

typedef struct ObuSpan {
    int type;
    size_t header_offset;
    size_t payload_offset;
    size_t payload_size;
    size_t total;
} ObuSpan;

static int read_leb(const uint8_t *data, size_t size, size_t *pos,
                    size_t *out_value)
{
    uint64_t value = 0;
    unsigned shift = 0;
    for (;;) {
        uint8_t byte;
        if (*pos >= size || shift > 56u) return 0;
        byte = data[(*pos)++];
        value |= (uint64_t)(byte & 0x7fu) << shift;
        shift += 7u;
        if ((byte & 0x80u) == 0u) break;
    }
    *out_value = (size_t)value;
    return 1;
}

/* Parses the OBU framing of the stream and records the first two OBUs. */
static int scan_obus(const uint8_t *data, size_t size, ObuSpan *first,
                     ObuSpan *second, size_t *obu_count)
{
    size_t pos = 0;
    size_t count = 0;
    while (pos < size) {
        ObuSpan obu;
        uint8_t header;
        size_t payload;
        if (pos + 2 > size) return 0;
        obu.header_offset = pos;
        header = data[pos++];
        if (header & 0x80u) return 0;
        if ((header & 0x01u) != 0u) return 0;
        if ((header >> 2) & 1) {
            if (pos >= size) return 0;
            ++pos;
        }
        obu.type = (header >> 3) & 0x0f;
        if (((header >> 1) & 1) == 0) return 0; /* we always write sizes */
        if (!read_leb(data, size, &pos, &payload)) return 0;
        if (payload > size - pos) return 0;
        obu.payload_offset = pos;
        obu.payload_size = payload;
        pos += payload;
        obu.total = pos - obu.header_offset;
        if (count == 0) *first = obu;
        if (count == 1) *second = obu;
        ++count;
    }
    *obu_count = count;
    return 1;
}

static void make_ramp_rgb(uint8_t *rgb, int w, int h)
{
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            uint8_t *p = rgb + ((size_t)y * (size_t)w + (size_t)x) * 3u;
            p[0] = (uint8_t)x;
            p[1] = (uint8_t)y;
            p[2] = (uint8_t)((x + y) / 2);
        }
}

static void test_obu_layout(QwTestState *st)
{
    int w = 64, h = 48;
    size_t raw = (size_t)w * (size_t)h * 3u;
    uint8_t *rgb = (uint8_t *)malloc(raw);
    uint8_t *obu = NULL;
    size_t obu_size = 0;
    QwAv1EncodeOptions qopts = QWAV1_ENCODE_OPTIONS_INIT;
    ObuSpan first, second;
    size_t count = 0;
    QwAv1StreamInfo info;
    int rc;

    make_ramp_rgb(rgb, w, h);
    qopts.qindex = 80;
    rc = qwav1_encode_rgb8(rgb, raw, w, h, &qopts, &obu, &obu_size);
    QW_CHECK(st, rc == QWAV1_OK && obu, "encode ramp 64x48");
    if (rc != QWAV1_OK || !obu) {
        free(rgb);
        return;
    }
    QW_CHECK(st, obu[0] == 0x0a, "first OBU byte 0x%02x", obu[0]);
    QW_CHECK(st, scan_obus(obu, obu_size, &first, &second, &count),
             "OBU framing scan");
    QW_CHECK(st, count == 2, "expected two OBUs, got %zu", count);
    QW_CHECK(st, first.type == 1, "first OBU type %d", first.type);
    QW_CHECK(st, second.type == 6, "second OBU type %d", second.type);
    QW_CHECK(st, second.header_offset == first.total,
             "OBUs are contiguous (%zu vs %zu)", second.header_offset,
             first.total);
    QW_CHECK(st, second.total == obu_size - second.header_offset,
             "second OBU covers the rest (%zu vs %zu)", second.total,
             obu_size - second.header_offset);
    QW_CHECK(st, obu[second.header_offset] == 0x32,
             "frame OBU header 0x%02x", obu[second.header_offset]);

    /* Header fields of the lossy 4:2:0 stream. */
    memset(&info, 0, sizeof(info));
    info.struct_size = (uint32_t)sizeof(info);
    rc = qwav1_parse(obu, obu_size, &info);
    QW_CHECK(st, rc == QWAV1_OK, "parse encoded stream rc=%d", rc);
    QW_CHECK(st, info.width == w && info.height == h, "parsed dims %dx%d",
             info.width, info.height);
    QW_CHECK(st, info.profile == 0 && info.subsampling_x == 1 &&
                     info.subsampling_y == 1,
             "profile/subsampling %d %d/%d", info.profile,
             info.subsampling_x, info.subsampling_y);
    QW_CHECK(st, info.matrix_coefficients == 6 && info.full_range == 1,
             "colour config matrix=%d range=%d", info.matrix_coefficients,
             info.full_range);
    QW_CHECK(st, info.base_q_idx == 80 && info.coded_lossless == 0,
             "lossy metadata q=%d lossless=%d", info.base_q_idx,
             info.coded_lossless);
    QW_CHECK(st, info.still_picture == 1 &&
                     info.reduced_still_picture_header == 1 &&
                     info.frame_type == 0 && info.show_frame == 1,
             "still-picture header flags");
    QW_CHECK(st, info.tile_cols == 1 && info.tile_rows == 1 &&
                     info.tile_count == 1,
             "tile layout %d/%d/%d", info.tile_cols, info.tile_rows,
             info.tile_count);
    QW_CHECK(st, info.use_superres == 0 && info.monochrome == 0 &&
                     info.allow_intrabc == 0,
             "feature flags superres=%d mono=%d intrabc=%d", info.use_superres,
             info.monochrome, info.allow_intrabc);

    qwav1_buffer_free(obu);
    obu = NULL;
    obu_size = 0;

    /* Lossless 4:4:4 identity stream. */
    qopts.qindex = 0;
    rc = qwav1_encode_rgb8(rgb, raw, w, h, &qopts, &obu, &obu_size);
    QW_CHECK(st, rc == QWAV1_OK && obu, "encode lossless");
    if (rc == QWAV1_OK && obu) {
        memset(&info, 0, sizeof(info));
        info.struct_size = (uint32_t)sizeof(info);
        QW_CHECK(st, qwav1_parse(obu, obu_size, &info) == QWAV1_OK, "parse lossless");
        QW_CHECK(st, info.profile == 1 && info.subsampling_x == 0 &&
                         info.subsampling_y == 0,
                 "lossless profile/subsampling %d %d/%d", info.profile,
                 info.subsampling_x, info.subsampling_y);
        QW_CHECK(st, info.matrix_coefficients == 0 && info.full_range == 1,
                 "lossless identity %d/%d", info.matrix_coefficients,
                 info.full_range);
        QW_CHECK(st, info.coded_lossless == 1 && info.base_q_idx == 0,
                 "lossless flags %d/%d", info.coded_lossless, info.base_q_idx);
        QW_CHECK(st, scan_obus(obu, obu_size, &first, &second, &count) &&
                         count == 2 && second.type == 6,
                 "lossless OBU layout");
        qwav1_buffer_free(obu);
    }

    free(rgb);
}

static void test_determinism_and_size(QwTestState *st)
{
    int w = 128, h = 96;
    size_t raw = (size_t)w * (size_t)h * 3u;
    uint8_t *rgb = (uint8_t *)malloc(raw);
    uint8_t *a = NULL, *b = NULL, *c = NULL;
    size_t as = 0, bs = 0, cs = 0;
    QwAv1EncodeOptions lossless = QWAV1_ENCODE_OPTIONS_INIT;
    QwAv1EncodeOptions lossy = QWAV1_ENCODE_OPTIONS_INIT;
    int rc;

    make_ramp_rgb(rgb, w, h);
    lossless.qindex = 0;
    lossy.qindex = 80;
    rc = qwav1_encode_rgb8(rgb, raw, w, h, &lossless, &a, &as);
    QW_CHECK(st, rc == QWAV1_OK, "determinism lossless #1");
    rc = qwav1_encode_rgb8(rgb, raw, w, h, &lossless, &b, &bs);
    QW_CHECK(st, rc == QWAV1_OK, "determinism lossless #2");
    QW_CHECK(st, as == bs && a && b && memcmp(a, b, as) == 0,
             "lossless encoding is deterministic (%zu vs %zu)", as, bs);

    /* Encode a different image in between; the next encode must be identical
     * to the first (no state leaks between calls). */
    {
        int w2 = 32, h2 = 24;
        size_t raw2 = (size_t)w2 * (size_t)h2 * 3u;
        uint8_t *rgb2 = (uint8_t *)calloc(raw2, 1);
        uint8_t *other = NULL;
        size_t other_size = 0;
        rc = qwav1_encode_rgb8(rgb2, raw2, w2, h2, &lossy, &other, &other_size);
        QW_CHECK(st, rc == QWAV1_OK && other_size > 0, "interleaved encode");
        qwav1_buffer_free(other);
        free(rgb2);
    }
    rc = qwav1_encode_rgb8(rgb, raw, w, h, &lossless, &c, &cs);
    QW_CHECK(st, rc == QWAV1_OK && cs == as && c && memcmp(a, c, as) == 0,
             "no encoder state carry-over (%zu vs %zu)", cs, as);

    /* Lossless 4:4:4 compresses the smooth ramp below the raw RGB size; and
     * lossy 4:2:0 is smaller than lossless. */
    QW_CHECK(st, as < raw, "lossless size %zu should be < raw %zu", as, raw);
    {
        uint8_t *lossy_obu = NULL;
        size_t lossy_size = 0;
        rc = qwav1_encode_rgb8(rgb, raw, w, h, &lossy, &lossy_obu, &lossy_size);
        QW_CHECK(st, rc == QWAV1_OK, "encode lossy");
        QW_CHECK(st, lossy_size > 0 && lossy_size < as,
                 "lossy size %zu should be < lossless %zu", lossy_size, as);
        QW_CHECK(st, lossy_obu[0] == 0x0a, "lossy starts with sequence OBU");
        qwav1_buffer_free(lossy_obu);
    }

    qwav1_buffer_free(a);
    qwav1_buffer_free(b);
    qwav1_buffer_free(c);
    free(rgb);
}

static void test_explicit_subsampling(QwTestState *st)
{
    int w = 32, h = 24;
    size_t raw = (size_t)w * (size_t)h * 3u;
    uint8_t *rgb = (uint8_t *)malloc(raw);
    uint8_t *obu = NULL;
    size_t obu_size = 0;
    QwAv1EncodeOptions opts = QWAV1_ENCODE_OPTIONS_INIT;
    QwAv1StreamInfo info;
    int rc;

    make_ramp_rgb(rgb, w, h);
    opts.qindex = 64;
    opts.subsampling = 2; /* force 4:4:4 lossy */
    rc = qwav1_encode_rgb8(rgb, raw, w, h, &opts, &obu, &obu_size);
    QW_CHECK(st, rc == QWAV1_OK, "encode 4:4:4 lossy rc=%d", rc);
    if (rc == QWAV1_OK && obu) {
        memset(&info, 0, sizeof(info));
        info.struct_size = (uint32_t)sizeof(info);
        QW_CHECK(st, qwav1_parse(obu, obu_size, &info) == QWAV1_OK, "parse 444 lossy");
        QW_CHECK(st, info.profile == 1 && info.subsampling_x == 0 &&
                         info.subsampling_y == 0 && info.base_q_idx == 64 &&
                         info.coded_lossless == 0,
                 "444 lossy metadata profile=%d ss=%d/%d q=%d lossless=%d",
                 info.profile, info.subsampling_x, info.subsampling_y,
                 info.base_q_idx, info.coded_lossless);
        qwav1_buffer_free(obu);
    }
    free(rgb);
}

int main(int argc, char **argv)
{
    QwTestState st;
    (void)argc;
    (void)argv;
    memset(&st, 0, sizeof(st));
    test_obu_layout(&st);
    test_determinism_and_size(&st);
    test_explicit_subsampling(&st);
    printf("encode_structure: %d checks, %d failures\n", st.checks, st.failures);
    return st.failures == 0 ? 0 : 1;
}
