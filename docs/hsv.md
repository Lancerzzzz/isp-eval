# v0.4 HSV 目标色卡 A/B 评估（`isp_eval_eval_hsv`）

本文档冻结 v0.4 `hsv`（I12）模块的评估定义、色彩数学、指标单位、判定门限（**经验门限，非行业标准**）、保护机制、未验证原因与已知局限。公共契约见 [`contract.md`](contract.md) 第 3–4、12 节；本模块不修改公共头/顶层构建/契约，只写独占路径。

- 实现文件：`src/hsv/hsv.c`（求值器）、`src/hsv/hsv_color.c` + `src/hsv/hsv_color.h`（内部 HSV 数学）
- 构建目标：`isp_eval_hsv`（STATIC，只依赖 `isp_eval_core`，纯 C11、不链接 libm）
- 测试：`tests/hsv/test_hsv_color.c`、`tests/hsv/test_hsv_eval.c`（CTest 名 `hsv.color_math`、`hsv.evaluation`）
- 独占路径：`src/hsv/**`、`tests/hsv/**`、`docs/hsv.md`
- 定位：**输出域离线评估器**，只比较同源 A/B 输出相对给定目标色卡的 HSV 误差；不实现 HSV/色彩处理，不认证 RAW 内部寄存器、标定或设备闭环，不声称真机画质改善。

## 1. 契约输入与实现顺序

| 项 | 要求 | 缺失/不满足时 |
|---|---|---|
| A/B 输入 | **NV12 8-bit 单帧**（`frame_count = 1`、`warmup_frames = 0`），A/B 格式/宽高/帧数/range/matrix 必须一致 | 非 NV12 → `unsupported_format:expected_nv12`；多帧或 `warmup_frames != 0` → `unsupported_sequence:frame_count=<n>:warmup_frames=<n>`；A/B 不齐 → pair reader 的 `ab_mismatch:*` 等原因为 `UNVERIFIED` |
| 主 ROI（primary） | 名为 `color_chart`，框住臂帧色卡区域，参与 `chart_cols × chart_rows` 网格采样 | `missing_roi:color_chart` / `invalid_roi:color_chart_not_primary` |
| 守卫 ROI（guard） | 名为 `neutral_guard`，覆盖臂帧中性灰/非目标区，用于保灰与串色保护 | `missing_roi:neutral_guard` / `invalid_roi:neutral_guard_not_guard` |
| 必需目标参考 | `ref.color_chart`：`valid = yes`、PPM RGB8 单帧，并带 `chart_cols >= 1`、`chart_rows >= 1`、`chart_inset >= 0` 网格 | `missing_reference:color_chart` / `invalid_reference:color_chart:<reason>` / `reference_not_opened:color_chart`；运行时非 PPM/多帧/非 full+RGB/读帧失败/网格非法 → `invalid_reference:color_chart:*` 或 `invalid_chart_grid:*` |
| 开关确认 | `switch_confirmed = yes` | pair reader 返回 `switch_not_confirmed` |
| 序列边界 | `start_frame + frame_count <= source.frames`、ROI 合法且至少一个 primary | pair reader 返回 `sequence_out_of_range:*`/`invalid_roi:*`/`missing_primary_roi` 等 → `UNVERIFIED` |
| 网格采样框 | 参考整图与 `color_chart` ROI 各自按网格划分后 `floor(W/cols) > 2*inset` 且 `floor(H/rows) > 2*inset` | `invalid_chart_grid:zero_grid_dimension` / `invalid_chart_grid:color_chart_reference` / `invalid_chart_grid:color_chart` / `invalid_chart_grid:empty_sample` |
| 目标参考非退化 | 网格块均值不能全部相同，且至少一个参考块彩度 `C >= 0.08` | `degenerate_reference:color_chart:constant_patches` / `degenerate_reference:color_chart:no_chromatic_patch` |

实现顺序（`src/hsv/hsv.c`）：

