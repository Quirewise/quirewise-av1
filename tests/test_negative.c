/* Negative tests: damaged input, unsupported bit depth and explicitly
 * rejected features (multi-tile, super-resolution, monochrome).
 *
 * The feature-rejection streams are minimal spec-shaped OBU streams built by
 * the test's own bit writer; qwav1_parse() must accept their headers and
 * qwav1_decode() must reject them with the documented status before
 * attempting to reconstruct pixels. */

#include "test_util.h"

/* ---------------- tiny bit writer / OBU builder ---------------- */

typedef struct TestBits {
    uint8_t data[4096];
    size_t size;
    uint32_t acc;
    int bits;
} TestBits;

static void tb_init(TestBits *b)
{
    memset(b, 0, sizeof(*b));
}

static void tb_put(TestBits *b, uint32_t value, int count)
{
    for (int i = count - 1; i >= 0; --i) {
        b->acc = (b->acc << 1) | ((value >> i) & 1u);
        ++b->bits;
        if (b->bits == 8) {
            b->data[b->size++] = (uint8_t)b->acc;
            b->acc = 0;
            b->bits = 0;
        }
    }
}

static void tb_align(TestBits *b)
{
    while (b->bits != 0) tb_put(b, 0, 1);
}

static void tb_trailing(TestBits *b)
{
    tb_put(b, 1, 1);
    tb_align(b);
}

static int tb_bits_needed(uint32_t v)
{
    int n = 0;
    while (v) { v >>= 1; ++n; }
    return n ? n : 1;
}

static int tb_tile_log2(int block, int target)
{
    int k = 0;
    while (k < 31 && (block << k) < target) ++k;
    return k;
}

static void tb_obu(uint8_t *out, size_t *out_size, int type,
                   const TestBits *payload)
{
    size_t p = 0;
    size_t size = payload->size;
    out[p++] = (uint8_t)(((type & 0x0f) << 3) | 0x02);
    do {
        uint8_t byte = (uint8_t)(size & 0x7f);
        size >>= 7;
        if (size) byte |= 0x80;
        out[p++] = byte;
    } while (size);
    memcpy(out + p, payload->data, payload->size);
    p += payload->size;
    *out_size = p;
}

/* Builds a reduced-still-picture sequence header OBU. */
static void build_seq(TestBits *b, int w, int h, int profile, int mono,
                      int matrix, int cp, int tc, int full_range,
                      int enable_superres)
{
    int nbw = tb_bits_needed((uint32_t)(w - 1));
    int nbh = tb_bits_needed((uint32_t)(h - 1));
    tb_init(b);
    tb_put(b, (uint32_t)profile, 3);
    tb_put(b, 1, 1);
    tb_put(b, 1, 1);
    tb_put(b, 0, 5); /* level 2.0 */
    tb_put(b, (uint32_t)(nbw - 1), 4);
    tb_put(b, (uint32_t)(nbh - 1), 4);
    tb_put(b, (uint32_t)(w - 1), nbw);
    tb_put(b, (uint32_t)(h - 1), nbh);
    tb_put(b, 0, 1); /* use_128x128_superblock */
    tb_put(b, 0, 1); /* enable_filter_intra */
    tb_put(b, 0, 1); /* enable_intra_edge_filter */
    tb_put(b, enable_superres ? 1u : 0u, 1);
    tb_put(b, 0, 1); /* enable_cdef */
    tb_put(b, 0, 1); /* enable_restoration */
    tb_put(b, 0, 1); /* high_bitdepth */
    if (profile != 1) tb_put(b, mono ? 1u : 0u, 1);
    if (mono) {
        tb_put(b, 0, 1); /* color_description_present */
        tb_put(b, full_range ? 1u : 0u, 1);
    } else {
        tb_put(b, 1, 1); /* color_description_present */
        tb_put(b, (uint32_t)cp, 8);
        tb_put(b, (uint32_t)tc, 8);
        tb_put(b, (uint32_t)matrix, 8);
        tb_put(b, full_range ? 1u : 0u, 1);
        if (profile == 0) tb_put(b, 0, 2); /* chroma_sample_position */
        tb_put(b, 0, 1); /* separate_uv_delta_q */
    }
    tb_put(b, 0, 1); /* film_grain_params_present */
    tb_trailing(b);
}

