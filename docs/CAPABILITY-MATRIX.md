# quirewise-av1 capability matrix (release 0.1.0)

Date: 2026-12-16.  Scope: standalone AV1 still-image frame codec (`quirewise-av1`).
Source-size note 2026-12-16: the encoder was split by responsibility
(`av1_enc*.c`; mapping in `docs/MIGRATION.md` §4.1) with no capability or
bitstream change; every tracked `.c/.h` file is <= 1500 lines and <= 96 KiB.
Status vocabulary:

- **已实现并实测** (implemented, tested): code exists and a checked-in test or
  recorded run exercised it; the test/run is named below.
- **已实现未实测** (implemented, not tested): code exists but no independent
  test/run covers it in this release.
- **仅探测** (probe/parse only): headers are recognised, payload is not decoded.
- **不支持** (unsupported): explicitly rejected with a documented status code
  (negative test where noted).
- **占位** (placeholder): constant failure / stub.  None in this release; the
  public encoder and decoder are real code paths and `*_encode_page`-style
  placeholders from the Image CE layer are **not** carried over.

Verification legend (all commands run from the repository root unless noted):

| ID | Command | Result (2026-12-16) |
|---|---|---|
| E1 | `ctest --test-dir build-av1 --output-on-failure` | 5/5 passed, exit 0 |
| E2 | `build-av1/tests/test_known_decode.exe tests/data/known` | 294 checks, 0 failures, exit 0 |
| E3 | `build-av1/tests/test_roundtrip.exe` | 121 checks, 0 failures, exit 0 |
| E4 | `build-av1/tests/test_encode_structure.exe` | passed, exit 0 |
| E5 | `build-av1/tests/test_negative.exe tests/data/known` | 48 checks, 0 failures, exit 0 |
| E6 | `build-av1/tests/test_api.exe` | passed, exit 0 |
| E7 | `powershell -File tools/verify-install.ps1` | all steps exit 0; static/shared prefixes, consumer, SHA256SUMS, tamper rejection |
| E8 | offline `ffmpeg 7.1.1` (libdav1d) cross-check, see release verification notes | lossless/lossy interop byte-exact; not a build/test dependency |
| E9 | `python tools/make_release.py --work release-work --dist dist`; `python tools/make_release.py --verify --dist dist` | six release classes built; manifest verify 0, 1-byte tamper rejected, source-archive rebuild + CTest 5/5, static/shared consumers run; exit 0 |

Known corpus (`tests/data/known/`): 12 streams extracted from the Image AVIF
fixtures; full hashes and metadata are in `tests/data/known/PROVENANCE.md`.
The corpus contains profile 0 (4 streams) and profile 1 (8 streams), 4:2:0 and
4:4:4, reduced (8) and non-reduced (4) headers, lossless (`q=0`, 1 stream),
CDEF enabled (10 streams), loop restoration enabled (4 streams), and
`allow_screen_content_tools`/`allow_intrabc` set in 4/2 SVT streams.

## 1. Decoder

