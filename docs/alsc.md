# ALSC 效果评估（W5 / `isp_eval_alsc`）— 输出效果，不是内部 RAW

本文件冻结 W5 的实现口径、指标定义、单位、经验阈值与判定规则。实现位于 `src/alsc/alsc.c`，
入口为 `isp_eval_eval_alsc`（`include/isp_eval/analysis.h`），测试位于 `tests/alsc/`。

**边界声明（重要）**：本模块只读取 A/B 两臂的 **ISP 输出帧**（NV12 或 PPM RGB8），评估平场/均匀场景下
ALSC 的输出效果。它不读取、不推断、不评价 ISP 内部 RAW、镜头阴影标定表（LSC table）、增益网格或
插值方式，也不声称能验证内部 RAW 域补偿是否正确。报告与文档中涉及“改善/偏差/色偏”的结论都仅指
**输出帧表现**。`provenance` 由清单/report 区分 `real_device` 与 `synthetic_selfcheck`，本模块不修改。

## 1. 输入约定与前置校验

- 模块：`manifest.module = alsc`（`isp_eval_eval_alsc`）。
- 输入格式：NV12 8-bit 或 PPM P6 RGB8（`ISP_EVAL_PIX_NV12` / `ISP_EVAL_PIX_RGB24`），A/B 必须同格式、
  同宽高、同 `range`/`matrix`、同帧数，由 core 的 `isp_eval_pair_reader_open` 统一校验；校验失败时本
  模块返回 `ISP_EVAL_OK` + `UNVERIFIED`，原因写入 `err.message`（如 `switch_not_confirmed`、
  `ab_mismatch:...`、`invalid_roi:...`、`missing_primary_roi`、`sequence_out_of_range:...`、
  `missing_source:arm_b`、`missing_manifest`），不丢弃原因、不当作通过。
- 必填 ROI：必须同时存在 **primary** 角色、名称精确为（区分大小写）
  `center`、`corner_tl`、`corner_tr`、`corner_bl`、`corner_br` 的 5 个 ROI；缺任一 → `UNVERIFIED`，
  原因 `missing_roi:<name>`；同名 ROI 存在但不是 `primary`（例如 `guard`）→ `UNVERIFIED`，原因
  `roi_role_invalid:<name>:expected_primary`。`guard` 或其他额外 ROI 由 core 做越界校验，但本模块不用于
  ALSC 计分。ROI 越界由 pair reader 以 `invalid_roi:...` 拒绝并转 `UNVERIFIED`。
- 序列：本模块只支持**单计分帧**（`frame_count == 1` 且 `warmup_frames == 0`）。其他序列返回
  `UNVERIFIED`，原因 `unsupported_sequence:frame_count=<n>:warmup_frames=<n>:alsc_evaluates_single_scoring_frame`。
- 参考：不需要任何 `ref.*`；参考缺失不影响 ALSC。
- 无效/缺失/异常区域不可误判：
  - ROI 内平均亮度 `< 16.0`（luma code，见 §2）记为近黑：`near_black_roi:<name>:arm_a|arm_b`；
  - ROI 内高光截断像素占比 `>= 5%` 或平均亮度 `>= 245.0` 记为饱和：`saturated_roi:<name>:arm_a|arm_b`；
  - 上述任一情况（A 或 B、中心或任一角）都使目标指标无效、副作用记为 `unmeasured`、整结果
    `UNVERIFIED`（带上述原因），所有 7 项指标写入同一 `invalid_reason`。不得用近黑除零、饱和值或缺失
    ROI 当成改善。
  - ROI 转换失败（`roi_convert_failed:...`、`frame_convert_failed:...`、`roi_too_wide:...`）同样转
    `UNVERIFIED`。
- 模块不打开/不关闭源，不修改 manifest/帧内存；只通过 `isp_eval_pair_reader_next` 取计分帧视图。

## 2. 数值定义（统一的输出全幅码域）

