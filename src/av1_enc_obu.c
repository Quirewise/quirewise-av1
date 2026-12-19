/* AV1 encoder OBU framing: byte buffer, bit writer, reduced still-picture
 * sequence/frame headers and the OBU size-prefix writer.  Internal. */

#include "av1_enc_internal.h"

#include <stdlib.h>
#include <string.h>

void enc_buf_init(QwAv1Buf *buf)
{
    memset(buf, 0, sizeof(*buf));
}

void enc_buf_free(QwAv1Buf *buf)
{
    free(buf->data);
    memset(buf, 0, sizeof(*buf));
}

static int enc_buf_reserve(QwAv1Buf *buf, size_t extra)
{
    size_t need;
    size_t cap;
    uint8_t *next;
    if (buf->error) return 0;
    if (extra > (size_t)-1 - buf->size) {
        buf->error = 1;
        return 0;
    }
    need = buf->size + extra;
    if (need <= buf->cap) return 1;
    cap = buf->cap ? buf->cap : 256u;
    while (cap < need) {
        if (cap > ((size_t)-1) / 2u) {
            buf->error = 1;
            return 0;
        }
        cap *= 2u;
    }
    next = (uint8_t *)realloc(buf->data, cap);
    if (!next) {
        buf->error = 1;
        return 0;
    }
    buf->data = next;
    buf->cap = cap;
    return 1;
}

void enc_buf_put(QwAv1Buf *buf, uint8_t byte)
{
    if (!enc_buf_reserve(buf, 1u)) return;
    buf->data[buf->size++] = byte;
}

void enc_buf_append(QwAv1Buf *buf, const void *data, size_t size)
{
    if (!enc_buf_reserve(buf, size)) return;
    if (size) memcpy(buf->data + buf->size, data, size);
    buf->size += size;
}

/* ------------------------------------------------------------------ */
/* Bit writer for OBU headers                                          */
/* ------------------------------------------------------------------ */

typedef struct QwAv1BitWriter {
    QwAv1Buf *buf;
    uint32_t acc;
    int bits;
} QwAv1BitWriter;

static void bw_init(QwAv1BitWriter *bw, QwAv1Buf *buf)
{
    bw->buf = buf;
    bw->acc = 0;
    bw->bits = 0;
}

static void bw_put(QwAv1BitWriter *bw, uint32_t value, int count)
{
    for (int i = count - 1; i >= 0; --i) {
        bw->acc = (bw->acc << 1) | ((value >> i) & 1u);
        ++bw->bits;
        if (bw->bits == 8) {
            enc_buf_put(bw->buf, (uint8_t)bw->acc);
            bw->acc = 0;
            bw->bits = 0;
        }
    }
}

static void bw_bool(QwAv1BitWriter *bw, int value)
{
    bw_put(bw, value ? 1u : 0u, 1);
}

static void bw_align_zero(QwAv1BitWriter *bw)
{
    while (bw->bits != 0) bw_put(bw, 0u, 1);
}

static void bw_trailing_bits(QwAv1BitWriter *bw)
{
    bw_put(bw, 1u, 1);
    bw_align_zero(bw);
}

/* ------------------------------------------------------------------ */
/* Sequence / frame header syntax                                      */
/* ------------------------------------------------------------------ */

static int enc_bits_needed(uint32_t value)
{
    int bits = 0;
    while (value) {
        value >>= 1;
        ++bits;
    }
    return bits ? bits : 1;
}

static int enc_tile_log2(int block_size, int target)
{
    int k = 0;
    while (k < 31 && (block_size << k) < target) ++k;
    return k;
}

void enc_write_sequence_header(QwAv1Encoder *e, QwAv1Buf *out)
{
    QwAv1BitWriter bw;
    int nbw = enc_bits_needed((uint32_t)(e->width - 1));
    int nbh = enc_bits_needed((uint32_t)(e->height - 1));
    int cp;
    int tc;
    int mc;
    int profile;

    bw_init(&bw, out);
    profile = e->identity ? 1 : (e->ssx ? 0 : 1);
    cp = e->identity ? 1 : (e->seq.color_primaries ? e->seq.color_primaries : 2);
    tc = e->identity ? 13
                     : (e->seq.transfer_characteristics
                            ? e->seq.transfer_characteristics
                            : 2);
    mc = e->identity ? 0 : e->seq.matrix_coefficients;

    bw_put(&bw, (uint32_t)profile, 3);
    bw_bool(&bw, 1); /* still_picture */
    bw_bool(&bw, 1); /* reduced_still_picture_header */
    bw_put(&bw, 0u, 5); /* seq_level_idx[0] = 2.0 (still picture) */
    bw_put(&bw, (uint32_t)(nbw - 1), 4);
    bw_put(&bw, (uint32_t)(nbh - 1), 4);
    bw_put(&bw, (uint32_t)(e->width - 1), nbw);
    bw_put(&bw, (uint32_t)(e->height - 1), nbh);
    bw_bool(&bw, 0); /* use_128x128_superblock */
    bw_bool(&bw, 0); /* enable_filter_intra */
    bw_bool(&bw, 0); /* enable_intra_edge_filter */
    bw_bool(&bw, 0); /* enable_superres */
    bw_bool(&bw, 0); /* enable_cdef */
    bw_bool(&bw, 0); /* enable_restoration */
    bw_bool(&bw, 0); /* high_bitdepth */
    if (profile != 1) bw_bool(&bw, 0); /* monochrome */
    /* color_config */
    bw_bool(&bw, 1); /* color_description_present_flag */
    bw_put(&bw, (uint32_t)cp, 8);
    bw_put(&bw, (uint32_t)tc, 8);
    bw_put(&bw, (uint32_t)mc, 8);
    if (e->identity) {
        /* CP=1, TC=13, MC=0 selects the 4:4:4 identity (GBR) branch; no
         * range/subsampling/chroma-sample-position, but separate_uv_delta_q
         * is still signalled (AV1 spec 5.5.2). */
        bw_bool(&bw, 0); /* separate_uv_delta_q */
    } else {
        bw_bool(&bw, e->opts.full_range ? 1 : 0); /* color_range */
        if (profile == 0) {
            /* subsampling fixed 4:2:0 */
        } else {
            /* profile 1: subsampling fixed 4:4:4 */
        }
        if (e->ssx && e->ssy) bw_put(&bw, 0u, 2); /* chroma_sample_position */
        bw_bool(&bw, 0); /* separate_uv_delta_q */
    }
    bw_bool(&bw, 0); /* film_grain_params_present */
    bw_trailing_bits(&bw);
}

