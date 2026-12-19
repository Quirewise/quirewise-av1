/* Quirewise AV1 still-image encoder: entry orchestration.
 *
 * Supported coding tools (baseline path; see README):
 *   - 8-bit intra-only key frame, still_picture / reduced header
 *   - single tile, 64x64 superblocks
 *   - profile 0 (4:2:0) or profile 1 (4:4:4); YCbCr or GBR identity
 *   - DC_PRED for every block; partition tree down to 8x8 (4x4 at edges)
 *   - lossless (qindex 0): 4x4 reversible WHT; lossy: DCT_DCT 4x4/8x8
 *   - no palette/CFL/filter-intra/intrabc/CDEF/loop filter/restoration
 *   - arithmetic range coding with CDF updates disabled
 *   - one OBU_SEQUENCE_HEADER followed by one OBU_FRAME
 *
 * Implementation units (all under src/):
 *   av1_enc_obu.c        byte buffer, bit writer, headers, OBU framing
 *   av1_enc_range.c      arithmetic range encoder
 *   av1_enc_transform.c  forward WHT/DCT and DCT basis
 *   av1_enc_coeff.c      coefficient syntax and contexts
 *   av1_enc_frame.c      partition/block coding and reconstruction
 *   av1_enc.c            allocation, tile loop, OBU assembly (this file)
 *
 * Every symbol written is the exact inverse of the decoder syntax in
 * av1_header.c / av1_tile.c / av1_residual.c, so the two stay in lockstep.
 */

#include "av1_enc.h"
#include "av1_enc_internal.h"

#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* Top-level encoder                                                   */
/* ------------------------------------------------------------------ */

static void encoder_free(QwAv1Encoder *e)
{
    enc_dct_basis_free(e);
    free(e->mi);
    free(e->above_partition);
    for (int plane = 0; plane < 3; ++plane) {
        free(e->above_entropy[plane]);
        free(e->left_entropy[plane]);
        free(e->st.image.planes[plane].data);
    }
    enc_buf_free(&e->tile);
}

static int encoder_alloc(QwAv1Encoder *e)
{
    size_t mi_count;
    e->mi_cols_pad = ((e->mi_cols + 15) / 16) * 16;
    e->mi_rows_pad = ((e->mi_rows + 15) / 16) * 16;
    e->mi_stride = e->mi_cols_pad;
    mi_count = (size_t)e->mi_rows_pad * (size_t)e->mi_stride;
    e->mi = (QwAv1EncBlockInfo *)calloc(mi_count ? mi_count : 1u,
                                        sizeof(QwAv1EncBlockInfo));
    e->above_partition = (uint8_t *)calloc((size_t)e->mi_cols_pad, 1u);
    if (!e->mi || !e->above_partition) return 0;
    for (int plane = 0; plane < e->num_planes; ++plane) {
        int ssx = plane ? e->ssx : 0;
        int ssy = plane ? e->ssy : 0;
        int pw = (e->width + (1 << ssx) - 1) >> ssx;
        int ph = (e->height + (1 << ssy) - 1) >> ssy;
        int padded_w = (pw + 63) & ~63;
        int padded_h = (ph + 63) & ~63;
        size_t cols = (size_t)((e->mi_cols_pad + (1 << ssx) - 1) >> ssx);
        size_t rows = (size_t)((e->mi_rows_pad + (1 << ssy) - 1) >> ssy);
        e->above_entropy[plane] = (uint8_t *)calloc(cols ? cols : 1u, 1u);
        e->left_entropy[plane] = (uint8_t *)calloc(rows ? rows : 1u, 1u);
        e->st.image.planes[plane].width = pw;
        e->st.image.planes[plane].height = ph;
        e->st.image.planes[plane].stride = padded_w + QWAV1_PLANE_PAD;
        e->st.image.planes[plane].data = (uint16_t *)calloc(
            (size_t)(padded_w + QWAV1_PLANE_PAD) *
                (size_t)(padded_h + QWAV1_PLANE_PAD),
            sizeof(uint16_t));
        if (!e->above_entropy[plane] || !e->left_entropy[plane] ||
            !e->st.image.planes[plane].data)
            return 0;
    }
    return 1;
}

