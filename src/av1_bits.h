#ifndef QUIREWISE_AV1_BITS_H
#define QUIREWISE_AV1_BITS_H

/* Bit and range readers shared by the first-party AV1, HEVC and JPEG XL
 * decoders.  The range decoder reproduces the AV1 boolean/range coder
 * (libaom's od_ec_dec) exactly, including the Q15 inverse-CDF symbol layout
 * defined by the AV1 specification (section 8.2). */

#include <stddef.h>
#include <stdint.h>

typedef struct QwBitReader {
    const uint8_t *data;
    size_t size;
    size_t bit_offset;
    int error;
} QwBitReader;

void qwav1_bits_init(QwBitReader *reader, const void *data, size_t size);
void qwav1_bits_init_at(QwBitReader *reader, const void *data, size_t size,
                          size_t bit_offset);
int qwav1_bits_available(const QwBitReader *reader);
uint32_t qwav1_bits_read(QwBitReader *reader, unsigned count);
uint64_t qwav1_bits_read64(QwBitReader *reader, unsigned count);
size_t qwav1_bits_position(const QwBitReader *reader);
uint32_t qwav1_bits_read_uvlc(QwBitReader *reader);
int qwav1_bits_read_leb128(QwBitReader *reader, uint64_t *out_value);
int qwav1_bits_read_signed(QwBitReader *reader, unsigned bits);

typedef struct QwRangeDecoder {
    const uint8_t *buf;
    const uint8_t *end;
    const uint8_t *bptr;
    uint32_t dif;
    uint16_t rng;
    int16_t cnt;
    int32_t tell_offs;
    int allow_update_cdf;
    int error;
} QwRangeDecoder;

void qwav1_range_init(QwRangeDecoder *decoder, const void *data, size_t size);
int qwav1_range_read_symbol(QwRangeDecoder *decoder, uint16_t *cdf, int nsyms);
int qwav1_range_read_bool(QwRangeDecoder *decoder, unsigned probability);
int qwav1_range_read_bit(QwRangeDecoder *decoder);
int qwav1_range_read_literal(QwRangeDecoder *decoder, unsigned bits);

#endif