| Item | 探测 | 解析 | 解码 | Status | Verification / notes |
|---|---|---|---|---|---|
| Raw AV1 low-overhead OBU stream | yes | yes | yes | 已实现并实测 | E1/E2; `qwav1_probe`, `qwav1_parse`, `qwav1_decode` |
| 8-bit, profile 0 (4:2:0), intra key frame, single tile | yes | yes | yes | 已实现并实测 | E2: `avif_420_matrix6_32x24`, `avif_rav1e420_64x48`, `avif_svt_64x64`, `avif_svt_128x96` |
| 8-bit, profile 1 (4:4:4), intra key frame, single tile | yes | yes | yes | 已实现并实测 | E2: `avif_aom444_64x48`, `avif_cdef_fi_32x24`, `avif_lossless_32x24`, `avif_lr_64x64`, `avif_plain_32x24`, `avif_ramp_256x256`, `avif_rav1e_128x96`, `avif_sgr_96x96` |
| Reduced still-picture header | yes | yes | yes | 已实现并实测 | E2: 8 fixtures (`reduced=1`) |
| Non-reduced key-frame header (no frame-id, no order hint) | yes | yes | yes | 已实现并实测 | E2: `avif_rav1e420_64x48`, `avif_rav1e_128x96`, `avif_svt_64x64`, `avif_svt_128x96` |
| YCbCr -> RGB24 (BT.601/BT.709, full/limited range) | n/a | n/a | yes | 已实现并实测 | E2: RGB24 equals Image reference bytes for all 12 fixtures |
| Identity matrix (GBR, 4:4:4) planes and RGB | yes | yes | yes | 已实现并实测 | E2: identity YUV planes equal reference RGB channels exactly for 6 identity fixtures |
| 4:4:4 limited-range YCbCr (matrix 2) | yes | yes | yes | 已实现并实测 | E2: `avif_aom444_64x48`, `avif_rav1e_128x96` |
| Dimensions not divisible by 8 (e.g. 30x22, 17x13, 5x3) | yes | yes | yes | 已实现并实测 (edge tools limited) | E3: our lossless/lossy streams at 30x22, 17x13, 5x3 decode identically to libdav1d (E8); frame buffers padded to 64 samples. Offline E8: an independent libaom 30x22 stream without CDEF/CFL decodes identically to libdav1d; the same stream with default CDEF/CFL enabled differs only at edge samples (79 bytes, max 19) because partial 8x8 CDEF blocks and edge CFL are applied differently. Known fixtures are all multiples of 8 and match exactly |
| CDEF filtering | yes | yes | yes | 已实现并实测 | E2: 10 fixtures with `enable_cdef=1` decode byte-exactly (incl. `avif_cdef_fi_32x24`) |
| Loop restoration (Wiener / SGR) | yes | yes | yes | 已实现并实测 | E2: 4 fixtures with `enable_restoration=1` (`avif_lr_64x64`, `avif_rav1e_128x96`, `avif_sgr_96x96` plus `avif_svt_*`) decode byte-exactly |
| Deblocking loop filter | yes | yes | yes | 已实现并实测 (indirect) | Lossy fixtures from libaom/rav1e/SVT use the default deblocking filter; whole-frame byte-exact match implies filter parity; not counted per tool |
| Intra prediction: DC, V, H, directional + angle delta, smooth, Paeth | yes | yes | yes | 已实现并实测 (whole-frame) | 12/12 fixture RGB byte-exact; modes not individually counted |
| CFL (chroma from luma) | yes | yes | yes | 已实现未实测 | Syntax/reconstruction path retained; no standalone fixture identified as using CFL |
| Palette prediction | yes | yes | yes | 已实现未实测 | Syntax/reconstruction path retained; not separately confirmed in fixtures |
| Filter-intra | yes | yes | yes | 已实现未实测 | Syntax/reconstruction path retained; `avif_cdef_fi` fixture name suggests use but not confirmed by block counters |
| Transform types: DCT, ADST, FLIPADST, identity, 2D tx 4x4..64x64 | yes | yes | yes | 已实现并实测 (whole-frame) | Whole-frame fixture parity; inverse transform tables/implementation migrated |
| Lossless 4x4 WHT | yes | yes | yes | 已实现并实测 | E2: `avif_lossless_32x24` RGB byte-exact; E3 lossless round-trips |
| Intra block copy (intrabc) | yes | yes | code retained | 已实现未实测 | `allow_intrabc` appears in both SVT fixtures and their RGB matches, but block-level intrabc usage is not separately confirmed; decode accepts the flag |
| Super-resolution | yes | yes | no | 不支持 | E5: crafted `use_superres=1` stream -> `QWAV1_ERR_UNSUPPORTED_FEATURE`; `qwav1_parse` reports `frame_width/height` after scaling |
| Multiple tiles | yes | yes | no | 不支持 | E5: crafted 2-tile stream -> `QWAV1_ERR_UNSUPPORTED_FEATURE`; parse reports `tile_cols/rows/count` |
| Monochrome | yes | yes | no | 不支持 | E5: crafted monochrome stream -> `QWAV1_ERR_UNSUPPORTED_FEATURE` |
| 10-bit / 12-bit | yes | yes | no | 不支持 | E5: high_bitdepth mutated to 1 -> parse reports `bit_depth=10`, decode returns `QWAV1_ERR_UNSUPPORTED_BIT_DEPTH` |
| Profile 2 / 4:2:2 / 4:2:2-10-bit | yes | yes | no | 不支持 | E5: crafted profile-2 4:2:2 stream -> `QWAV1_ERR_UNSUPPORTED_PROFILE` |
| Inter frames / show-existing frames | yes | no | no | 不支持 | E5: crafted non-reduced streams with `show_existing_frame=1` and inter `frame_type=1` -> `QWAV1_ERR_UNSUPPORTED_FEATURE` |
| Animation / multi-frame | n/a | n/a | n/a | N/A | Still-image frame codec; sequence/frame animation belongs to the container layer |
| Multi-page | n/a | n/a | n/a | N/A | Container layer (outside this library) |
| Corrupted/truncated OBU framing | yes | n/a | rejected | 已实现并实测 | E5: truncation at 1/2/3/5/9 bytes, mid-frame truncation, forbidden/reserved bits, invalid profile -> `TRUNCATED`/`MALFORMED` |
| Corrupted tile payload | n/a | n/a | may decode wrong | known limitation | Arithmetic coding has no checksum; framing/header corruption is detected, arbitrary in-tile corruption may decode silently (documented in README) |
| Resource limits | n/a | n/a | yes | 已实现并实测 | width/height <= 4096, pixels <= 4096*2304 -> `QWAV1_ERR_LIMIT_EXCEEDED`; single-tile limits enforced |