int qwav1_encode_image(const QwAv1Image *src, const QwAv1EncodeOptions *opts,
                       uint8_t **out_data, size_t *out_size)
{
    QwAv1Encoder e;
    QwAv1Buf seq_obu;
    QwAv1Buf frame_payload;
    QwAv1Buf frame_obu;
    QwAv1Buf header;
    uint8_t *tile = NULL;
    size_t tile_size = 0;
    int sb_cols;
    int sb_rows;
    int rc = QWAV1_ERR_INTERNAL;

    if (!src || !opts || !out_data || !out_size) return QWAV1_ERR_INVALID_ARGUMENT;
    *out_data = NULL;
    *out_size = 0;
    memset(&e, 0, sizeof(e));
    memset(&e.st, 0, sizeof(e.st));
    enc_buf_init(&e.tile);
    enc_buf_init(&seq_obu);
    enc_buf_init(&frame_payload);
    enc_buf_init(&frame_obu);
    enc_buf_init(&header);

    e.src = src;
    e.opts = *opts;
    e.width = src->width;
    e.height = src->height;
    e.ssx = src->subsampling_x;
    e.ssy = src->subsampling_y;
    e.identity = src->matrix_coefficients == 0;
    e.qindex = opts->qindex;
    e.lossless = e.qindex == 0;
    e.num_planes = 3;

    /* Single-tile limits. */
    {
        int mi_cols = 2 * ((e.width + 7) >> 3);
        int mi_rows = 2 * ((e.height + 7) >> 3);
        sb_cols = (mi_cols + 15) / 16;
        sb_rows = (mi_rows + 15) / 16;
        if (sb_cols > 64 || sb_rows > 64 || sb_cols * sb_rows > 2304) {
            rc = QWAV1_ERR_LIMIT_EXCEEDED;
            goto done;
        }
        e.mi_cols = mi_cols;
        e.mi_rows = mi_rows;
        e.sb_cols = sb_cols;
        e.sb_rows = sb_rows;
    }

    /* Sequence header description. */
    memset(&e.seq, 0, sizeof(e.seq));
    e.seq.profile = e.identity ? 1 : (e.ssx ? 0 : 1);
    e.seq.still_picture = 1;
    e.seq.reduced_still_picture_header = 1;
    e.seq.bit_depth = 8;
    e.seq.color_range = e.identity ? 1 : (src->full_range ? 1 : 0);
    e.seq.matrix_coefficients = src->matrix_coefficients;
    e.seq.color_primaries = src->color_primaries ? src->color_primaries : 1;
    e.seq.transfer_characteristics =
        src->transfer_characteristics ? src->transfer_characteristics : 13;
    e.seq.subsampling_x = e.ssx;
    e.seq.subsampling_y = e.ssy;
    e.seq.use_128x128_superblock = 0;
    e.seq.sb_size = 64;
    e.seq.mib_size = 16;
    e.seq.mib_size_log2 = 4;
    e.seq.enable_intra_edge_filter = 0;
    e.seq.enable_filter_intra = 0;
    e.seq.enable_superres = 0;
    e.seq.enable_cdef = 0;
    e.seq.enable_restoration = 0;
    e.seq.max_frame_width = e.width;
    e.seq.max_frame_height = e.height;

    memset(&e.frame, 0, sizeof(e.frame));
    e.frame.seq = &e.seq;
    e.frame.frame_type = 0;
    e.frame.show_frame = 1;
    e.frame.error_resilient_mode = 1;
    e.frame.disable_cdf_update = 1;
    e.frame.refresh_frame_flags = 0xff;
    e.frame.upscaled_width = e.width;
    e.frame.upscaled_height = e.height;
    e.frame.frame_width = e.width;
    e.frame.frame_height = e.height;
    e.frame.render_width = e.width;
    e.frame.render_height = e.height;
    e.frame.mi_cols = e.mi_cols;
    e.frame.mi_rows = e.mi_rows;
    e.frame.tiles.cols = 1;
    e.frame.tiles.rows = 1;
    e.frame.tiles.sb_cols = sb_cols;
    e.frame.tiles.sb_rows = sb_rows;
    e.frame.tiles.min_log2 = 0;
    e.frame.tiles.min_log2_rows = 0;
    e.frame.tiles.log2_cols = 0;
    e.frame.tiles.log2_rows = 0;
    e.frame.tile_count = 1;
    e.frame.quant.base_q_idx = e.qindex;
    e.frame.quant.separate_uv_delta_q = 0;
    e.frame.segmentation.enabled = 0;
    e.frame.coded_lossless = e.lossless;
    e.frame.all_lossless = e.lossless;
    e.frame.tx_mode = e.lossless ? TX_MODE_ONLY_4X4 : TX_MODE_LARGEST;
    e.frame.reduced_tx_set_used = 0;
    e.frame.allow_intrabc = 0;
    e.frame.allow_screen_content_tools = 0;

    e.st.seq = &e.seq;
    e.st.frame = &e.frame;
    e.st.bit_depth = 8;
    e.st.base_qindex = e.qindex;
    e.st.current_qindex = e.qindex;
    e.st.q_ctx = e.qindex <= 20 ? 0 : (e.qindex <= 60 ? 1 : (e.qindex <= 120 ? 2 : 3));
    e.st.seg_lossless[0] = e.lossless;
    e.st.mi_cols = e.mi_cols;
    e.st.mi_rows = e.mi_rows;
    e.st.tile_mi_col_start = 0;
    e.st.tile_mi_row_start = 0;
    e.st.tile_mi_col_end = e.mi_cols;
    e.st.tile_mi_row_end = e.mi_rows;
    e.st.image.width = e.width;
    e.st.image.height = e.height;
    e.st.image.bit_depth = 8;
    e.st.image.num_planes = 3;
    e.st.image.subsampling_x = e.ssx;
    e.st.image.subsampling_y = e.ssy;
    e.st.image.full_range = e.seq.color_range;
    e.st.image.matrix_coefficients = e.seq.matrix_coefficients;

    qwav1_cdf_context_init(&e.cdf);
    if (!encoder_alloc(&e)) {
        rc = QWAV1_ERR_OUT_OF_MEMORY;
        goto done;
    }
    if (!e.lossless && !enc_prepare_dct_basis(&e)) {
        rc = QWAV1_ERR_OUT_OF_MEMORY;
        goto done;
    }

    /* ---- tile data ---- */
    renc_init(&e.renc, &e.tile);
    for (int sb_row = 0; sb_row < e.mi_rows; sb_row += 16) {
        memset(e.left_partition, 0, sizeof(e.left_partition));
        for (int plane = 0; plane < e.num_planes; ++plane) {
            int sy = plane ? e.ssy : 0;
            size_t rows = (size_t)((e.mi_rows_pad + (1 << sy) - 1) >> sy);
            if (e.left_entropy[plane])
                memset(e.left_entropy[plane], 0, rows ? rows : 1u);
        }
        for (int sb_col = 0; sb_col < e.mi_cols; sb_col += 16) {
            if (!enc_partition(&e, sb_row, sb_col, BLOCK_64X64) ||
                e.renc.error) {
                rc = QWAV1_ERR_INTERNAL;
                goto done;
            }
        }
    }
    if (!renc_finish(&e.renc, &tile, &tile_size)) {
        rc = QWAV1_ERR_OUT_OF_MEMORY;
        goto done;
    }

    /* ---- OBU stream ---- */
    enc_write_sequence_header(&e, &header);
    if (!enc_write_obu(&seq_obu, 1, header.data, header.size)) {
        rc = QWAV1_ERR_OUT_OF_MEMORY;
        goto done;
    }
    /* Frame header must start on a byte boundary; reuse header buffer. */
    header.size = 0;
    enc_write_frame_header(&e, &header);
    enc_buf_append(&frame_payload, header.data, header.size);
    enc_buf_append(&frame_payload, tile, tile_size);
    if (!enc_write_obu(&frame_obu, 6, frame_payload.data, frame_payload.size)) {
        rc = QWAV1_ERR_OUT_OF_MEMORY;
        goto done;
    }
    if (seq_obu.error || frame_obu.error) {
        rc = QWAV1_ERR_OUT_OF_MEMORY;
        goto done;
    }
    {
        size_t total = seq_obu.size + frame_obu.size;
        uint8_t *buffer = (uint8_t *)malloc(total ? total : 1u);
        if (!buffer) {
            rc = QWAV1_ERR_OUT_OF_MEMORY;
            goto done;
        }
        memcpy(buffer, seq_obu.data, seq_obu.size);
        memcpy(buffer + seq_obu.size, frame_obu.data, frame_obu.size);
        *out_data = buffer;
        *out_size = total;
    }
    rc = QWAV1_OK;

done:
    free(tile);
    enc_buf_free(&seq_obu);
    enc_buf_free(&frame_payload);
    enc_buf_free(&frame_obu);
    enc_buf_free(&header);
    encoder_free(&e);
    return rc;
}