1. `out == NULL` / `input == NULL` 是 API 误用，返回 `ISP_EVAL_ERR_INVALID_ARG`；其余输入不可用按契约返回 `ISP_EVAL_OK` + `UNVERIFIED`。初始化结果为 `ISP_EVAL_MODULE_HSV`。
2. `isp_eval_pair_reader_open`（校验开关、A/B 对齐、序列边界、ROI 合法且至少一个 primary，并重置臂源）。
3. 查找 `color_chart`（必须 primary）与 `neutral_guard`（必须 guard）。
4. `isp_eval_ref_available` 检查 `ref.color_chart` 声明/有效性/是否已打开；原因原样写入结果。
5. 检查 `frame_count == 1 && warmup_frames == 0`，校验网格行列数与 `color_chart` ROI 网格非空。
6. 运行时复核参考源：RGB24（PPM）、单帧、FULL+RGB、帧视图合法、首帧可读、参考整图网格非空；读参考首帧（`reset` + `next`，不拥有/不关闭源）。
7. 读取首个计分帧（`pair_reader_next`；由于本模块要求 `warmup_frames=0`，首个返回即计分帧），复核两臂均为 NV12 且视图形状一致、ROI 在帧内。
8. 先采样 `neutral_guard` 整个 ROI；再按网格逐色块采样参考整图与 A/B 的 `color_chart` ROI，换算 HSV 并累计指标。
9. 检查参考退化；计算 10 项指标、目标容差、副作用代价触发项与 `side_effect_note`，**始终调用 `isp_eval_module_result_finalize`** 生成最终结论。

> 参考源由 CLI 按契约打开并放入 `input.refs[ISP_EVAL_REF_COLOR_CHART]`；求值器只使用 source 包装函数，不打开/关闭/释放任何源。帧视图只在当前对处理期间借用；采样只用一条行缓冲，不拷贝整帧。

## 2. 色卡网格采样（沿用 CCM 冻结约定）

严格按 `docs/contract.md` §3 的 CCM 色卡采样冻结约定：

- 对 `ref.color_chart` **整图**（宽 `W_ref`、高 `H_ref`）和臂帧 `color_chart` ROI（宽 `W_roi`、高 `H_roi`）**各自独立**按 `chart_cols × chart_rows` 划分；不要求参考与 ROI 等尺寸，不把 ROI 单应映射到参考坐标，只按格子索引一一对应。
- 格子边界（整数向下取整）：`x0 = col*W/cols`、`x1 = (col+1)*W/cols`（`y` 同理，`uint64` 乘除避免溢出）。
- 每格采样框半开区间：`[x0 + inset, x1 - inset) × [y0 + inset, y1 - inset)`，`inset = chart_inset`。
- 每格块值为采样框内 RGB 的算术均值（保留 `double`，不先量化回整数再换算 HSV）；每个采样像素经 core 冻结换算 `isp_eval_frame_to_rgb8` 转为 RGB8（RGB24 原样复制；NV12 按帧 `range`/`matrix` 限幅、矩阵转换、夹到 0..255 四舍五入，色度最近邻）。
- 网格非空条件：`floor(W/cols) > 2*inset` 且 `floor(H/rows) > 2*inset`（格子宽只可能为 `floor` 或 `ceil`，该条件保证所有采样框非空）；参考或 ROI 任一不满足 → `UNVERIFIED`。
- `neutral_guard` ROI 整块采样（不套网格、不内缩），统计平均彩度、平均 HSV 值、超彩度阈值像素比例与裁切比例。
- 采样按行调用 core 行转换，只额外分配一条最大采样宽度 ×3 的行缓冲（无整帧拷贝）。

## 3. 色彩数学与低彩度门限

`src/hsv/hsv_color.c` 实现确定性双精度数学，**不链接 libm**（只用四则运算与比较）：

输入为 core 冻结换算得到的显示参考 RGB8（0..255，sRGB 编码；色块均值为 double）：

```
C = (max(R,G,B) - min(R,G,B)) / 255          # HSV 彩度，等价 V*S，∈[0,1]
V = max(R,G,B) / 255                         # HSV 明度，∈[0,1]
S = C / V （V > 0 时；否则 0）                # HSV 饱和度，∈[0,1]
H ∈ [0,360) 度（C == 0 时取 0）：
  max == R: H = 60 * ((G-B)/(max-min))，负值加 360
  max == G: H = 60 * ((B-R)/(max-min) + 2)
  max == B: H = 60 * ((R-G)/(max-min) + 4)
```

