#ifndef QUIREWISE_AV1_COLOR_H
#define QUIREWISE_AV1_COLOR_H

/* Internal colour-conversion helpers shared by the public API and encoder.
 * All planes are 8-bit samples stored in uint16_t (values 0..255). */

#include <stddef.h>
#include <stdint.h>

#include "quirewise/av1/av1.h"

/* Converts an 8-bit decoded image to tightly packed RGB24 (caller-provided
 * buffer of at least width*height*3 bytes).  Implements the same rules as
 * qwav1_decode_rgb8(): identity (matrix 0, 4:4:4), BT.601/BT.709 (matrix
 * 1/9/10 treated as BT.709, everything else as BT.601), full and limited
 * range, and monochrome replication.  Returns QWAV1_OK or an error status. */
int qwav1_color_yuv_to_rgb8(const QwAv1Image *image, uint8_t *out_rgb);

/* Converts tightly packed RGB24 to a newly allocated 8-bit planar image with
 * the requested matrix (0 identity, 1 BT.709, otherwise BT.601), range and
 * chroma subsampling.  Identity requires full-range 4:4:4.  On success the
 * caller owns the image and frees it with qwav1_image_free(). */
int qwav1_color_rgb8_to_yuv8(const uint8_t *rgb, size_t rgb_size,
                             int32_t width, int32_t height, int32_t matrix,
                             int32_t full_range, int32_t subsampling,
                             QwAv1Image *out_image);

#endif /* QUIREWISE_AV1_COLOR_H */