所有像素统计统一调用冻结的 `isp_eval_frame_to_rgb8` 把 ROI/整帧转成 RGB8（每通道 0..255，输出全幅
码域），再计算下列量。NV12 的 limited/full range 与 BT.601/BT.709 由该冻结转换处理（limited：
`Y'=(Y-16)*255/219` 等），因此不同 range/format 的阈值口径一致；RGB24 原样使用。单位均为
“全幅输出码值（0..255）”。

- **亮度 luma code**：`L = 0.2126*R + 0.7152*G + 0.0722*B`（对 sRGB 编码输出 RGB8 使用 Rec.709 权重；
  0..255）。
- **色度 chroma code**：由同一 RGB8 导出的全幅 BT.601 型色度（中性灰为 128,128）：
  `Cb = 128 - 0.168736*R - 0.331264*G + 0.5*B`，
  `Cr = 128 + 0.5*R - 0.418688*G - 0.081312*B`（名义 0..255）。色偏在输出 RGB8 域度量，非内部 RAW 色度。
- **ROI 均值**：ROI 内所有像素 luma / Cb / Cr 的算术平均。
- **高光截断像素**：`max(R,G,B) >= 250` 的像素；用于 ROI 饱和判定和整帧截断比例。
- **角落空间噪声**：对 ROI 内 luma 的相邻水平/垂直像素差 `d` 做稳健单帧估计
  `noise = sqrt( sum(d^2) / (2 * pair_count) )`（`luma code` RMS）。ROI 至少需要 1 对相邻像素
  （宽或高 >= 2）；1x1 角 ROI 无相邻对 → 该指标无效，原因
  `noise_unmeasurable:roi_too_small:<corner_name>`，副作用 `unmeasured`。不依赖 libm（模块自带 Newton sqrt）。

## 3. 指标（共 7 项，写在 `result->metrics`）

每个指标分别给出 A 臂与 B 臂值；`delta = b - a`（report/core 计算）。百分比单位指标的变化量单位为
百分点（pp）。

| id | role | direction | unit | 定义 |
|---|---|---|---|---|
| `alsc_worst_corner_dev_pct` | target | lower_is_better | `%` | 四角相对中心亮度偏差的**最差角**：`max_c abs(L_center - L_c) / L_center * 100`（占中心平均亮度百分比，0 最好）。主目标指标。 |
| `alsc_worst_dark_corner_pct` | target | lower_is_better | `%` | 最差暗角：`max_c max(0, (L_center - L_c) / L_center * 100)`；0 表示没有角比中心暗。 |
| `alsc_worst_overcomp_pct` | target | lower_is_better | `%` | **过补偿**（角比中心亮）：`max_c max(0, (L_c - L_center) / L_center * 100)`；0 表示无过补偿。 |
| `alsc_corner_color_cast` | side_effect | lower_is_better | `chroma code` | 角落色偏：四个角中最大的 `max(abs(Cb_corner - Cb_center), abs(Cr_corner - Cr_center))`（相对中心，输出色度码差）。 |
| `alsc_corner_spatial_noise` | side_effect | lower_is_better | `luma code` | 四个角 ROI 空间噪声的最大值（§2 公式）。 |
| `alsc_center_luma` | side_effect | none | `luma code` | 中心 ROI 平均输出亮度（中心亮度锚点，信息向）。 |
| `alsc_highlight_clip_pct` | side_effect | lower_is_better | `% pixels` | 整帧高光截断像素比例（§2 定义，0..100）。 |

注：`alsc_worst_corner_dev_pct = max(alsc_worst_dark_corner_pct, alsc_worst_overcomp_pct)`（按各自最大角
取 max 后相等）；“优先最差角”即每个指标都按四角中**最差**（最大偏差/最大暗角/最大过补偿/最大色偏/最大
噪声）报告，而不是四角平均，避免单个坏角被平均掩盖。

## 4. 经验阈值与判定规则