/* Builds a reduced key-frame header.  For single-tile streams
 * tiles_cols == 1; for the two-tile case write one extra uniform-spacing
 * increment bit plus the multi-tile fields. */
static void build_frame_header(TestBits *b, int w, int h, int mono,
                               int qindex, int superres_enable,
                               int use_superres, int tiles_cols)
{
    int num_planes = mono ? 1 : 3;
    int sb_cols = ((2 * ((w + 7) >> 3)) + 15) / 16;
    int sb_rows = ((2 * ((h + 7) >> 3)) + 15) / 16;
    int max_log2_cols = tb_tile_log2(1, sb_cols < 64 ? sb_cols : 64);
    int max_log2_rows = tb_tile_log2(1, sb_rows < 64 ? sb_rows : 64);
    int log2_cols = 0;
    int log2_rows = 0;
    tb_init(b);
    tb_put(b, 1, 1); /* disable_cdf_update */
    tb_put(b, 0, 1); /* allow_screen_content_tools */
    if (superres_enable) {
        tb_put(b, use_superres ? 1u : 0u, 1);
        if (use_superres) tb_put(b, 0, 3); /* superres_denom = 9 */
    }
    tb_put(b, 0, 1); /* render size differs */
    /* tile_info */
    tb_put(b, 1, 1); /* uniform_spacing */
    if (tiles_cols == 2) {
        if (max_log2_cols > 0) {
            tb_put(b, 1, 1); /* increment log2_cols */
            ++log2_cols;
        }
    } else {
        if (max_log2_cols > 0) tb_put(b, 0, 1);
    }
    {
        int min_log2_rows = 0 - log2_cols;
        if (min_log2_rows < 0) min_log2_rows = 0;
        log2_rows = min_log2_rows;
        if (log2_rows < max_log2_rows) tb_put(b, 0, 1);
    }
    if (log2_cols + log2_rows > 0 && tiles_cols > 1) {
        tb_put(b, 0, log2_cols + log2_rows); /* context_update_tile_id */
        tb_put(b, 0, 2); /* tile_size_bytes - 1 */
    }
    /* frame header tail */
    tb_put(b, (uint32_t)qindex, 8);
    tb_put(b, 0, 1); /* delta_q_y_dc */
    if (num_planes > 1) {
        tb_put(b, 0, 1); /* delta_q_u_dc */
        tb_put(b, 0, 1); /* delta_q_u_ac */
    }
    tb_put(b, 0, 1); /* using_qmatrix */
    tb_put(b, 0, 1); /* segmentation.enabled */
    if (qindex > 0) tb_put(b, 0, 1); /* delta_q_present */
    if (qindex > 0) {
        tb_put(b, 0, 6); /* loop_filter_level[0] */
        tb_put(b, 0, 6); /* loop_filter_level[1] */
        tb_put(b, 0, 3); /* loop_filter_sharpness */
        tb_put(b, 0, 1); /* loop_filter_delta_enabled */
        tb_put(b, 0, 1); /* tx_mode = TX_MODE_LARGEST */
    }
    tb_put(b, 0, 1); /* reduced_tx_set_used */
    tb_align(b);
}

static int build_stream(uint8_t *out, size_t cap, int w, int h, int profile,
                        int mono,
                        int superres_enable, int use_superres, int tiles_cols)
{
    TestBits seq, fh, frame;
    uint8_t seq_obu[256];
    size_t seq_size = 0;
    size_t pos = 0;
    build_seq(&seq, w, h, profile, mono, 6, 1, 13, 1, superres_enable);
    tb_obu(seq_obu, &seq_size, 1, &seq);
    if (seq_size > cap) return 0;
    memcpy(out, seq_obu, seq_size);
    pos = seq_size;
    build_frame_header(&fh, w, h, mono, 80, superres_enable, use_superres,
                       tiles_cols);
    tb_init(&frame);
    /* Frame header bits are followed by byte-aligned tile-group data. */
    memcpy(frame.data, fh.data, fh.size);
    frame.size = fh.size;
    if (tiles_cols == 1) {
        for (int i = 0; i < 8; ++i) frame.data[frame.size++] = 0;
    } else {
        /* tile_start_and_end_present_flag = 0, then one tile-size byte and
         * two 16-byte tiles. */
        frame.data[frame.size++] = 0x00;
        frame.data[frame.size++] = 15; /* tile0 size - 1 */
        for (int i = 0; i < 16; ++i) frame.data[frame.size++] = 0;
        for (int i = 0; i < 16; ++i) frame.data[frame.size++] = 0;
    }
    {
        uint8_t obu[512];
        size_t n = 0;
        tb_obu(obu, &n, 6, &frame);
        if (pos + n > cap) return 0;
        memcpy(out + pos, obu, n);
        pos += n;
    }
    return (int)pos;
}

