# Opt-in P0 output evaluators: integration contract

Baseline: v0.7.0 (`46bd9c9e9297b845ad857ef68e62c4f01f596126`). The
v0.8.0 two-module scope keeps existing module judgements and schema-1
requirements for existing cases.

**使用范围：** 这里列出三种模式的接入约定，并非功能清单。v0.8.0 双模块范围接入
[`false_color_chart`](false_color_chart.md) 和实验性
[`luma_nr_multiframe`](luma_nr_multiframe.md)。`chroma_nr_multiframe` 未链接，
仅供准备输入；请求运行会以退出码 `3` 拒绝，不写报告。可按[中文示例](p0-examples.md)
替换已有 NV12，无须调用被测程序。

## Selection and ownership

Use the existing `isp_eval run --manifest <file> --out <dir>` with one of
the following exact `[case] module` tokens. No automatic selection by frame
count, ROI name or available library; the legacy `false_color`, `luma_nr`
and `chroma_nr` keep their own behaviour. Use the existing `report`
subcommand for offline HTML.

| Token / enum suffix (`ISP_EVAL_MODULE_…`) | Owned C11 source, CMake target and entry point | Owned tests and docs |
| --- | --- | --- |
| `false_color_chart` / `FALSE_COLOR_CHART` (26) | `src/false_color_chart/`, `isp_eval_false_color_chart`, `isp_eval_eval_false_color_chart` | `tests/false_color_chart/` (`isp_eval_test_false_color_chart`, CTest `false_color_chart.analysis`), `docs/false_color_chart.md` |
| `luma_nr_multiframe` / `LUMA_NR_MULTIFRAME` (27) | `src/luma_nr_multiframe/`, `isp_eval_luma_nr_multiframe`, `isp_eval_eval_luma_nr_multiframe` | `tests/luma_nr_multiframe/` (`isp_eval_test_luma_nr_multiframe`, CTest `luma_nr_multiframe.analysis`), `docs/luma_nr_multiframe.md` |
| `chroma_nr_multiframe` / `CHROMA_NR_MULTIFRAME` (28; not linked here) | Reserved: `src/chroma_nr_multiframe/`, `isp_eval_chroma_nr_multiframe`, `isp_eval_eval_chroma_nr_multiframe` | Reserved module-owned test and documentation paths |

Add `CMakeLists.txt` in the owned directories; top-level discovery is
automatic. Link each library publicly to `isp_eval_core`; gate its tests
on the target's existence, and use the existing warning helper. All
entries have the existing `(const isp_eval_eval_input *, isp_eval_module_result
*, isp_eval_error *) -> isp_eval_status` signature and are declared, not
stubbed, in `isp_eval/p0.h`. An absent library means input/unsupported-build
exit 3 and no report; it is not an unverified measurement.

**重编旧对象：** 现有公共 `isp_eval_manifest` 增加了 `static_scene_confirmed`。
schema 1 清单仍兼容，但这不是 C 二进制 ABI 兼容承诺；用旧公共头编译的
调用方、库及对象文件都须用同一候选的头文件重新编译后再一起链接，不可混用。

## Input and common checks

A is OFF/baseline, B is ON/candidate. Require the existing `switch_confirmed`,
same upstream inputs, same exposure/ISP settings except the tested switch,
and aligned geometry and chronology. The operator documents provenance with
the existing source/config fields. Scores compare exactly the same 0-based
index across A/B over `[start_frame, start_frame + frame_count)`; warmups
precede that range and are never scored or substituted. No offsets, frame
dropping, searching/re-pairing, resizing or registration correction.

- Chart: exactly one scoring pair. The operator's ROI names explicitly attest
  the physical neutral and real-color chart structures, not a classification
  of an arbitrary photograph. Same-suffix fine and wide color regions are
  the same physical color under the same conditions and have sufficient
  resolved support on the NV12 grid for their respective measurements.
- **标板量测与反证。** 公共合法矩形不等于可测。标板定量需要两边各至少
  8 个原生 UV 点；合法小平窗不作背景量测，但明显偏色或重复亮度边缘仍可
  否定中性平坦声明。宽带看完整的受支持材料，不从一块均匀小区域推断整窗；
  图卡级几何疑点限制归因，不等于证明物理错位，也不抹去其他可比区域的独立代价。
  实测区分见[用户示例](p0-examples.md)。