阈值面向平场/均匀场景的输出 A/B 对比，是经验自检阈值而非普适图像质量标准；全部明确写在本文件与测试中。

### 4.1 无效区域阈值

| 常量 | 值 | 含义 |
|---|---|---|
| `ALSC_NEAR_BLACK_LUMA_CODE` | `16.0` luma code | ROI 平均亮度低于此值判为近黑，相对偏差不可靠 |
| `ALSC_SATURATED_CLIP_FRACTION` | `0.05`（5% 像素） | ROI 高光截断像素占比达到此值判为饱和 |
| `ALSC_SATURATED_MEAN_LUMA_CODE` | `245.0` luma code | ROI 平均亮度达到此值判为饱和（即使未达截断比例） |
| `ALSC_HIGHLIGHT_CODE` | `250`（max RGB 通道） | 单像素高光截断判定 |

### 4.2 目标结论（`target_outcome`）

令 `D_A = alsc_worst_corner_dev_pct(A)`、`D_B = alsc_worst_corner_dev_pct(B)`，
`C_A/C_B = alsc_center_luma(A/B)`，`K_A/K_B = alsc_highlight_clip_pct(A/B)`（百分比数值）。

- **反伪造守卫（优先于偏差比较）**：
  - 中心压暗：`(C_B - C_A) / C_A * 100 <= -5.0`（`ALSC_CENTER_DARKEN_TOL_PCT`）→ 守卫
    `center_darkened`，强制 `target_outcome = worse`；
  - 整图截白/新增高光截断：`K_B - K_A >= 5.0`（百分点，`ALSC_HIGHLIGHT_CLIP_INCREASE_PP`）→ 守卫
    `highlight_clipping`，强制 `target_outcome = worse`。
  - 两者只在 B 相对 A 明显恶化时触发（A=B 恒不触发），用于拒绝“压暗中心拉平比值”或“整图推到白/
    大量截断制造平坦比值”的伪改善。
- **正常比较**（`ALSC_DEV_SIGNIFICANCE_PP = 1.0` 个百分点）：
  - `D_B <= D_A - 1.0` → `improved`；
  - `D_B >= D_A + 1.0` → `worse`；
  - 否则 → `no_significant_change`。

过补偿在 `alsc_worst_corner_dev_pct` 中以绝对值计入（角比中心亮同样拉大偏差），因此过补偿幅度大于
原暗角时会自然判 `worse`；过补偿幅度较小但超过 §4.3 成本阈值时按 `improved_with_cost` 计并明确标出。

### 4.3 明显副作用（`side_effect_status` / `side_effect_note`）

每项副作用成本阈值都只在 **B 相对 A 变差**时触发，保证 A 与自身对照没有副作用代价：

| 检查 | 成本条件 | 说明 |
|---|---|---|
| 过补偿 | `over_B >= 3.0%` 且 `over_B >= over_A + 1.0%` | `ALSC_OVERCOMP_COST_PCT=3.0`，`ALSC_OVERCOMP_COST_DELTA_PCT=1.0` |
| 角落色偏 | `cast_B >= cast_A + 1.5` chroma code | `ALSC_COLOR_CAST_COST_DELTA_CODE=1.5` |
| 角落噪声 | `noise_B - noise_A >= 1.5` luma code，或（`noise_B >= 1.25 * noise_A` 且 `noise_B - noise_A >= 0.75`） | `ALSC_NOISE_ABS_DELTA_CODE=1.5`，`ALSC_NOISE_REL_RATIO=1.25`，`ALSC_NOISE_REL_MIN_DELTA_CODE=0.75` |
| 中心压暗守卫 | 见 §4.2 `center_darkened` | 同时是成本项 |
| 高光截断守卫 | 见 §4.2 `highlight_clipping` | 同时是成本项 |

- 所有 5 个 ROI 可测且角 ROI 噪声可测、无任一成本条件 → `side_effect_status = clean`，`note` 写明
  已检查项及实测值。