/* Builds a non-reduced sequence header (timing/display/inter tool flags all
 * zero, 8-bit 4:2:0) followed by a frame OBU whose first byte is supplied by
 * the caller (show_existing / inter frame type markers). */
static int build_nonreduced_stream(uint8_t *out, size_t cap,
                                   uint8_t frame_first_byte)
{
    TestBits seq, fh;
    uint8_t obu[512];
    size_t n = 0;
    size_t pos = 0;
    int w = 32, h = 24;
    int nbw = tb_bits_needed((uint32_t)(w - 1));
    int nbh = tb_bits_needed((uint32_t)(h - 1));
    tb_init(&seq);
    tb_put(&seq, 0, 3); /* profile */
    tb_put(&seq, 1, 1); /* still_picture */
    tb_put(&seq, 0, 1); /* reduced_still_picture_header = 0 */
    tb_put(&seq, 0, 1); /* timing_info_present */
    tb_put(&seq, 0, 1); /* display_model_info_present */
    tb_put(&seq, 0, 5); /* operating_points_minus_1 = 0 */
    tb_put(&seq, 0, 12); /* operating_point_idc[0] */
    tb_put(&seq, 0, 5); /* seq_level_idx[0] */
    tb_put(&seq, (uint32_t)(nbw - 1), 4);
    tb_put(&seq, (uint32_t)(nbh - 1), 4);
    tb_put(&seq, (uint32_t)(w - 1), nbw);
    tb_put(&seq, (uint32_t)(h - 1), nbh);
    tb_put(&seq, 0, 1); /* frame_id_numbers_present */
    tb_put(&seq, 0, 1); /* use_128x128_superblock */
    tb_put(&seq, 0, 1); /* enable_filter_intra */
    tb_put(&seq, 0, 1); /* enable_intra_edge_filter */
    tb_put(&seq, 0, 1); /* enable_interintra_compound */
    tb_put(&seq, 0, 1); /* enable_masked_compound */
    tb_put(&seq, 0, 1); /* enable_warped_motion */
    tb_put(&seq, 0, 1); /* enable_dual_filter */
    tb_put(&seq, 0, 1); /* enable_order_hint */
    tb_put(&seq, 0, 1); /* seq_force_screen_content_tools present flag */
    tb_put(&seq, 0, 1); /* seq_force_screen_content_tools = 0 */
    tb_put(&seq, 0, 1); /* enable_superres */
    tb_put(&seq, 0, 1); /* enable_cdef */
    tb_put(&seq, 0, 1); /* enable_restoration */
    tb_put(&seq, 0, 1); /* high_bitdepth */
    tb_put(&seq, 0, 1); /* monochrome */
    tb_put(&seq, 0, 1); /* color_description_present */
    tb_put(&seq, 1, 1); /* color_range */
    tb_put(&seq, 0, 2); /* chroma_sample_position */
    tb_put(&seq, 0, 1); /* separate_uv_delta_q */
    tb_put(&seq, 0, 1); /* film_grain_params_present */
    tb_trailing(&seq);
    tb_obu(obu, &n, 1, &seq);
    if (n > cap) return 0;
    memcpy(out, obu, n);
    pos = n;
    /* Frame OBU with only the first header byte filled: enough for the
     * pre-scan that rejects non-key frames before parsing. */
    tb_init(&fh);
    fh.data[fh.size++] = frame_first_byte;
    for (int i = 0; i < 7; ++i) fh.data[fh.size++] = 0;
    tb_obu(obu, &n, 6, &fh);
    if (pos + n > cap) return 0;
    memcpy(out + pos, obu, n);
    pos += n;
    return (int)pos;
}

/* ---------------- individual tests ---------------- */