- **环状色相距离**：`dH(H1,H2) = min(|H1-H2|, 360-|H1-H2|) ∈ [0,180]`，跨 0/360 接缝按最短弧计算（例如 355° 与 5° 距离 10°，不是 350°）。
- **低彩度不强行测色相**：设色相门限 `HSV_HUE_CHROMA_MIN = 0.08`（约 20 个 8-bit 码级的 max-min 差）。对某色块，只有当**参考与该臂块的彩度都 ≥ 0.08** 时才把色相项计入复合误差；否则色相项按 0 处理（不强制测色相），仅由 S/V 误差衡量该块。侧效色相指标只统计**参考、A、B 三块彩度均 ≥ 0.08** 的共同色块集合，保证 A/B 可比且低彩度旋转不会污染或掩盖结果。
- **颜色加权**：色相项按 `min(C_ref, C_arm)` 加权，高饱和色块的色相误差权重更大，低饱和块即使高于门限也权重较小——即“测环状色相并考虑饱和度”。
- 固定 sRGB 编码/显示参考假设；不按图拟合白平衡、色相或饱和度，不把“参考与臂图共有的偏移”拟合消失；不做 RGB 线性化或 Lab 换算（HSV 直接基于 core 输出 RGB8）。

## 4. 指标定义（固定 ID / 角色 / 单位）

共 10 项指标（≤16 上限）。`delta = b - a` 由公共 `isp_eval_metric_delta` 提供，CSV 不输出百分比列。

| 指标 ID | role | direction | unit | 定义 |
|---|---|---|---|---|
| `hsv_distance_mean` | `target` | `lower_is_better` | `distance` | 全部 `P = chart_cols × chart_rows` 个色块相对参考的**归一化 HSV 复合距离均值**：`e_i = (hue_term_i + |S_i-S_ref| + |V_i-V_ref|) / 3`，其中 `hue_term = (dH/180°) × min(C_ref, C_i)`（仅在双方彩度 ≥ 0.08 时非零，否则 0）；`e_i ∈ [0,1]`。**唯一 TARGET 指标。** |
| `hsv_distance_max` | `side_effect` | `lower_is_better` | `distance` | 全部色块复合距离最大值（最差色块/尾部），用于捕捉中位数/均值改善但单个离群色块变差。 |
| `hsv_hue_error_deg` | `side_effect` | `lower_is_better` | `deg` | 共同色相可测色块（参考、A、B 三块 `C >= 0.08`）上的平均**环状**色相误差（度）；无此类色块时 `valid=false`，原因 `no_chromatic_pair`。 |
| `hsv_saturation_error_mean` | `side_effect` | `lower_is_better` | `fraction` | 全部色块 `|S_i - S_ref|` 均值（0..1，诊断/辅助，复合距离已含其 1/3 权重）。 |
| `hsv_value_error_mean` | `side_effect` | `lower_is_better` | `fraction` | 全部色块 `|V_i - V_ref|` 均值（0..1，诊断/辅助，复合距离已含其 1/3 权重）。 |
| `hsv_neutral_guard_chroma` | `side_effect` | `lower_is_better` | `fraction` | `neutral_guard` ROI 平均彩度 `mean(C)`（0..1）；保灰/串色检查。 |
| `hsv_neutral_guard_colored_fraction` | `side_effect` | `lower_is_better` | `fraction` | `neutral_guard` 中单像素彩度 `C > 0.06` 的像素比例（0..1）；捕捉局部色渗/串色。 |
| `hsv_neutral_guard_value` | `side_effect` | `none` | `fraction` | `neutral_guard` ROI 平均 HSV 明度 `mean(V)`（0..1）；诊断中性灰亮度变化（代价值由门限判定，指标本身仅信息性）。 |
| `hsv_neutral_guard_clip_fraction` | `side_effect` | `lower_is_better` | `fraction` | `neutral_guard` ROI 中任一 RGB 通道为 0 或 255 的像素比例（灰阶/高光/暗部裁切，0..1）。 |
| `hsv_primary_clip_fraction` | `side_effect` | `lower_is_better` | `fraction` | `color_chart` ROI 所有网格采样框内任一 RGB 通道为 0 或 255 的像素数 ÷ 采样像素总数（色域/过饱和裁切，0..1）。 |