- 任一成本条件成立 → `side_effect_status = cost`，`note` 以 `center_darkened(...)`、
  `highlight_clipping(...)`、`overcompensation(...)`、`corner_color_cast(...)`、`corner_noise(...)`
  等标记列出触发项与数值。
- 角噪声无法测（如 1x1 角 ROI）→ `side_effect_status = unmeasured`，`note` 说明
  `noise_unmeasurable:roi_too_small:<corner_name>`；对应噪声指标无效带原因，其余指标仍有效。
- 缺少必需 ROI、近黑/饱和/转换失败等导致整体 `UNVERIFIED` 时，副作用为 `unmeasured`，`note` 为
  `not measured: <原因>`。

最终 `verdict` 由 core 的 `isp_eval_module_result_finalize` 按契约 §4.2 冻结表生成（模块不自行写
“改善”以外的判定）：例如目标 `improved` + 副作用 `unmeasured` → `unverified`
（`side_effect_not_measured`，目标改善但副作用未测不得判改善）；目标无变化 + 副作用 `cost` →
`worse`（`side_effect_cost_without_target_improvement`）；目标改善 + 成本 → `improved_with_cost`。

### 4.4 典型输入判定汇总（测试覆盖）

| 场景 | 预期 |
|---|---|
| A 角暗 20%，B 角暗 4%，中心不变、无新增色偏/噪声/截断 | `improved`（`target_improved`），`clean` |
| A 角暗 10%，B 角暗 25% | `worse`（`target_outcome_worse`），`clean` |
| A 与 B 完全相同（含本身已有暗角/过补偿/色偏/噪声） | `no_significant_change`，`clean` |
| 轻度过补偿：A 暗 20% → B 亮 4%（中心不变） | `improved_with_cost`，`cost: overcompensation(...)` |
| 重度过补偿：A 暗 20% → B 亮 20%（绝对偏差不变） | `worse`（`side_effect_cost_without_target_improvement`） |
| B 压暗中心 200→170 拉平四角 | 守卫 `center_darkened` → `worse`，`cost` |
| B 把 ROI 外整帧截白（截断比例 +72.9 pp） | 守卫 `highlight_clipping` → `worse`，`cost` |
| B 整帧/ROI 全白（饱和）或中心/角近黑（<16） | 对应 `saturated_roi:...` / `near_black_roi:...` → `unverified`，`unmeasured` |
| B 角落新增色偏或噪声（无目标变化） | `worse`（成本），`note` 标出 `corner_color_cast` / `corner_noise` |
| 角 ROI 为 1x1 导致噪声不可测但目标改善 | `unverified`（`side_effect_not_measured`），噪声指标无效带原因 |
| 缺 ROI、角色错、越界、开关未确认、A/B 不匹配、多帧/warmup | `unverified`，原因前缀 `missing_roi:` / `roi_role_invalid:` / `invalid_roi` / `switch_not_confirmed` / `ab_mismatch` / `unsupported_sequence:` |

## 5. 测试与构建

- 测试：`tests/alsc/test_alsc.c`（纯 C11，内存 NV12/RGB24 源，无文件/网络/第三方依赖），
  `tests/alsc/CMakeLists.txt` 挂 4 个 CTest：`alsc.positive`、`alsc.guards`、`alsc.chroma_stride`、
  `alsc.abnormal`。覆盖：
  - 正向改善、退化、相同（含已有过补偿/色偏/噪声的相同输入）、limited range 归一化；
  - 过补偿（轻/重）、中心压暗、整图截白与 ROI 饱和、近黑 ROI、噪声增加/降低、1x1 ROI 导致副作用未测；
  - RGB24（PPM）路径、NV12/RGB24 带 padding 的 stride（填充字节 0xA5 不应被读到）、NV12 色度区域色偏；
  - 异常输入：NULL 参数、缺 manifest/臂源、开关未确认、缺 ROI、ROI 角色错误、ROI 越界、无 primary ROI、
    `frame_count=0`、多帧/warmup、A/B 尺寸与格式不匹配。