- NR: 4–64 scoring pairs. Set the optional schema-1 `[case]` key
  `static_scene_confirmed = yes` after confirming a locked scene, illumination,
  exposure/white balance, framing and matching source frame lineage. Missing
  or `no` leaves the comparison unverified; this key is only accepted for the
  two NR multiframe tokens. It is an operator declaration, not sensor
  evidence or a substitute for the module's content checks.
- **反向证据。** 已知标板 A 的低值可测、B 的中性细线产生可归因的伪彩且上升
  超出差值预算时，目标可恶化，不要求 A 已污染。双侧低值或不可归因的变化不能
  建立反向证据。亮度也可报告合格窗口的波动恶化；原始观察量不直接决定方向。
- **亮度评分条件。** 16–64 对走常规资格；7–15 对还须有两组分隔开的时间证据
  （各至少三对，中间留一对）、每个平坦区有至少八个分离样本块并有重复支持。
  4–6 对不给目标方向；仍可能保留观察量和独立代价。两条路径都需可测保护区和
  足够的配准证据，且可被局部时序反证否决；预热不计分，块数不证明独立采样。
  省略 `static_scene_confirmed` 与填 `no` 均为未获肯定确认，
  原因 `static_scene_not_confirmed:missing_affirmative_declaration`，不表示
  证实运动。波动降低不能证明噪声来源、固定图案噪声（FPN）是否存在或处理历史；
  单帧裁图不能替代窗口统计。
- Shared: native 8-bit NV12 only, identical source dimensions, total frames,
  declared range and matrix; strides may differ. Ignore padding. Measure
  original Y and native interleaved UV code values (neutral U/V=128), no
  upsampling or implicit normalization; any RGB visualization uses the
  existing frame conversion. Code-value scores are not comparable across
  ranges, matrices, pipelines or captures without new calibration.
- Limits: 16 warmup pairs, `start_frame + frame_count <= 128` including
  skipped prefix, max 4096 per dimension, 32 MiB storage per input frame
  including stride. At most 16 ROIs and at most 262144 total luma pixels
  summed across ROIs. Stream; do not cache full sequences. Module-owned
  scratch (including any previous samples, excluding the two borrowed source
  frames) may not exceed 32 MiB; use checked allocation arithmetic.
- The caller owns the manifest, distinct source handles and result.
  `isp_eval_p0_open` uses the existing pair reader, validates the scope/ROI
  layout and source metadata, and returns borrowed ROI pointers in manifest
  order. `isp_eval_p0_next` verifies each returned view against that metadata
  and frame-byte budget. Views cannot be retained after next/reset. Do not
  open/close sources, mutate inputs, or score warmups. No `ref.*` is consumed
  by an evaluator. The existing CLI still handles declared references.

Use `[roi.<name>]` with the usual geometry and explicit `role`. Each family
can appear as the bare name (group 0) or with suffix `_1` through `_99`
(no leading zero); groups need not be consecutive. All names must be from
the selected row. ROIs must be distinct, pairwise non-overlapping, even
in x/y/width/height, at least 4×4 luma and inside the frame. This supports
whole native UV cells. Individual algorithms may require additional support.

| Module | Required `primary` | Required `guard` | Optional `guard` |
| --- | --- | --- | --- |
| `false_color_chart` | `neutral_fine` | `color_fine`, `color_wide` (one of each for every color group) | `neutral_flat` (separate no-color flat control) |
| `luma_nr_multiframe` | `y_flat` | `y_weak_texture` | `y_strong_texture` |
| `chroma_nr_multiframe` | `uv_flat` | `uv_stable_color`, `uv_color_detail` | — |

## Validity and results

