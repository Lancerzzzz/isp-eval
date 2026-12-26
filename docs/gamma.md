# gamma 目标曲线评估器（`isp_eval_eval_gamma`）冻结分析定义

本文档冻结 `src/gamma` 中 `isp_eval_eval_gamma` 的输入约定、ROI 语义、指标定义、经验阈值、判定规则、防误判约束与测试夹具。
实现位于 `src/gamma/gamma.c`，测试位于 `tests/gamma/test_gamma.c`，构建目标为 `isp_eval_gamma` / `isp_eval_test_gamma`，CTest 名为 `gamma.positive`、`gamma.reference`、`gamma.stride`、`gamma.abnormal`。

本模块遵循 `docs/contract.md`（contract = 1 / manifest schema = 1）与 `docs/next.md` §2，只写入自己的独占路径 `src/gamma/**`、`tests/gamma/**`、`docs/gamma.md`。

**边界声明（重要）**：本模块是**输出域、目标参考驱动的单帧离线评估器**，不是 ISP，也不是 RAW 标定工具。它只读取同源单帧 NV12 的 A/B **输出**与 `valid=yes` 的 PPM 目标 Gamma 响应参考，比较灰阶坡道相对目标曲线的误差，并检查灰阶反转、剪切、色带、颜色副作用。它不读取 RAW/Bayer、不推断或认证内部 Gamma 模块、LUT、寄存器、标定或设备闭环；本文全部阈值均为**项目经验值，不是行业标准或真机画质验收门限**。`provenance` 由清单/报告区分，合成样本仅用于工具链路与判定规则自检。

---

## 1. 输入约定与前置校验

| 项 | 约定 |
|---|---|
| 模块与入口 | 清单 `module = gamma`；入口 `isp_eval_status isp_eval_eval_gamma(const isp_eval_eval_input *, isp_eval_module_result *, isp_eval_error *)`，结果 `module = ISP_EVAL_MODULE_GAMMA` |
| A/B 格式 | 仅 NV12 8-bit（`ISP_EVAL_PIX_NV12`）；A/B 非 NV12 → 全部指标无效 + `UNVERIFIED`，原因 `unsupported_format:expected_nv12:got=<format token>` |
| 帧数 | 仅单计分帧：`frame_count == 1` 且 `warmup_frames == 0`；其他序列 → 全部指标无效 + `UNVERIFIED`，原因 `unsupported_sequence:frame_count=<n>:warmup_frames=<n>:requires_single_scoring_frame`。`start_frame` 可为任意合法绝对帧号，由 `pair_reader` 负责跳过前序帧 |
| 必需主区 ROI | 精确名称 `gray_ramp` 且角色为 `primary`；缺失 → `missing_roi:gray_ramp`；存在但角色错误 → `roi_role_invalid:gray_ramp:expected_primary`；均全部指标无效 + `UNVERIFIED` |
| 必需 guard ROI | 精确名称 `color_guard` 且角色为 `guard`；缺失 → `missing_roi:color_guard`；角色错误 → `roi_role_invalid:color_guard:expected_guard`；均全部指标无效 + `UNVERIFIED`。额外 ROI 忽略 |
| 必需目标参考 | `valid=yes` 且已打开的 `ref.full_color`：PPM P6 / RGB24 单帧、与臂帧同宽高。缺失/未打开/无效保留 `isp_eval_ref_available` 原因（`missing_reference:full_color`、`invalid_reference:full_color:<reason>`、`reference_not_opened:full_color`）→ `UNVERIFIED`。参考源不是 RGB24 单帧 → `unsupported_format:full_color_reference_must_be_ppm_single_frame`；维度不符 → `ab_mismatch:reference_dimensions_...`；重置/读取/帧校验失败 → `reference_reset_failed:...`、`reference_read_failed:...`、`invalid_reference_frame:...`、`ab_mismatch:reference_frame_...` |
| 数值域 | A/B 通过 core `isp_eval_frame_get_rgb8` 按各自声明的 `range/matrix` 转为 RGB8；参考为 RGB24。统一用全范围 luma `L = (299*R + 587*G + 114*B) / 1000`（0..255 code）；中性灰时 L 为精确整数。灰阶反转/色带按 ROI 内水平+垂直相邻像素对检测；guard 颜色指标按 RGB 通道计算 |
| 流式与内存 | 只通过 `isp_eval_pair_reader_next` 读一个计分帧；参考只 reset+next 一次；不保留帧视图、不修改/释放/关闭源、模块自身**零堆分配**、不使用 libm；只读取 ROI 内像素，所有访问按各帧 `stride[0]` / `stride[1]` 步进并忽略行 padding |
| 失败语义 | 比较无法成立（开关未确认、A/B 不匹配、源缺失/截断、序列越界、ROI 越界、缺必需 ROI、格式/序列不支持、参考无效/退化、帧视图不匹配）→ 返回 `ISP_EVAL_OK` + `UNVERIFIED` + 原因，并把全部 11 项指标写为无效、副作用 `unmeasured`、note `not_measured: <原因>`；仅 API 误用（`out/input == NULL`）与内部加指标失败返回非 OK 错误码 |