static int expect_error(const uint8_t *data, size_t size, const char *what)
{
    QwAv1Image img;
    int rc;
    memset(&img, 0, sizeof(img));
    rc = qwav1_decode(data, size, &img);
    if (rc == QWAV1_OK) {
        qwav1_image_free(&img);
        fprintf(stderr, "expected error for %s but decode succeeded\n", what);
        return 0;
    }
    return 1;
}

static void test_known_corruption(QwTestState *st, const char *dir)
{
    char path[1024];
    size_t size = 0;
    uint8_t *data;
    uint8_t *mut;
    QwAv1StreamInfo info;
    size_t seq_len;

    data = qw_test_read_file(qw_test_path(path, sizeof(path), dir,
                                          "avif_plain_32x24.obu"), &size);
    if (!data) {
        QW_CHECK(st, 0, "cannot read known fixture");
        return;
    }
    seq_len = 2u + (size_t)data[1]; /* header + one-byte leb + payload */
    QW_CHECK(st, seq_len < size, "fixture layout");

    /* Truncated OBU framing must be reported as truncated. */
    {
        static const size_t cuts[] = { 1, 2, 3, 5, 9 };
        for (size_t i = 0; i < sizeof(cuts) / sizeof(cuts[0]); ++i) {
            QwAv1Image img;
            int rc;
            memset(&img, 0, sizeof(img));
            rc = qwav1_decode(data, cuts[i], &img);
            QW_CHECK(st, rc == QWAV1_ERR_TRUNCATED,
                     "truncate at %zu -> rc=%d", cuts[i], rc);
            QW_CHECK(st, img.planes[0] == NULL, "truncate leaves image zeroed");
        }
        QW_CHECK(st, expect_error(data, size - 1, "truncated frame"),
                 "truncated frame accepted");
    }
    /* Sequence header without a frame is malformed. */
    QW_CHECK(st, expect_error(data, seq_len, "sequence only"),
             "sequence-only stream accepted");

    /* Forbidden bit / reserved bit in the first OBU header. */
    mut = (uint8_t *)malloc(size);
    memcpy(mut, data, size);
    mut[0] |= 0x80u;
    QW_CHECK(st, expect_error(mut, size, "forbidden bit"), "forbidden bit accepted");
    memcpy(mut, data, size);
    mut[0] |= 0x01u;
    QW_CHECK(st, expect_error(mut, size, "reserved bit"), "reserved bit accepted");

    /* Replace the frame OBU type with a reserved value: no frame remains. */
    memcpy(mut, data, size);
    mut[seq_len] = (uint8_t)((mut[seq_len] & ~0x78u) | (0u << 3));
    QW_CHECK(st, expect_error(mut, size, "missing frame OBU"),
             "stream without frame accepted");

    /* Sequence header profile 7 is invalid. */
    memcpy(mut, data, size);
    mut[2] |= 0xe0u;
    QW_CHECK(st, expect_error(mut, size, "invalid profile"),
             "invalid profile accepted");

    /* Truncate inside the frame header/tile size. */
    QW_CHECK(st, expect_error(data, seq_len + 2, "mid frame OBU"),
             "mid-frame truncation accepted");

    free(mut);
    free(data);
    (void)info;
}