- 所有指标 A/B 分别按上述定义在 A 臂和 B 臂计算；同一参考下 A/B 使用完全相同的色块、网格与中性块集合。
- 单位说明：`distance` 为归一化复合距离（0..1，无量纲）；`deg` 为角度（度）；`fraction` 为 0..1 的归一化比例（含彩度/饱和度/明度/裁切比例）。
- 复合目标既量化目标色块相对误差，也防止“提高饱和度/亮度即收益”：B 远离目标时 `|S-S_ref|`、`|V-V_ref|` 或 `hue_term` 增大，复合距离上升。

## 5. 判定规则与经验门限

门限常量集中在 `src/hsv/hsv.c` 顶部（全部为**经验门限**，用于确定、可复现、可审查的判定，不是行业标准；调参须同步本文档与测试）：

```c
HSV_HUE_CHROMA_MIN            0.08   /* 色相测量/加权的最低 HSV 彩度 C */
HSV_TARGET_ABS_MIN            0.005  /* 复合距离绝对容差 */
HSV_TARGET_REL_FRAC           0.10   /* 相对 A 臂 10% 容差护栏 */
HSV_SIDE_ABS_MIN              0.01   /* 最差色块副作用绝对门限 */
HSV_SIDE_REL_FRAC             0.10   /* 最差色块副作用相对门限 */
HSV_HUE_COST_ABS_MIN          2.0    /* 平均色相误差恶化绝对门限（度） */
HSV_HUE_COST_REL_FRAC         0.10   /* 平均色相误差恶化相对门限 */
HSV_GUARD_CHROMA_ABS_MIN      0.01   /* guard 平均彩度升高绝对门限 */
HSV_GUARD_CHROMA_REL_FRAC     0.10   /* guard 平均彩度升高相对门限 */
HSV_GUARD_COLORED_ABS_MIN     0.01   /* guard 有色像素比例升高绝对门限 */
HSV_GUARD_COLORED_REL_FRAC    0.10   /* guard 有色像素比例升高相对门限 */
HSV_GUARD_VALUE_ABS_MIN       0.05   /* guard 平均明度变化绝对门限 */
HSV_GUARD_VALUE_REL_FRAC      0.10   /* guard 平均明度变化相对门限 */
HSV_GUARD_COLOR_CHROMA_FLOOR  0.06   /* guard 单像素视为“有色”的彩度下限 */
HSV_CLIP_ABS_MIN              0.01   /* 裁切像素比例绝对增加门限（1 个百分点） */
HSV_CLIP_REL_FRAC             0.10   /* 裁切像素比例相对增加门限 */
```

### 5.1 `target_outcome`（唯一 TARGET：`hsv_distance_mean`）

记 `A = hsv_distance_mean.a`、`B = hsv_distance_mean.b`，容差 `T = max(0.005, 0.10 × A)`：

- `B <= A - T` → `target_outcome = improved`
- `B >= A + T` → `target_outcome = worse`
- 其余 → `target_outcome = no_significant_change`

A 与自身对比（A/B 完全相同）时所有指标 A=B、复合距离差为 0，必落入 `no_significant_change`；且 `target_outcome=improved` 还要求 B 在目标色卡上真实接近参考（不能靠提高饱和度/明度或盲调色相取得）。

### 5.2 副作用检查（`clean` / `cost`）

完成采样后副作用**必然已测量**（guard 与裁切指标恒有效；色相指标在无共同可测色块时合法无效 `no_chromatic_pair`），满足“必须有一项明显副作用检查”，不会把完成评估置为 `unmeasured`。以下任一项成立则 `side_effect_status = cost`，否则 `clean`：