void enc_write_frame_header(QwAv1Encoder *e, QwAv1Buf *out)
{
    QwAv1BitWriter bw;
    int sb_cols = e->sb_cols;
    int sb_rows = e->sb_rows;
    int max_width_sb = 4096 >> 6;
    int max_tile_area_sb = (4096 * 2304) >> 12;
    int min_log2_cols = enc_tile_log2(max_width_sb, sb_cols);
    int max_log2_cols =
        enc_tile_log2(1, sb_cols < QWAV1_MAX_TILE_COLS ? sb_cols : QWAV1_MAX_TILE_COLS);
    int max_log2_rows =
        enc_tile_log2(1, sb_rows < QWAV1_MAX_TILE_ROWS ? sb_rows : QWAV1_MAX_TILE_ROWS);
    int min_log2 = enc_tile_log2(max_tile_area_sb, sb_cols * sb_rows);
    int min_log2_rows;
    int log2_cols;
    int log2_rows;

    if (min_log2 < min_log2_cols) min_log2 = min_log2_cols;
    bw_init(&bw, out);
    bw_bool(&bw, 1); /* disable_cdf_update */
    bw_bool(&bw, 0); /* allow_screen_content_tools */
    /* render_width/height present? */
    bw_bool(&bw, 0);
    /* tile_info: uniform spacing, single tile */
    bw_bool(&bw, 1); /* uniform_spacing */
    log2_cols = min_log2_cols;
    while (log2_cols < max_log2_cols) {
        bw_bool(&bw, 0); /* stop increasing */
        break;
    }
    min_log2_rows = min_log2 - log2_cols;
    if (min_log2_rows < 0) min_log2_rows = 0;
    log2_rows = min_log2_rows;
    while (log2_rows < max_log2_rows) {
        bw_bool(&bw, 0);
        break;
    }
    /* quantisation */
    bw_put(&bw, (uint32_t)e->qindex, 8);
    bw_bool(&bw, 0); /* delta_q_y_dc */
    /* num_planes > 1 */
    bw_bool(&bw, 0); /* delta_q_u_dc */
    bw_bool(&bw, 0); /* delta_q_u_ac */
    bw_bool(&bw, 0); /* using_qmatrix */
    bw_bool(&bw, 0); /* segmentation.enabled */
    if (e->qindex > 0) bw_bool(&bw, 0); /* delta_q_present */
    if (!e->lossless) {
        bw_put(&bw, 0u, 6); /* loop_filter_level[0] */
        bw_put(&bw, 0u, 6); /* loop_filter_level[1] */
        bw_put(&bw, 0u, 3); /* loop_filter_sharpness */
        bw_bool(&bw, 0);    /* loop_filter_delta_enabled */
        bw_bool(&bw, 0);    /* tx_mode: 0 -> TX_MODE_LARGEST */
    }
    bw_bool(&bw, 0); /* reduced_tx_set_used */
    bw_align_zero(&bw);
}

int enc_write_obu(QwAv1Buf *out, int type, const uint8_t *payload,
                         size_t payload_size)
{
    uint8_t header;
    uint8_t leb[10];
    int leb_len = 0;
    size_t value = payload_size;
    header = (uint8_t)((type & 0x0f) << 3 | 0x02); /* has_size = 1 */
    enc_buf_put(out, header);
    do {
        uint8_t byte = (uint8_t)(value & 0x7fu);
        value >>= 7;
        if (value) byte |= 0x80u;
        leb[leb_len++] = byte;
    } while (value);
    enc_buf_append(out, leb, (size_t)leb_len);
    enc_buf_append(out, payload, payload_size);
    return !out->error;
}
