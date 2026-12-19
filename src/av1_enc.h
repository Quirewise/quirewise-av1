#ifndef QUIREWISE_AV1_ENC_H
#define QUIREWISE_AV1_ENC_H

/* Internal encoder entry point.  The public wrapper in av1_api.c validates
 * arguments and options before calling this function. */

#include <stddef.h>
#include <stdint.h>

#include "quirewise/av1/av1.h"

int qwav1_encode_image(const QwAv1Image *src, const QwAv1EncodeOptions *opts,
                       uint8_t **out_data, size_t *out_size);

#endif /* QUIREWISE_AV1_ENC_H */