1. **色相恶化**（`hsv_hue_error_deg` 有效）：`B_hue >= A_hue + max(2.0, 0.10 × A_hue)`（度）→ 触发 `hue`；捕捉盲调色相/相位错误。
2. **最差色块退化**：`B_max >= A_max + max(0.01, 0.10 × A_max)` → 触发 `worst_patch`；捕捉均值改善但单个色块明显变差。
3. **中性灰偏色/串色（均值）**：`B_guard_chroma >= A_guard_chroma + max(0.01, 0.10 × A_guard_chroma)` → `neutral_guard_chroma`。
4. **中性灰局部色渗（像素比例）**：`B_guard_colored - A_guard_colored >= 0.01` 且（`A==0` 时 `B>0`；否则 `B >= 1.10 × A`）→ `neutral_guard_color_bleed`。
5. **中性灰亮度偏移**：`|B_guard_value - A_guard_value| >= max(0.05, 0.10 × A_guard_value)` → `neutral_guard_value`；保护 `neutral_guard` 不被整体压暗/提亮。
6. **中性灰裁切**：`B_guard_clip - A_guard_clip >= 0.01` 且（`A==0` 时 `B>0`；否则 `B >= 1.10 × A`）→ `neutral_guard_clipping`。
7. **主区色域/过饱和裁切**：`B_primary_clip - A_primary_clip >= 0.01` 且（`A==0` 时 `B>0`；否则 `B >= 1.10 × A`）→ `primary_clipping`。

`side_effect_note`（≤255 字节，超长安全截断）以 `clean: ` 或 `COST[触发项列表]: ` 开头，随后给出 `dist`、`hue`（或 `unmeasured(no_chromatic_pair)`）、`worst`、`guard c/n/v`、`clip p/g` 的 A→B 值及主要容差（c=平均彩度，n=有色像素比例，v=平均明度，p=主区采样框，g=guard），说明检查了什么与判定阈值。

### 5.3 最终结论

求值器只设置 `target_outcome`、副作用状态与指标，最终 `verdict`/`verdict_reason` 一律由 core 的 `isp_eval_module_result_finalize` 按 contract §4.2 冻结规则生成（`improved`、`improved_with_cost`、`no_significant_change`、`worse`、`unverified`）；模块不自行写“全面改善”。

### 5.4 未验证（`UNVERIFIED`）原因清单

提前失败返回 `ISP_EVAL_OK`、结果 `verdict=unverified`、`target_outcome=inconclusive`、`side_effect=unmeasured`，追加 10 项无效指标（`invalid_reason` 与 `verdict_reason` 一致），`side_effect_note="not evaluated: unverified input"`：

| 原因（`verdict_reason`） | 触发条件 |
|---|---|
| pair reader 错误消息：`missing_manifest`、`missing_source:arm_a`/`arm_b`、`switch_not_confirmed`、`source_info_invalid:*`、`ab_mismatch:*`、`sequence_invalid:*`、`sequence_out_of_range:*`、`missing_roi`、`invalid_roi_count`、`invalid_roi:*`、`missing_primary_roi`；以及帧读取时的 `source_eof_before_expected_frame:*`、`invalid_frame_view:*` | `isp_eval_pair_reader_open`/`next` 校验失败（取 core 的 `err.message`） |
| `missing_roi:color_chart` / `invalid_roi:color_chart_not_primary` | 缺名为 `color_chart` 的 ROI 或其角色非 `primary` |
| `missing_roi:neutral_guard` / `invalid_roi:neutral_guard_not_guard` | 缺名为 `neutral_guard` 的 ROI 或其角色非 `guard`（必需守卫缺失不得当通过） |
| `missing_reference:color_chart` / `invalid_reference:color_chart:<reason>` / `reference_not_opened:color_chart` | 未提供参考 / 清单 `valid=no` 带原因 / 声明有效但 CLI 未打开 |
| `unsupported_sequence:frame_count=<n>:warmup_frames=<n>` | 非单帧或 `warmup_frames != 0` |
| `invalid_chart_grid:zero_grid_dimension` / `invalid_chart_grid:color_chart` / `invalid_chart_grid:color_chart_reference` / `invalid_chart_grid:empty_sample` | 行列数为 0、ROI 或参考图网格采样框为空、采样异常 |
| `unsupported_format:expected_nv12` | 臂帧视图不是 NV12（PPM 臂等） |
| `invalid_frame_view:dimensions_mismatch` / `invalid_roi:roi_exceeds_frame_view` | 两臂视图形状不一致或 ROI 超出帧视图 |
| `invalid_reference:color_chart:unsupported_format_expected_ppm` / `:not_single_frame` / `:not_rgb_full_range` / `:frame_info_mismatch` / `:no_frame` / `:info:*` / `:reset:*` / `:next:*` / `:frame:*` | 声明 `valid=yes` 但运行时参考源格式/帧数/range/matrix/帧视图/读取失败 |
| `degenerate_reference:color_chart:constant_patches` / `degenerate_reference:color_chart:no_chromatic_patch` | 目标参考所有色块均值相同（常数图），或没有任何彩度 `C >= 0.08` 的有色目标块（缺可测目标证据） |
| `missing_compared_frame` | pair reader 未返回计分帧即 EOF |
| `sample_failed:<detail>` / `unsupported_sample_width` | core 行转换失败或采样宽度溢出（正常输入不会触发） |
| `no_memory` | 行缓冲分配失败（返回硬错误 `ISP_EVAL_ERR_NO_MEMORY`，同时尽量保留 `UNVERIFIED` 结果） |

