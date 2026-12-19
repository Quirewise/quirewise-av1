#ifndef QUIREWISE_AV1_ENC_INTERNAL_H
#define QUIREWISE_AV1_ENC_INTERNAL_H

/* Shared internal state and cross-unit contracts for the AV1 encoder.
 *
 * The encoder is split by responsibility:
 *   av1_enc.c            entry orchestration (allocation, tile loop, OBU assembly)
 *   av1_enc_obu.c        byte buffer, bit writer, sequence/frame headers, OBU framing
 *   av1_enc_range.c      arithmetic range encoder (inverse of qwav1_range_*)
 *   av1_enc_transform.c  forward WHT/DCT and the matching DCT basis
 *   av1_enc_coeff.c      coefficient contexts and transform-block coefficient syntax
 *   av1_enc_frame.c      partition tree, block syntax, DC prediction and reconstruction
 *
 * Not public API.  Every symbol declared here is internal to the library and
 * is hidden in shared-library builds. */

#include <stddef.h>
#include <stdint.h>

#include "av1_decoder.h"
#include "av1_internal.h"
#include "av1_tables.h"
#include "quirewise/av1/av1.h"

#define QWAV1_ENC_FRAC 55
#define QWAV1_ENC_MAX_TX_PER_BLOCK 16
#define QWAV1_EC_MIN_PROB 4u

/* ------------------------------------------------------------------ */
/* Byte buffer (av1_enc_obu.c)                                         */
/* ------------------------------------------------------------------ */

typedef struct QwAv1Buf {
    uint8_t *data;
    size_t size;
    size_t cap;
    int error;
} QwAv1Buf;

void enc_buf_init(QwAv1Buf *buf);
void enc_buf_free(QwAv1Buf *buf);
void enc_buf_put(QwAv1Buf *buf, uint8_t byte);
void enc_buf_append(QwAv1Buf *buf, const void *data, size_t size);

/* ------------------------------------------------------------------ */
/* Arithmetic range encoder (av1_enc_range.c)                          */
/* ------------------------------------------------------------------ */

typedef struct QwAv1RangeEncoder {
    QwAv1Buf *buf;
    uint64_t P;     /* upper bound of the current base-256 fraction, *2^55 */
    uint64_t U;     /* one code unit, *2^55 */
    uint32_t rng;   /* current range, 0x8000..0xffff */
    int error;
} QwAv1RangeEncoder;

void renc_init(QwAv1RangeEncoder *e, QwAv1Buf *buf);
void renc_symbol(QwAv1RangeEncoder *e, const uint16_t *cdf, int nsyms,
                 int symbol);
void renc_bit(QwAv1RangeEncoder *e, int value);
void renc_golomb(QwAv1RangeEncoder *e, uint32_t value);
int renc_finish(QwAv1RangeEncoder *e, uint8_t **out, size_t *out_size);

/* ------------------------------------------------------------------ */
/* Encoder state                                                       */
/* ------------------------------------------------------------------ */

typedef struct QwAv1EncBlockInfo {
    uint8_t coded;
    uint8_t skip;
    uint8_t mode;
    uint8_t uv_mode;
    uint8_t bsize;
} QwAv1EncBlockInfo;

typedef struct QwAv1DctBasis {
    int w;
    int h;
    int n;
    int32_t *basis;  /* [n][n]: raw residual for scaled unit coefficient */
    int64_t *norm;   /* [n]: squared norm of the scaled basis */
    int32_t *scale;  /* [n]: coefficient scale used */
} QwAv1DctBasis;

typedef struct QwAv1Encoder {
    const QwAv1Image *src;
    QwAv1EncodeOptions opts;
    int width;
    int height;
    int ssx;
    int ssy;
    int identity;
    int lossless;
    int qindex;
    int num_planes;
    int mi_cols;
    int mi_rows;
    int mi_cols_pad;
    int mi_rows_pad;
    int mi_stride;
    int sb_cols;
    int sb_rows;
    QwAv1SequenceHeader seq;
    QwAv1FrameHeader frame;
    QwAv1CdfContext cdf;
    QwAv1RangeEncoder renc;
    QwAv1Buf tile;
    /* reconstruction / prediction state */
    QwAv1DecoderState st;
    /* block grid and contexts */
    QwAv1EncBlockInfo *mi;
    uint8_t *above_partition;
    uint8_t left_partition[QWAV1_MAX_MIB_SIZE];
    uint8_t *above_entropy[3];
    uint8_t *left_entropy[3];
    QwAv1DctBasis dct[2]; /* 0 = 4x4, 1 = 8x8 */
    int dct_ready;
    int error;
} QwAv1Encoder;

/* ------------------------------------------------------------------ */
/* Forward transforms (av1_enc_transform.c)                            */
/* ------------------------------------------------------------------ */

void enc_fwht4x4(const int32_t r[16], int32_t c[16]);
void enc_dct_basis_free(QwAv1Encoder *e);
int enc_prepare_dct_basis(QwAv1Encoder *e);
void enc_forward_dct(const QwAv1DctBasis *b, const int32_t *residual,
                     int32_t dc_q, int32_t ac_q, int32_t *out_q);

/* ------------------------------------------------------------------ */
/* Coefficient coding (av1_enc_coeff.c)                                */
/* ------------------------------------------------------------------ */

/* Encodes one transform block's coefficients.  Returns the cul_level that
 * the decoder will derive (for entropy-context updates). */
int enc_coeffs_txb(QwAv1Encoder *e, int plane, int tx_size, int plane_bsize,
                   int abs_col, int abs_row, const int32_t *q_signed);

/* ------------------------------------------------------------------ */
/* Frame / partition coding (av1_enc_frame.c)                          */
/* ------------------------------------------------------------------ */

int enc_partition(QwAv1Encoder *e, int row, int col, int bsize);

/* ------------------------------------------------------------------ */
/* OBU and header writing (av1_enc_obu.c)                              */
/* ------------------------------------------------------------------ */

void enc_write_sequence_header(QwAv1Encoder *e, QwAv1Buf *out);
void enc_write_frame_header(QwAv1Encoder *e, QwAv1Buf *out);
int enc_write_obu(QwAv1Buf *out, int type, const uint8_t *payload,
                  size_t payload_size);

#endif /* QUIREWISE_AV1_ENC_INTERNAL_H */