| 检查环节 | 程序能检查 | 需操作者线下核对 |
| --- | --- | --- |
| 清单与文件源 | 字段、枚举、尺寸、跨度、文件长度和资源上限 | 文件是否为无头 NV12、UV 顺序、真实步长、量程、矩阵、采样相位 |
| 配对与区域 | 同索引读取、两臂规格、计分范围、预热、开关声明、必需区域的名称、角色、几何和分组；多帧另查静态声明 | 源帧对应、配置差异、曝光与历史记录、实际配准、材料颜色与纹理、静态条件 |
| 模块测量 | 只对已链接的模块检查输出内容；证据不足时可拒绝判定，保留独立可测的损害 | 输出是否代表实际场景、处理过程及采集条件；不能由 `clean` 推出画质无损 |

The shared core checks declarations, range/count, named roles, geometry,
budgets, and structural pairing, not whether pixels establish the declaration.
Module logic owns all content/evidence checks and thresholds. Chart checks
baseline false-color and supporting luma edges on neutral fine structure,
true-color fine detail and same-color wide support, plus neutral-flat
behaviour when provided. Both NR evaluators need evidence of a genuinely
flat target, nondegenerate baseline noise, and measurable guards; both must
screen within/across arms for repeated/frozen evidence, motion, exposure or
color drift and spatial or temporal misalignment. Use native Y and UV as
appropriate to distinguish structural change from noise, including
UV-vs-Y misregistration where there is usable structure. Suspect A/B
association or capture validity (including probable freeze) is inconclusive,
not a noise benefit; lack of identifying evidence cannot certify alignment
or independence. If a measured defect is attributable to an otherwise
comparable candidate, report it as a cost; if attribution is unclear, mark
comparability unverified and retain independent measured costs. Never infer
the capture history from equality, correlation or a declared static scene.

Use `isp_eval_module_result_init` / `isp_eval_module_result_finalize` with the
enhanced module ID. Missing/degenerate evidence, mismatch or scoring stream
failure becomes `ISP_EVAL_OK` plus `UNVERIFIED` and a concrete reason; keep
independent measurements where valid and set every unavailable metric invalid
with its own reason. Whole-input resource excess detected by the CLI before
file allocation is an input error (exit 3), as are malformed manifests and
file-open failures; API misuse, allocation and unexpected internal faults
are non-OK. A required guard that cannot be measured never implies `CLEAN`
or an improvement. Keep independently measured `COST` even if the target is
unverified; such a combination cannot produce an improvement. Distinguish
clearly between safety gates and measured regressions in the notes.

Stable minimum rows (the owning module documents formulas and thresholds):

| Module | Target, `lower_is_better` | Guard/diagnostic (direction) |
| --- | --- | --- |
| Chart | `neutral_false_chroma` (`C code`) | `neutral_y_detail` (`Y code`, higher), `color_fine_detail` (`C code`, higher), `color_wide_chroma` (`C code`, none); `neutral_flat_chroma` (`C code`, none; optional evidence) |
| Luma NR | `luma_temporal_noise` (`Y code`) | `weak_y_detail` (`Y code`, higher), `strong_y_detail` (`Y code`, higher; optional evidence) |
| Chroma NR | `chroma_temporal_noise` (`C code`) | `stable_chroma` (`C code`, none; check strength **and** vector/hue), `color_uv_detail` (`C code`, higher) |

Keep the same A/B support and units for a metric. Evaluate individual ROIs
before aggregating; any substantial local loss contributes a cost or veto,
regardless of an average. Identify the limiting/failing ROI in notes or
extra metrics. Optional absence is explicit (e.g. an invalid optional row),
not an observed zero. Reserve `target` for required score rows. Extra rows
and diagnostics fit the existing **16 metrics / 16 crops** text, CSV and
HTML limits. Use unique ASCII metric IDs (≤63 bytes), label ≤95, unit ≤31,
reason/note ≤255, and avoid the summary field delimiter ` | ` in labels/units.
Both valid values and their `b-a` must be finite. Set side-effect direction
to `none` for two-sided diagnostics rather than making larger always better.

The existing `summary.txt` / `metrics.csv` / `crops/` / offline HTML formats
remain unchanged. New module tokens identify the mode; `data_note` records
the requested scoring scope, the NR declaration, and that crops show a
single diagnostic pair, not temporal evidence. `synthetic_selfcheck` is not
real-device or real-ISP validation. No independent-reference uMSE,
device control, RAW inference, learned models, or new runtime dependencies.