API 误用（`input == NULL`、`out == NULL`）返回硬错误 `ISP_EVAL_ERR_INVALID_ARG` 并写 `err`；其余输入不可用一律 `UNVERIFIED`，不丢弃原因、不默认通过。

## 6. 可靠性、边界与已知局限

- **仅输出域**：只看 A/B 输出帧相对目标色卡的 HSV 现象；不能认证 RAW 内部 HSV/色彩模块、寄存器、标定或设备端闭环；不读取 RAW、不模拟 ISP、不调用设备 SDK。
- **目标参考优先**：所有目标量都是相对 `ref.color_chart` 的误差；缺参考、`valid=no`、未打开、运行时格式/网格不符、参考退化（常数块或全低彩）一律 `UNVERIFIED`，不用 A/B 自身或空数据替代；参考本身不能由 A/B 反推或默认拟合。
- **参考可靠性**：参考图若过曝/欠曝/裁切/色域溢出/不是 sRGB 编码或网格与色卡实际排布不符，结论只反映给定参考的相对接近度，不能作为绝对色准或设备色彩认证。
- **显示参考假设**：RGB8 按 sRGB 编码的显示参考直接计算 HSV（不做线性化与 Lab/ICC/白点换算）；NV12 先经 core 冻结换算得到 RGB8；若实际数据是广色域、其他传递函数或 range/matrix 元数据有误，绝对 HSV 坐标会有系统偏差。
- **低彩度色相门限**：`C < 0.08` 的块不强制测色相（复合误差忽略色相项，侧效色相指标排除低彩块）；这是有意设计，避免近中性噪声主导色相；但若色卡本身没有足够彩度的目标块，会按 `degenerate_reference:color_chart:no_chromatic_patch` 拒绝，不猜测色相目标。
- **色卡网格**：只按格子索引与均值比较，不检测色块边界错位、几何透视/旋转或色卡排布变化；网格行列/内缩必须正确写入清单；参考整图与 ROI 各自独立划分，不要求等尺寸。
- **单帧与 4:2:0**：只评估单帧（`warmup_frames=0`）；多帧、时序抖动、运动、照度变化均不支持并返回 `UNVERIFIED`。NV12 4:2:0 最近邻色度会限制小色块/边缘精度，测试与样本应使用足够大的纯色色块。
- **裁切定义**：裁切按采样/守卫像素的变换后 RGB8 任一通道恰为 0 或 255 计比例；不区分高光/暗部/单通道软压缩，参考自身裁切不计入副作用比较。
- **门限经验性**：0.08 彩度门限、0.005 绝对容差、10% 相对护栏、0.01/0.02/0.05/2° 等为基于合成自检与 8-bit 噪声经验的确定性门限，不是行业标准；跨数据集使用可在评审后统一调整常量并同步文档/测试。
- **不按结果挑帧、不报百分比**：CSV 只输出绝对差；关侧为 0 时不报百分比。

