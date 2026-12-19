# Third-party notices and provenance

`quirewise-av1` is a first-party implementation written for Quirewise.  The
library links no third-party codec, imports no third-party binaries and has no
runtime dependency beyond the C standard library (and the C math library on
POSIX systems).  No external source files are compiled.

The AV1 bitstream format requires a large body of normative constant data
(default CDF tables, quantiser look-ups, scan orders, transform matrices and
intra-prediction tables).  Those constants are part of the AV1 specification
and were migrated from the Quirewise Image repository, where they had been
transcribed by `tools/gen_av1_tables.py` and its sibling generators from the
normative data in the AV1 specification and the libaom reference tree.
libaom is distributed under the BSD-2-Clause licence (AOM contributors); the
tables are data mandated by the specification, not libaom code.  The table
files are reproduced here with the following attribution:

```
Copyright (c) 2016, Alliance for Open Media. All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice,
   this list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
POSSIBILITY OF SUCH DAMAGE.
```

## Per-file origin of constant data

| Files in `src/` | Content | Origin |
|---|---|---|
| `av1_cdf_*_tables.c`, `av1_cdf_tables_private.h` | Normative initial CDF values | AV1 specification §8.2 / default CDF tables; transcribed via the Image `gen_av1_tables.py` |
| `av1_tables.c`, `av1_tables.h` | Quantiser look-ups, CDF context initialiser | AV1 specification §7.12.2 / §8.2 |
| `av1_common_tables.c`, `av1_common_tables.h` | Block/tx size mappings, prediction helpers | AV1 specification §5.11 / §7 |
| `av1_scan_tables.c`, `av1_scan_orders.c`, `av1_iscan_tables.c` | Scan orders | AV1 specification §7.13.2 |
| `av1_txfm_tables.c`, `av1_iwt_matrix_levels_*.c`, `av1_qm_tables.c`, `av1_iwt_matrix_levels_*.c` | Cos128 look-up, inverse transform matrices, quantiser matrices | AV1 specification §7.13 / §7.12.3 |
| `av1_pred_tables.c`, `av1_pred_tables.h` | Intra prediction helpers | AV1 specification §7.11.2 |
| `av1_txb_tables.c`, `av1_txb_tables.h` | Coefficient context derivation tables | AV1 specification §8.3 |

All other source files (`av1_*.c/h` implementing OBU framing, headers, range
coding, prediction, transforms, filtering, restoration, the encoder and the
public API) were written for Quirewise and migrated from the Image AV1
decoder; see `docs/MIGRATION.md` for the file/function mapping.

The test corpus in `tests/data/known/` consists of independent AV1 streams
extracted from the AVIF fixtures of the Quirewise Image repository, together
with the reference RGB24 pixels recorded there.  The AVIF fixtures were
produced with independent encoders (libaom, rav1e, SVT-AV1).  The extraction
tool is `tools/extract_avif_payload.py`; it uses only the Python standard
library.

The encoders and decoders used only for offline cross-checking during
development (ffmpeg 7.1.1, libaom, dav1d) are not part of this repository, are
not invoked by the build or by any test, and are not required to build, test
or use the library.