---

## 2. 指标总表（固定 11 项，ID/角色/方向/单位冻结）

| # | 指标 ID | role | direction | unit | 定义 |
|---|---|---|---|---|---|
| 1 | `gamma_gray_curve_mae` | `target` | `lower_is_better` | `Y code` | `gray_ramp` 内逐像素平均绝对 luma 误差 `mean abs(L_out - L_target)` |
| 2 | `gamma_gray_curve_rmse` | `target` | `lower_is_better` | `Y code` | `sqrt(mean((L_out - L_target)^2))`，目标曲线响应误差 |
| 3 | `gamma_gray_inversion_pct` | `target` | `lower_is_better` | `% pairs` | 目标 luma 相邻梯度 `abs(ΔL_target) >= 1.0` 的相邻对中，输出梯度方向相反且 `abs(ΔL_out) >= 1.0` 的百分比（灰阶反转） |
| 4 | `gamma_gray_banding_pct` | `target` | `lower_is_better` | `% pairs` | 目标 luma 相邻梯度 `abs(ΔL_target) >= 2.0` 的相邻对中，输出被压平 `abs(ΔL_out) < 0.5` 的百分比（色带/台阶化）；若无此类目标梯度对则记 0.0 |
| 5 | `gamma_gray_extra_clip_pct` | `target` | `lower_is_better` | `% pixels` | `gray_ramp` 中输出 luma `<= 4.0` 或 `>= 251.0` 且目标 luma 未接近端点（`8.0 < L_target < 247.0`）的像素百分比（超出目标的剪切） |
| 6 | `gamma_guard_color_error` | `side_effect` | `lower_is_better` | `code8` | `color_guard` 内输出 RGB 相对目标参考 RGB 的平均逐通道绝对误差 `sum(abs(ΔR)+abs(ΔG)+abs(ΔB))/(3*N)`（保护颜色/防色偏） |
| 7 | `gamma_guard_black_clip_pct` | `side_effect` | `lower_is_better` | `% pixels` | `color_guard` 中输出 luma `<= 4.0` 且目标 luma `> 8.0` 的像素百分比（超出目标的暗部剪切） |
| 8 | `gamma_guard_white_clip_pct` | `side_effect` | `lower_is_better` | `% pixels` | `color_guard` 中输出 luma `>= 251.0` 且目标 luma `< 247.0` 的像素百分比（超出目标的高光剪切） |
| 9 | `gamma_guard_color_clip_pct` | `side_effect` | `lower_is_better` | `% pixels` | `color_guard` 中任一通道输出 `<= 1` 且目标通道 `>= 6`，或输出 `>= 254` 且目标通道 `<= 249` 的像素百分比（颜色过饱和/剪切） |
| 10 | `gamma_guard_color_detail_rms` | `side_effect` | `higher_is_better` | `code8` | `color_guard` 内水平+垂直相邻像素 RGB 欧氏差平方均值的平方根（颜色细节保留代理） |
| 11 | `gamma_guard_color_banding_pct` | `side_effect` | `lower_is_better` | `% pairs` | `color_guard` 中目标相邻对最大通道差 `>= 2.0` 时，输出最大通道差 `< 0.5` 的百分比（颜色色带/细节压平） |

所有有效指标值有限；无效指标必填 `invalid_reason`。`delta = b - a` 由 core 统一报告；CSV 不输出百分比列。

---

## 3. 证据检查与目标判定

### 3.1 目标参考证据（缺证据不得通过）