## 7. 测试覆盖与构建证据

测试全部使用**内存帧**与自生成色卡/合成像素（不下载、不使用受限素材、不写项目外文件；临时对象均在测试进程内）。

### `tests/hsv/test_hsv_color.c`（`hsv.color_math`）

- RGB8→HSV：黑/白/红/绿/蓝/黄/青/品红主色与并列最大通道边界；0/360 接缝附近 `(255,16,0)` 与 `(255,0,16)`；分数块均值；`C = S×V` 一致性；低彩度样本 `(120,118,116)`；防御性钳位；全采样网格 216 组 RGB 的 H/S/V/C 范围与一致性扫描。
- 环状色相距离：0/360 跨零（10°↔350°=20°、359°↔1°=2°、355°↔5°=10°、354°↔6°=12°）、180° 对径、对称性、越界角度归一化。
- 当前自检输出：`hsv color math test: 1168 checks passed`。

### `tests/hsv/test_hsv_eval.c`（`hsv.evaluation`）

使用内存 NV12/RGB24 source（覆盖真实有限/全幅与 BT.601/BT.709 路径由 core 校验）与 3×2 合成色卡（4 个有色块 + 1 中性灰 + 1 低彩块），并在测试侧独立按公式计算期望指标逐项核对（容差 1e-9）：

1. **改善/干净**：A 降饱和（色度×0.4）、B 匹配目标参考 → `improved`、`clean`、`target_improved`；全部 10 项指标与期望一致、单位/角色/方向固定。
2. **无变化**：A=B 匹配参考、A=B 相同退化 → `no_significant_change`、`clean`、所有指标 delta=0，不误判改善。
3. **反向/变差**：A 匹配参考、B 退化 → `worse`、`target_outcome_worse`。
4. **不能把提高饱和度当收益**：A 匹配目标、B 过饱和（色度×1.4）→ `worse`；轻微欠饱和 A（×0.8）对过饱和 B（×1.4）→ B 目标彩度/HSV 误差更大，判 `worse`；亚门限 +1 亮度码变化 → `no_significant_change`、`clean`。
5. **代价（improved_with_cost / cost）**：目标改善同时——neutral_guard 染彩、半区局部色渗、guard 裁白（灰阶裁切/亮度）、主区单色块色域裁切、最差色块退化、guard 强亮度偏移；逐项断言 `cost` 与 `side_effect_note` 触发项。
6. **跨零角**：目标色相位于 350° 附近，A 负向偏移、B 跨过 0° 接缝到小正角度且环状误差更小 → 判改善且色相距离为跨零最短弧；测试先验证构造确实跨零。
7. **低彩度门限**：低彩块 A/B 的 S/V/C 相同但色相相差约 180°，色相门限跳过低彩块（侧效色相指标仅由有色块共同集合给出 0），不因低彩度色相噪声判变差。
8. **畸形网格/缺参考/退化参考**：缺段、`valid=no`、未打开、零行列、主 ROI/参考网格内缩过大、运行参考 NV12/多帧/非 full+RGB/EOF/帧尺寸不符、常数参考块、全灰阶无彩参考 → 各自精确 `UNVERIFIED` 原因；pair reader 失败（缺 primary、缺 guard、角色错、开关未确认、A/B 矩阵不匹配、多帧/非零 warmup、序列越界、ROI 越界、缺臂源、缺 manifest、源 EOF、畸形帧视图、非 NV12 臂、API 误用）。
9. **边界与 stride**：参考 RGB24 加 5 字节行填充、NV12 臂 `stride_y=width+8`、`stride_uv=width+6` 且填充区写入 0xFF/0x00 毒化数据 → 结果与紧致 stride 逐指标一致；参考 10×3 与 ROI `(2,2) 20×6` 不同尺寸、非整除 3 列边界/内缩 1，参考/臂边界毒化仅保留采样框内有效像素 → 目标误差精确为 0；最小 1 像素采样框边界（`floor=3, inset=1`）。
10. **start_frame 跳过**：2 帧源中第 0 帧为裁切垃圾帧，`start_frame=1, frame_count=1, warmup_frames=0` 的结果与单帧正常源逐指标一致。
- 当前自检输出：`hsv evaluation test: 1928 checks passed`。