- 构建/测试（本机工具链，仅写项目内 `build/dev`）：
  ```powershell
  powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -Clean
  ```
  脚本使用 VS 自带 CMake/CTest/Ninja + CodeBlocks MinGW GCC，C11 无扩展，`-Wall -Wextra -Wpedantic`
  零告警；CTest 结果包含 `alsc.positive`、`alsc.guards`、`alsc.chroma_stride`、`alsc.abnormal` 全绿。
  本次实测：`ctest` 5/5 通过（`contract_core` + 4 个 `alsc.*`），直接运行测试 623 checks / 0 failures
  （positive 109、guards 185、chroma_stride 78、abnormal 251）。

## 6. 样本与联调注意事项

- **合成样本（W9）/真实样本清单**：ALSC 案例必须是 NV12 或 PPM 单帧（`frame_count=1`,
  `warmup_frames=0`），并显式定义 5 个 `primary` ROI：`center`、`corner_tl`、`corner_tr`、`corner_bl`、
  `corner_br`；建议互不重叠、位于平场亮区，NV12 下 ROI 起止坐标尽量取偶数以对齐 4:2:0 色度采样。
  例：64x48 全幅、`center=(24,16,16,16)`、四角 `(4,4,12,12)/(48,4,12,12)/(4,32,12,12)/(48,32,12,12)`；
  full-range 中性 UV=128，A 臂中心 Y=200/角 Y=160（偏差 20%），B 臂中心 Y=200/角 Y=192（偏差 4%），
  预期 `improved`+`clean`。可另生成退化、过补偿、色偏/噪声反例样本。
- 平场帧背景不要设置成会触发近黑（ROI 均值<16）或饱和（ROI 截断>=5% 或均值>=245）的值，否则会按
  §1 得到 `UNVERIFIED`（这是有意防止误判，不是失败）。ROI 内应尽量均匀；空间噪声估计是单帧相邻差分，
  强纹理/边缘 ROI 会被计入“噪声”，不适合用纹理场景评估 ALSC 噪声。
- 色度 4:2:0：NV12 下本模块使用 `isp_eval_frame_to_rgb8` 的最近邻色度取样；奇数起点/宽度 ROI 会只覆盖
  部分色度样点，建议偶数对齐。PPM RGB24 无此限制。
- 噪声检查要求每个角 ROI 至少 2x1 或 1x2（建议至少 2x2）；1x1 角 ROI 会使噪声指标无效、副作用
  `unmeasured`，若目标同时改善则整体 `unverified`（`side_effect_not_measured`）。
- **输出效果标注**：报告中的指标 label 均带 `output`，文档/结论只描述输出帧的均匀性、色偏、噪声与截断；
  不要把这些数值解释为内部 RAW 阴影校正表/增益网格的准确性。`synthetic_selfcheck` 样本只作工具自检，
  不得表述为真机 ISP 效果。
- **CLI/报告联调**：本评估器不打开文件、不写报告、不关闭源；由 CLI 打开 A/B 源并经 pair reader 传入。
  结果固定 7 项指标，`metric_count=7`；有效结果均调用 finalize。所有 `UNVERIFIED` 路径也返回
  `ISP_EVAL_OK` 并带 7 项无效指标（含 `invalid_reason`）与 `unmeasured` 副作用说明，报告可直接输出。
  只有 API 误用（`input/out` 为 NULL）或内存不足等硬错误才返回非 OK 错误码。额外 `guard` ROI 不参与
  ALSC 计分但会由 pair reader 做越界校验。
- 阈值（§4）为经验自检阈值，若后续真实数据集分布需要调整，应同步修改本文件与 `tests/alsc/` 断言，
  不得按单次结果临时调参或按结果挑帧。