static void test_bit_depth(QwTestState *st)
{
    /* Build a valid 32x24 4:2:0 lossless stream and flip the high_bitdepth
     * bit (bit 34 of the sequence-header payload) to obtain a 10-bit stream
     * with otherwise identical headers. */
    uint16_t y[32 * 24];
    uint16_t u[16 * 12];
    uint16_t v[16 * 12];
    QwAv1Image img;
    QwAv1EncodeOptions opts = QWAV1_ENCODE_OPTIONS_INIT;
    uint8_t *obu = NULL;
    size_t obu_size = 0;
    uint8_t *mut;
    QwAv1StreamInfo info;
    QwAv1Image out;
    int rc;
    for (int i = 0; i < 32 * 24; ++i) y[i] = (uint16_t)((i * 7) & 0xff);
    for (int i = 0; i < 16 * 12; ++i) { u[i] = 128; v[i] = 128; }
    memset(&img, 0, sizeof(img));
    img.width = 32;
    img.height = 24;
    img.bit_depth = 8;
    img.num_planes = 3;
    img.subsampling_x = 1;
    img.subsampling_y = 1;
    img.full_range = 1;
    img.matrix_coefficients = 6;
    img.planes[0] = y;
    img.planes[1] = u;
    img.planes[2] = v;
    img.strides[0] = 32;
    img.strides[1] = 16;
    img.strides[2] = 16;
    opts.qindex = 0;
    rc = qwav1_encode(&img, &opts, &obu, &obu_size);
    QW_CHECK(st, rc == QWAV1_OK && obu && obu_size > 16, "encode for bitdepth test");
    if (rc != QWAV1_OK || !obu || obu_size <= 16) {
        qwav1_buffer_free(obu);
        return;
    }
    mut = (uint8_t *)malloc(obu_size);
    memcpy(mut, obu, obu_size);
    /* OBU header(1) + leb128 size(1) + payload; bit 34 => byte 4, bit 2. */
    mut[2 + 4] |= 0x20u;
    memset(&info, 0, sizeof(info));
    info.struct_size = (uint32_t)sizeof(info);
    rc = qwav1_parse(mut, obu_size, &info);
    QW_CHECK(st, rc == QWAV1_OK && info.bit_depth == 10,
             "10-bit header parse rc=%d bit_depth=%d", rc, info.bit_depth);
    memset(&out, 0, sizeof(out));
    rc = qwav1_decode(mut, obu_size, &out);
    QW_CHECK(st, rc == QWAV1_ERR_UNSUPPORTED_BIT_DEPTH,
             "10-bit decode rc=%d (expected UNSUPPORTED_BIT_DEPTH)", rc);
    QW_CHECK(st, out.planes[0] == NULL, "10-bit decode leaves image zeroed");
    free(mut);
    qwav1_buffer_free(obu);
}