### 构建与 CTest 记录

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -Clean
```

- 干净构建保留既有测试全部无回归，新增 `hsv.color_math`、`hsv.evaluation` 2 项并纳入全量回归；全量 CTest **168/168 通过、0 skipped**；C11、`-Wall -Wextra -Wpedantic` **零告警**，无 libm/第三方库依赖，MinGW `-static` 链接。
- `isp_eval_hsv` 仅依赖 `isp_eval_core`；顶层按 `ISP_EVAL_MODULE_STREAMS` 可选发现 `src/hsv` 与 `tests/hsv`，CLI 自动启用 `hsv` 调度。

## 8. 联调与样本建议

- **清单字段**：schema 1 不变；`[case] module = hsv`、`switch_confirmed = yes`、`start_frame` 指向计分帧、`frame_count = 1`、`warmup_frames = 0`。A/B 均为 NV12，显式写全 `width/height/frames/stride_y/stride_uv/range/matrix`；建议色卡区域用大块纯色并保证 `stride_uv` 偶数、`width/height` 偶数。
- **ROI**：必须提供 `color_chart`（`role = primary`）与 `neutral_guard`（`role = guard`）。`color_chart` 框住色卡外接框且满足 `floor(W/cols) > 2*inset`、`floor(H/rows) > 2*inset`；`neutral_guard` 放在中性灰块/灰墙/中性背景上，覆盖足够像素以稳定均值与有色比例。
- **参考色卡**：`[ref.color_chart]` 必须 `valid = yes`、`format = ppm`、`frames = 1`、`chart_cols >= 1`、`chart_rows >= 1`、`chart_inset >= 0`，且参考整图同样满足网格非空约束；`width/chart_cols > 2*chart_inset`、`height/chart_rows > 2*chart_inset`。参考应包含多个互不相同的有色块（至少一个 `C >= 0.08`）以及中性灰/低彩块；避免整图常数或仅灰阶（会 `degenerate_reference:*`）。参考整图尺寸可不同于 ROI，但格子索引必须与臂帧色卡排布一一对应。
- **合成样本建议**（仅 `provenance = synthetic_selfcheck`，报告保留冻结合成声明，不代表真机画质）：
  - `improved/clean`：A 臂色度整体衰减或色相偏移，B 臂更接近目标色卡；`neutral_guard` 与 A 完全一致且无新增裁切。
  - `improved_with_cost`：B 臂主体接近目标，但（a）`neutral_guard` 染彩/局部串色/亮度漂移/裁白，或（b）主区某色块过饱和裁切/最差块退化，或（c）带饱和度的色相恶化。
  - `worse`：A 匹配参考、B 偏离目标（含盲增饱和度/盲调色相）；或 A 轻微欠饱和而 B 过饱和到更远。
  - `no_significant_change`：A=B（匹配或同等退化）；A 与 B 仅有亚门限码值差；A/B 相同输入必须不判改善。
  - 边界/反例：跨 0/360 接缝色相（如目标 ~350°、A ~330°、B ~5°）；低彩度块色相旋转（应被门控跳过）；畸形网格（内缩过大/行列 0/ROI 过小）；缺参考、`valid=no`、参考未打开、运行参考格式错误、退化参考（常数块/全灰阶）；A/B 不匹配、开关未确认、多帧/非零 warmup、缺 `neutral_guard` 或角色错误、带填充 stride 与色卡边界毒化像素样本。
- **报告消费**：`hsv_distance_mean` 是唯一 TARGET；其余为 SIDE_EFFECT（`hsv_hue_error_deg` 在无色相可测色块时为合法无效 `no_chromatic_pair`，不导致整项 UNVERIFIED）。报告/CSV 直接按 `role/unit/direction` 输出；结论由 core `finalize` 生成，保留未验证原因与副作用说明。