## 2. Encoder

| Item | 探测 | 解析 | 编码 | Status | Verification / notes |
|---|---|---|---|---|---|
| 8-bit intra key frame, single tile, 4:2:0 (profile 0) | n/a | n/a | yes | 已实现并实测 | E3/E4: metadata, OBU layout; E1 roundtrip; E8 ffmpeg/libdav1d decodes to identical YUV |
| 8-bit intra key frame, single tile, 4:4:4 (profile 1) | n/a | n/a | yes | 已实现并实测 | E4: 4:4:4 lossy metadata; E1 roundtrip; E8 ffmpeg cross-check |
| Lossless (`qindex=0`, 4x4 WHT) | n/a | n/a | yes | 已实现并实测 | E3: bit-exact RGB (6 sizes incl. 5x3, 17x13, 30x22, 256x256) and YUV 4:2:0/4:4:4 planes; E8 ffmpeg decodes byte-identical to the input |
| Lossy (`qindex` 1..255, DCT, DC_PRED) | n/a | n/a | yes | 已实现并实测 | E3: registered bounds (YUV PSNR >= 30 dB, max error <= 80; RGB 4:2:0 >= 20 dB; RGB 4:4:4 checker >= 25 dB); E8 ffmpeg matches our YUV byte-for-byte |
| YCbCr 4:4:4 identity (GBR) input | n/a | n/a | yes | 已实现并实测 | E3: lossless RGB path |
| Intra prediction modes other than DC | n/a | n/a | no | 不支持 | Not implemented in this release (subset documented) |
| Palette / CFL / filter-intra / intrabc / CDEF / loop filter / restoration in encoder | n/a | n/a | no | 不支持 | Disabled in the sequence/frame header; encoder emits no such tools |
| 10/12-bit encode | n/a | n/a | no | 不支持 | Input validation rejects non-8-bit images (`INVALID_ARGUMENT`) |
| 4:2:2 encode | n/a | n/a | no | 不支持 | E6: returns `QWAV1_ERR_UNSUPPORTED_FEATURE` |
| Profile 2 encode | n/a | n/a | no | 不支持 | Only profile 0/1 shapes are accepted |
| Frames larger than single-tile limits | n/a | n/a | no | 不支持 | E6: 63x37 SB frame -> `QWAV1_ERR_LIMIT_EXCEEDED`; width 4097/pixels > limit rejected |
| Lossy distortion guarantee beyond the registered bounds | n/a | n/a | n/a | 未验 | Only the test patterns in `test_roundtrip.c` are bound; no general rate/distortion claim |
| Animation / multi-frame / multi-page | n/a | n/a | n/a | N/A | Still-image frame codec |