static void test_unsupported_features(QwTestState *st)
{
    uint8_t stream[2048];
    QwAv1StreamInfo info;
    QwAv1Image out;
    int n;
    int rc;

    /* Two tiles: parse succeeds, decode rejects with UNSUPPORTED_FEATURE. */
    n = build_stream(stream, sizeof(stream), 128, 64, 0, 0, 0, 0, 2);
    QW_CHECK(st, n > 0, "build multi-tile stream");
    memset(&info, 0, sizeof(info));
    info.struct_size = (uint32_t)sizeof(info);
    rc = qwav1_parse(stream, (size_t)n, &info);
    QW_CHECK(st, rc == QWAV1_OK, "multi-tile parse rc=%d", rc);
    QW_CHECK(st, info.tile_count == 2 && info.tile_cols == 2 && info.tile_rows == 1,
             "multi-tile info tiles=%d/%d/%d", info.tile_cols, info.tile_rows,
             info.tile_count);
    memset(&out, 0, sizeof(out));
    rc = qwav1_decode(stream, (size_t)n, &out);
    QW_CHECK(st, rc == QWAV1_ERR_UNSUPPORTED_FEATURE,
             "multi-tile decode rc=%d (expected UNSUPPORTED_FEATURE)", rc);

    /* Super-resolution enabled in the sequence and used by the frame. */
    n = build_stream(stream, sizeof(stream), 128, 64, 0, 0, 1, 1, 1);
    QW_CHECK(st, n > 0, "build superres stream");
    memset(&info, 0, sizeof(info));
    info.struct_size = (uint32_t)sizeof(info);
    rc = qwav1_parse(stream, (size_t)n, &info);
    QW_CHECK(st, rc == QWAV1_OK, "superres parse rc=%d", rc);
    QW_CHECK(st, info.use_superres == 1 && info.width == 128 &&
                     info.height == 64 && info.frame_width == 113,
             "superres info use=%d %dx%d coded=%dx%d", info.use_superres,
             info.width, info.height, info.frame_width, info.frame_height);
    memset(&out, 0, sizeof(out));
    rc = qwav1_decode(stream, (size_t)n, &out);
    QW_CHECK(st, rc == QWAV1_ERR_UNSUPPORTED_FEATURE,
             "superres decode rc=%d (expected UNSUPPORTED_FEATURE)", rc);

    /* Monochrome stream. */
    n = build_stream(stream, sizeof(stream), 32, 24, 0, 1, 0, 0, 1);
    QW_CHECK(st, n > 0, "build monochrome stream");
    memset(&info, 0, sizeof(info));
    info.struct_size = (uint32_t)sizeof(info);
    rc = qwav1_parse(stream, (size_t)n, &info);
    QW_CHECK(st, rc == QWAV1_OK, "monochrome parse rc=%d", rc);
    QW_CHECK(st, info.monochrome == 1 && info.bit_depth == 8,
             "monochrome info mono=%d", info.monochrome);
    memset(&out, 0, sizeof(out));
    rc = qwav1_decode(stream, (size_t)n, &out);
    QW_CHECK(st, rc == QWAV1_ERR_UNSUPPORTED_FEATURE,
             "monochrome decode rc=%d (expected UNSUPPORTED_FEATURE)", rc);

    /* Sanity: a single-tile, non-superres, colour stream built the same way
     * parses.  Its tile bytes are all zero, which is a syntactically valid
     * (but meaningless) arithmetic-coded tile: the decoder may accept it or
     * reject it, but it must not crash and must return clean ownership. */
    n = build_stream(stream, sizeof(stream), 32, 24, 0, 0, 0, 0, 1);
    QW_CHECK(st, n > 0, "build control stream");
    memset(&info, 0, sizeof(info));
    info.struct_size = (uint32_t)sizeof(info);
    rc = qwav1_parse(stream, (size_t)n, &info);
    QW_CHECK(st, rc == QWAV1_OK && info.tile_count == 1,
             "control parse rc=%d tiles=%d", rc, info.tile_count);
    memset(&out, 0, sizeof(out));
    rc = qwav1_decode(stream, (size_t)n, &out);
    QW_CHECK(st, rc <= QWAV1_OK, "control decode returned invalid code %d", rc);
    if (rc == QWAV1_OK) {
        QW_CHECK(st, out.width == 32 && out.height == 24 && out.planes[0],
                 "control decode dimensions");
        qwav1_image_free(&out);
    } else {
        QW_CHECK(st, out.planes[0] == NULL, "failed control decode zeroed");
    }

    /* Profile 2 (8-bit 4:2:2) headers parse, decode rejects the profile. */
    n = build_stream(stream, sizeof(stream), 32, 24, 2, 0, 0, 0, 1);
    QW_CHECK(st, n > 0, "build profile-2 stream");
    memset(&info, 0, sizeof(info));
    info.struct_size = (uint32_t)sizeof(info);
    rc = qwav1_parse(stream, (size_t)n, &info);
    QW_CHECK(st, rc == QWAV1_OK, "profile-2 parse rc=%d", rc);
    QW_CHECK(st, info.profile == 2 && info.subsampling_x == 1 &&
                     info.subsampling_y == 0,
             "profile-2 info profile=%d ss=%d/%d", info.profile,
             info.subsampling_x, info.subsampling_y);
    memset(&out, 0, sizeof(out));
    rc = qwav1_decode(stream, (size_t)n, &out);
    QW_CHECK(st, rc == QWAV1_ERR_UNSUPPORTED_PROFILE,
             "profile-2 decode rc=%d (expected UNSUPPORTED_PROFILE)", rc);

    /* Non-reduced headers with show_existing_frame / inter frame type are
     * rejected as unsupported features. */
    n = build_nonreduced_stream(stream, sizeof(stream), 0x80);
    QW_CHECK(st, n > 0, "build non-reduced show_existing stream");
    rc = qwav1_parse(stream, (size_t)n, &info);
    QW_CHECK(st, rc == QWAV1_ERR_UNSUPPORTED_FEATURE,
             "show_existing parse rc=%d", rc);
    QW_CHECK(st, expect_error(stream, (size_t)n, "show_existing"),
             "show_existing accepted");
    n = build_nonreduced_stream(stream, sizeof(stream), 0x20);
    QW_CHECK(st, n > 0, "build inter frame stream");
    rc = qwav1_parse(stream, (size_t)n, &info);
    QW_CHECK(st, rc == QWAV1_ERR_UNSUPPORTED_FEATURE, "inter parse rc=%d", rc);
    QW_CHECK(st, expect_error(stream, (size_t)n, "inter frame"),
             "inter frame accepted");
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : "data/known";
    QwTestState st;
    memset(&st, 0, sizeof(st));
    test_known_corruption(&st, dir);
    test_bit_depth(&st);
    test_unsupported_features(&st);
    printf("negative: %d checks, %d failures\n", st.checks, st.failures);
    return st.failures == 0 ? 0 : 1;
}