- `gray_ramp` 像素数 `N < 4` → `insufficient_target_evidence:gray_ramp_too_small`。
- 目标参考在 `gray_ramp` 内必须是有效灰阶坡道/曲线目标：四舍五入目标 luma 的不同码级数 `>= 4`、`max(L_target) - min(L_target) >= 16.0`、目标 luma `RMSdev >= 6.0`、目标相邻梯度对（`|ΔL_target| >= 1.0`）数 `>= 2`；否则 → `degenerate_reference:gray_ramp_flat_or_low_range`。常数/退化/仅 2 级目标、主区平坦目标均不得通过。
- 缺参考、`valid=no`、参考未打开、参考格式/尺寸/帧数错误、读取失败均按 §1 返回 `UNVERIFIED`。

### 3.2 目标判定（只看 5 项 `target` 指标）

对每项 lower-is-better 目标指标计算变化分类：

```
gain = a - b; loss = b - a;
improved: gain >= min_abs 且 (a > 0 时 gain/a >= 0.10)
worse:    loss >= min_abs 且 (a > 0 时 loss/a >= 0.10；a == 0 时按绝对差)
否则: no_change
```

`min_abs`：`gamma_gray_curve_mae` 0.5、`gamma_gray_curve_rmse` 0.5、`gamma_gray_inversion_pct` 0.5、`gamma_gray_banding_pct` 1.0、`gamma_gray_extra_clip_pct` 1.0。

- 任一目标指标 `worse` → `target_outcome = worse`（例如曲线误差略降但新增灰阶反转/剪切/色带仍判变差，防止用提亮或加对比换取表面误差下降）。
- 否则任一目标指标 `improved` → `target_outcome = improved`。
- 否则 → `target_outcome = no_significant_change`。

因为主目标指标均为**相对目标曲线的灰阶误差/反转/色带/剪切**，B 相对 A 单纯提亮、压暗、拉高对比不会自动得分；只有输出向目标曲线收敛且不引入反转/色带/剪切才判改善。A 与自身对照（A == B）所有 delta 为 0，必为 `no_significant_change`。

### 3.3 `color_guard` 副作用与代价

guard 证据有效条件：像素数 `>= 4` 且存在至少 1 条 ROI 内水平/垂直相邻边。不满足 → 副作用 `UNMEASURED`（note `not_measured:insufficient_guard_evidence:color_guard_requires_pixels>=4_and_adjacent_pairs`）；此时无法计算相邻细节/色带的 guard 指标写为无效（`no_adjacent_pairs_in_color_guard` / `no_gradient_pairs_in_color_guard`），目标若改善由 core `finalize` 拦为 `UNVERIFIED` / `side_effect_not_measured`，不得判提升。

guard 证据有效时，以下任一成立判 `side_effect_status = cost`（note 以 `guard_cost:` 开头并列出触发项与实测值）：

| 触发 | 条件（项目经验阈值） |
|---|---|
| 颜色误差增加 | `color_error_b - color_error_a >= 1.0 code8` 且（`a == 0` 或相对增加 `>= 10%`） |
| 新增暗部剪切 | `black_clip_pct_b - black_clip_pct_a >= 1.0` 个百分点 |
| 新增高光剪切 | `white_clip_pct_b - white_clip_pct_a >= 1.0` 个百分点 |
| 新增通道颜色剪切 | `color_clip_pct_b - color_clip_pct_a >= 1.0` 个百分点 |
| 颜色细节损失 | `detail_a >= 0.5` 且 `detail_a - detail_b >= 0.5` 且相对损失 `>= 10%` |
| 颜色色带增加 | 有目标梯度对时 `banding_pct_b - banding_pct_a >= 1.0` 个百分点 |

无触发则 `CLEAN`（note 以 `guard_clean:` 开头）。目标无变化而 guard 出现代价时，core `finalize` 判 `worse`（`side_effect_cost_without_target_improvement`）。

---

## 4. 经验阈值（项目冻结值，不是行业标准）

以下常量冻结于 `src/gamma/gamma.c` 顶部；调整必须同步修改本文件与 `tests/gamma/` 断言。