## 3. Delivery / tooling

| Requirement | Status | Verification |
|---|---|---|
| Public C11 header, API, ownership, error and ABI contract | 已实现并实测 | `include/quirewise/av1/av1.h`; E6 |
| Static and shared library | 已实现并实测 | E1; E7 `prefix-static`, `prefix-shared` |
| CMake install package (`find_package`) | 已实现并实测 | E7: consumer configured with `-DCMAKE_PREFIX_PATH` and `find_package(QuirewiseAv1 0.1 CONFIG REQUIRED)` |
| Public-header-only minimal consumer (static and shared) | 已实现并实测 | E7 `tests/consumer`, linked only to installed targets; no Image/PDF/SDK/CLI |
| Direct-call examples | 已实现并实测 | `examples/encode_demo.c`, `examples/decode_demo.c` built by CMake; used for offline cross-checks |
| Tests incl. negative cases | 已实现并实测 | E1-E6 (5 ctest targets) |
| Release checksum file and tamper rejection | 已实现并实测 | E7: prefix `SHA256SUMS` generated and verified; tampered copy rejected; E9: release-set manifest and 1-byte archive tamper rejected |
| Local six-class release set (source, static, shared, headers, CMake package, SHA256SUMS; tar.gz + zip) | 已实现并实测 | E9: `tools/make_release.py`; deterministic archives, inner + outer manifests, source rebuild + CTest, extracted static/shared consumers |
| Text hygiene (UTF-8, no BOM, LF) and no internal/transient path literals | 已实现并实测 | `.gitattributes` (`eol=lf`); tracked-text scan: CRLF=0, BOM=0, non-UTF-8=0, forbidden literals=0; release archives scanned clean |
| CI workflow | 已配置未运行 | `.github/workflows/ci.yml` (Ubuntu GCC, Windows MSVC); local Windows/GCC run via `tools/verify-install.ps1` |
| Local Git repository, branch `main`, no remote | 已实现 | full commit SHA recorded in the release verification report |
| Independent known-input decoding | 已实现并实测 | E2 (12 independent streams) |
| Producer-side structure + roundtrip | 已实现并实测 | E3/E4 + E8 offline libdav1d cross-check |
| Platform matrix | partial | Windows x64 GCC 15.2 verified; Linux/MSVC configured in CI but not executed here |

## 4. 后续扩展清单（Follow-up extension list）

未支持/未实测的标准特性保留在此清单，按 AV1 规范章节与建议优先级排列；
本轮收尾不删除此清单。 状态与 §1–§3 一致：当前发布仅支持 8 位静态帧的
单 tile 子集。

| 优先级 | 特性 | AV1 规范章节（参考） | 当前状态 | 计划/验收要点 |
|---|---|---|---|---|
| P0 | 10/12 位解码（profile 0/1/2） | §5.5.2 bit depth、§7.12.2 去量化、§7.13.3 逆变换（高位深） | 不支持（`UNSUPPORTED_BIT_DEPTH`，负例已测） | 高比特深预测/变换/滤波与 10/12 位测试向量；保留位深负例 |
| P0 | 4:2:2 与 profile 2 解码 | §5.5.2 subsampling、§6.2 profile | 不支持（`UNSUPPORTED_PROFILE`，负例已测） | profile 2 采样、帧缓冲与色度预测；独立夹具 |
| P0 | 多 tile 解码 | §5.9.15 tile info、§5.11.1 tile group、§8 范围编码分区 | 仅解析；解码拒绝（`UNSUPPORTED_FEATURE`，负例已测） | tile 并行/独立区间、tile size、上下文重置；多 tile 夹具 |
| P0 | super-resolution 解码（上采样） | §5.9.5 frame size、§7.16 upscale | 仅解析；解码拒绝（负例已测） | upscale 过程、coded/upscaled 尺寸与输出元数据 |
| P1 | 帧间预测（inter / show_existing_frame） | §5.9.5–§5.9.7、§7.11 帧间预测 | 不支持（`UNSUPPORTED_FEATURE`，负例已测） | 参考帧、运动矢量、复合/OBMC；静态图像库可按需扩展 |
| P1 | monochrome 解码 | §5.5.2、§5.11.1 | 不支持（负例已测） | 单平面路径与 API 元数据；独立样本 |
| P1 | CFL、palette、filter-intra、intrabc 独立验证 | §7.11.5 CFL、§7.11.4 palette、§7.11.3 filter-intra、§7.11.6 intrabc | 已实现未实测 | 块级计数/专用夹具；确认现有 12 夹具实际覆盖 |
| P1 | CDEF / CFL 非 8 对齐边缘精确对齐 | §7.15 CDEF、§7.11.5 | 已知限制（无 CDEF/CFL 时 0 差异；启用时边缘 ≤19） | 与 libaom/dav1d 全对齐；补充非对齐 CDEF/CFL 夹具 |
| P1 | 编码：更多帧内模式（V/H/方向/角度/smooth/Paeth） | §7.11.2 帧内预测 | 不支持（编码器仅 DC） | 模式搜索、符号/上下文、率失真与往返验证 |
| P1 | 编码：更大分区与变换（16x16–64x64、矩形、1:4/4:1） | §5.11.4 分区、§7.13 变换 | 不支持（仅 4x4/8x8） | 分区树语法、tx 上下文、变换基与上下界 |
| P1 | 编码：去块/CDEF/loop restoration 信令与实现 | §7.14 去块、§7.15 CDEF、§7.16 环路恢复 | 不支持（编码端关闭） | 滤波实现、帧头信令、码流/画质/一致性测试 |
| P2 | 编码：CDF 自适应更新 | §8.2 符号解码/编码 | 不支持（`disable_cdf_update=1`） | 编码端 CDF 更新镜像、稳定性与流大小收益 |
| P2 | 编码：量化矩阵、delta_q、segmentation | §7.12.3、§5.9.12–§5.9.14 | 不支持 | 语法/上下文与往返；与去量化一致性 |
| P2 | 编码：64x64/128x128 superblock、多 tile、superres | §5.9.5、§5.9.15、§7.16 | 不支持（单 tile、64 SB） | 受当前单 tile/尺寸上限约束；与解码扩展同步 |
| P2 | 编码：film grain、元数据 OBU、时序/动画 | §5.9.30、§5.9.3、§5.9.6 | 不支持 / N/A | 静态帧 k=0 已交付；动画与容器编排属于容器层及后续扩展 |
| P2 | 高位深/4:2:2/4:4:4 之外的编码 profile | §6.2 | 不支持 | 随解码 profile 扩展 |

## 5. Known limitations and unverified items

1. 解码拒绝多 tile、super-resolution、10/12 位、4:2:2/profile 2、monochrome、
   inter 帧（均按上表给出明确错误码与负例）。
2. 编码仅 DC 预测 + 4x4/8x8 + 无环路滤波/CDEF/restoration，有损效率远低于
   生产编码器；失真上限仅对测试模式登记，不作通用率失真承诺。
3. CFL/palette/filter-intra/intrabc 解码路径保留但未逐工具计数实测；方向/
   平滑/Paeth 等模式为整帧级间接验证。
4. 非 8 对齐外部流启用 CDEF/CFL 时边缘样本与 libdav1d 有差异（观测 79 字节、
   最大 19）；自产流不启用 CDEF/CFL，与 libdav1d 逐字节一致；12 个已知夹具
   均为 8 的倍数并逐字节一致。
5. 算术编码无校验和：任意 tile 内比特翻转可能静默解出错误图像；需要完整性
   时由容器/认证层处理。
6. Linux/MSVC 的 CI 配置未在本机执行（未验）；未运行 ASan/LSan/Valgrind；
   性能/内存仅为单机粗测。
7. 真实 Clang-18 cleanliness 未运行（未验）；本机以 GCC `-Werror` 静态警告、
   旧 Audit（适配本地副本）扫描与本地死代码/导出符号检查替代，方法与限制见
   发布验证报告。