| 常量 | 值 | 单位/含义 |
|---|---|---|
| `GB_TARGET_MIN_ABS_DELTA` / `GB_TARGET_MIN_REL_DELTA` | `0.5` / `0.10` | 目标误差显著性最小绝对/相对变化 |
| `GB_PRIMARY_MIN_PIXELS` | `4` | `gray_ramp` 最少像素数 |
| `GB_TARGET_MIN_RANGE` / `_CONTRAST` / `_LEVELS` | `16.0` / `6.0` / `4` | 目标坡道最小 luma 极差、RMS 对比度、不同码级数 |
| `GB_TARGET_MIN_GRADIENT_PAIRS` | `2` | 目标相邻梯度对（`abs(ΔL)>=1.0`）最少数量 |
| `GB_GRADIENT_MIN_DELTA` / `GB_BANDING_GRADIENT_MIN_DELTA` | `1.0` / `2.0` | 反转/渐变对、色带目标梯度判定门槛 |
| `GB_FLAT_MAX_DELTA` | `0.5` | 输出被判定为压平（色带）的上限 |
| `GB_GUARD_MIN_PIXELS` | `4` | `color_guard` 最少像素数 |
| `GB_GUARD_GRADIENT_MIN_DELTA` | `2.0` | guard 色带目标最大通道差门槛 |
| `GB_CLIP_LUMA_LOW` / `_HIGH` | `4.0` / `251.0` | 输出近黑/近白剪切判定 |
| `GB_CLIP_TARGET_LOW` / `_HIGH` | `8.0` / `247.0` | 目标未剪切裕量 |
| `GB_COLOR_CLIP_LOW` / `_HIGH` | `1` / `254` | 输出通道剪切判定 |
| `GB_COLOR_TARGET_MARGIN_LOW` / `_HIGH` | `6` / `249` | 目标通道未剪切裕量 |
| `GB_COLOR_ERROR_COST_ABS` / `_REL` | `1.0` / `0.10` | guard 颜色误差增加代价阈值 |
| `GB_CLIP_COST_PP` | `1.0` | guard 剪切百分比增加代价阈值（百分点） |
| `GB_DETAIL_COST_ABS` / `_REL` | `0.5` / `0.10` | guard 颜色细节损失代价阈值 |
| `GB_BANDING_COST_PP` | `1.0` | guard 颜色色带增加代价阈值（百分点） |

---

## 5. 测试夹具与覆盖

`tests/gamma/test_gamma.c` 为纯 C11 内存源测试（NV12 编码 + PPM/RGB24 参考），按 4 个 CTest 套件运行：

- `gamma.positive`：full/BT.601 与 limited/BT.709 改善、A==B 无变化（含 A==B 错误曲线）、盲提亮/盲拉对比/对称偏离不算改善、空间灰阶反转、输出剪切、色带/台阶化（主区与 guard）、色带改善、guard 色偏代价、guard 通道剪切代价、guard 细节与色带代价、guard 黑白剪切代价、无目标变化仅 guard 代价、guard 单像素无证据拦为 `UNVERIFIED`、额外 ROI 忽略、结果模块/指标域/理由冻结。
- `gamma.reference`：缺/无效/未打开参考、参考非 PPM、参考多帧、参考维度不符、参考 reset/read/EOF/帧校验失败、维度帧不一致、全平坦目标、仅 2 级目标、主区平坦但 guard 有颜色等退化参考。
- `gamma.stride`：紧/带 padding stride 等价性（padding 填 `0xFF` 检测越界读取）、A/B/参考不同 padding stride、右/下边界 ROI、单列主区 ROI、单行 guard ROI、多帧源 `start_frame` 跳过前序帧。
- `gamma.abnormal`：API 空指针、缺 manifest/臂源、开关未确认、源 info/reset/next 错误与 EOF、多帧/预热/越界/零帧序列、非 NV12 臂、命名 ROI 缺失/角色错误/越界/过小、非法帧视图、视图维度与源信息不一致、A/B range/matrix/dimensions/frame_count 不匹配、非法源信息。

---

## 6. 限制

- 结果只描述**输出域目标曲线符合度与 guard 副作用**；不能认证 RAW 内部 Gamma 模块、LUT、寄存器、标定或增益，也不能替代硬件线或设备闭环。
- 目标参考由外部提供且不得从 A/B 反推；缺失、无效、退化目标或证据不足一律 `UNVERIFIED`，不是默认通过。
- 本模块不修改清单 schema、公共头、报告字段或任何其他模块路径。
