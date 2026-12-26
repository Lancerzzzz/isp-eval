# contrast_brightness 目标参考评估器（`isp_eval_eval_contrast_brightness`）冻结分析定义

本文档冻结 `src/contrast_brightness` 中 `isp_eval_eval_contrast_brightness` 的输入约定、ROI 语义、指标定义、经验阈值、判定规则、防误判约束与测试夹具。
实现位于 `src/contrast_brightness/contrast_brightness.c`，测试位于 `tests/contrast_brightness/test_contrast_brightness.c`，构建目标为 `isp_eval_contrast_brightness` / `isp_eval_test_contrast_brightness`，CTest 名为 `contrast_brightness.positive`、`contrast_brightness.reference`、`contrast_brightness.stride`、`contrast_brightness.abnormal`。

本模块遵循 `docs/contract.md`（contract = 1 / manifest schema = 1）与 `docs/next.md` §2，只写入自己的独占路径 `src/contrast_brightness/**`、`tests/contrast_brightness/**`、`docs/contrast_brightness.md`。

**边界声明（重要）**：本模块是**输出域、目标参考驱动的单帧离线评估器**，不是 ISP，也不是 RAW 标定工具。它只读取同源单帧 NV12 的 A/B **输出**与 `valid=yes` 的 PPM 目标参考，比较 A/B 相对目标明暗/对比/明度映射的误差及 guard 副作用。它不读取 RAW/Bayer、不推断或认证内部对比度/亮度/明度模块、寄存器、标定表、增益或设备闭环；本文全部阈值均为**项目经验值，不是行业标准或真机画质验收门限**。`provenance` 由清单/报告区分，合成样本仅用于工具链路与判定规则自检。

---

## 1. 输入约定与前置校验

| 项 | 约定 |
|---|---|
| 模块与入口 | 清单 `module = contrast_brightness`；入口 `isp_eval_status isp_eval_eval_contrast_brightness(const isp_eval_eval_input *, isp_eval_module_result *, isp_eval_error *)`，结果 `module = ISP_EVAL_MODULE_CONTRAST_BRIGHTNESS` |
| A/B 格式 | 仅 NV12 8-bit（`ISP_EVAL_PIX_NV12`）；A/B 非 NV12 → 全部指标无效 + `UNVERIFIED`，原因 `unsupported_format:expected_nv12:got=<format token>` |
| 帧数 | 仅单计分帧：`frame_count == 1` 且 `warmup_frames == 0`；其他序列 → 全部指标无效 + `UNVERIFIED`，原因 `unsupported_sequence:frame_count=<n>:warmup_frames=<n>:requires_single_scoring_frame`。`start_frame` 可为任意合法绝对帧号，由 `pair_reader` 负责跳过前序帧 |
| 必需主区 ROI | 精确名称 `tone_steps` 且角色为 `primary`；缺失 → `missing_roi:tone_steps`；存在但角色错误 → `roi_role_invalid:tone_steps:expected_primary`；均全部指标无效 + `UNVERIFIED` |
| 必需 guard ROI | 精确名称 `detail_guard` 且角色为 `guard`；缺失 → `missing_roi:detail_guard`；角色错误 → `roi_role_invalid:detail_guard:expected_guard`；均全部指标无效 + `UNVERIFIED`。额外 ROI 忽略 |
| 必需目标参考 | `valid=yes` 且已打开的 `ref.full_color`：PPM P6 / RGB24 单帧、与臂帧同宽高。缺失/未打开/无效保留 `isp_eval_ref_available` 原因（`missing_reference:full_color`、`invalid_reference:full_color:<reason>`、`reference_not_opened:full_color`）→ `UNVERIFIED`。参考源不是 RGB24 单帧 → `unsupported_format:full_color_reference_must_be_ppm_single_frame`；维度不符 → `ab_mismatch:reference_dimensions_...`；重置/读取/帧校验失败 → `reference_reset_failed:...`、`reference_read_failed:...`、`invalid_reference_frame:...`、`ab_mismatch:reference_frame_...` |
| 数值域 | A/B 通过 core `isp_eval_frame_get_rgb8` 按各自声明的 `range/matrix` 转为 RGB8；参考为 RGB24。统一用全范围 luma `L = (299*R + 587*G + 114*B) / 1000`（0..255 code）比较；中性灰时 L 为精确整数 |
| 流式与内存 | 只通过 `isp_eval_pair_reader_next` 读一个计分帧；参考只 reset+next 一次；不保留帧视图、不修改/释放/关闭源、模块自身**零堆分配**、不使用 libm；只读取 ROI 内像素，所有访问按各帧 `stride[0]` / `stride[1]` 步进并忽略行 padding |
| 失败语义 | 比较无法成立（开关未确认、A/B 不匹配、源缺失/截断、序列越界、ROI 越界、缺必需 ROI、格式/序列不支持、参考无效/退化、帧视图不匹配）→ 返回 `ISP_EVAL_OK` + `UNVERIFIED` + 原因，并把全部 8 项指标写为无效、副作用 `unmeasured`、note `not_measured: <原因>`；仅 API 误用（`out/input == NULL`）与内部加指标失败返回非 OK 错误码 |

---

## 2. 指标总表（固定 8 项，ID/角色/方向/单位冻结）

| # | 指标 ID | role | direction | unit | 定义 |
|---|---|---|---|---|---|
| 1 | `cb_tone_mapping_mae` | `target` | `lower_is_better` | `Y code` | `tone_steps` 内逐像素平均绝对 luma 误差 `mean abs(L_out - L_target)`；主目标指标 |
| 2 | `cb_brightness_error` | `target` | `lower_is_better` | `Y code` | `abs(mean(L_out) - mean(L_target))`，明暗/亮度映射误差 |
| 3 | `cb_contrast_error` | `target` | `lower_is_better` | `Y code` | `abs(RMSdev(L_out) - RMSdev(L_target))`，其中 `RMSdev = sqrt(mean((L-meanL)^2))`，对比映射误差 |
| 4 | `cb_guard_detail_rms` | `side_effect` | `higher_is_better` | `Y code` | `detail_guard` 内水平+垂直相邻 luma 差平方均值的平方根（纹理/细节保留代理） |
| 5 | `cb_guard_luma_spread` | `side_effect` | `higher_is_better` | `Y code` | `detail_guard` 内 luma 相对均值的 RMS 偏差（黑白层次/动态范围保留代理） |
| 6 | `cb_guard_black_clip_pct` | `side_effect` | `lower_is_better` | `% pixels` | `detail_guard` 中输出 `L_out <= 4.0` 且目标 `L_target > 8.0` 的像素百分比（超出目标的黑位裁切） |
| 7 | `cb_guard_white_clip_pct` | `side_effect` | `lower_is_better` | `% pixels` | `detail_guard` 中输出 `L_out >= 251.0` 且目标 `L_target < 247.0` 的像素百分比（超出目标的高光裁切） |
| 8 | `cb_guard_color_error` | `side_effect` | `lower_is_better` | `code8` | `detail_guard` 内输出 RGB 相对目标参考 RGB 的平均逐通道绝对误差 `sum(abs(ΔR)+abs(ΔG)+abs(ΔB))/(3*N)`（色偏/颜色保护） |

所有有效指标值有限；无效指标必填 `invalid_reason`。`delta = b - a` 由 core 统一报告；CSV 不输出百分比列。

---

## 3. 证据检查与目标判定

### 3.1 目标参考证据（缺证据不得通过）

- `tone_steps` 像素数 `N < 4` → `insufficient_target_evidence:tone_steps_too_small`。
- 目标参考在 `tone_steps` 内必须是有效灰阶/明暗映射目标：四舍五入目标 luma 的不同码级数 `>= 3`、`max(L_target) - min(L_target) >= 16.0`、目标 luma `RMSdev >= 6.0`；否则 → `degenerate_reference:tone_steps_flat_or_low_range`。常数/退化目标、平坦主区目标均不得通过。
- 缺参考、`valid=no`、参考未打开、参考格式/尺寸/帧数错误、读取失败均按 §1 返回 `UNVERIFIED`。

### 3.2 目标判定（只看 3 项 `target` 指标）

对每项 lower-is-better 目标指标计算变化分类：

```
gain = a - b; loss = b - a;
improved: gain >= 0.5 且 (a > 0 时 gain/a >= 0.10)
worse:    loss >= 0.5 且 (a > 0 时 loss/a >= 0.10；a == 0 时按绝对差)
否则: no_change
```

- 任一目标指标 `worse` → `target_outcome = worse`（保守：不因单一指标改善掩盖另一目标映射退化）。
- 否则任一目标指标 `improved` → `target_outcome = improved`。
- 否则 → `target_outcome = no_significant_change`。

因为所有目标指标均为**相对目标参考的误差**，B 相对 A 单纯提亮、压暗、拉高或压低对比不会自动得分：只有误差确实向目标收敛才判改善；B 朝远离目标方向偏移（包括过冲提亮/过拉对比）判变差。A 与自身对照（A == B）所有 delta 为 0，必为 `no_significant_change`。

### 3.3 `detail_guard` 副作用与代价

guard 证据有效条件：像素数 `>= 4`、存在至少 1 条 ROI 内水平/垂直相邻边、且 A 侧 `detail_rms >= 0.5` 或 `luma_spread >= 1.0`。不满足 → 副作用 `UNMEASURED`（note `not_measured:insufficient_guard_evidence:detail_guard_requires_pixels>=4_and_texture_or_spread`）；目标若改善，core `finalize` 拦为 `UNVERIFIED` / `side_effect_not_measured`，不得判提升。

guard 证据有效时，以下任一成立判 `side_effect_status = cost`（note 以 `guard_cost:` 开头并列出触发项与实测值）：

| 触发 | 条件（项目经验阈值） |
|---|---|
| 细节损失 | `detail_a >= 0.5` 且 `detail_a - detail_b >= 0.5` 且相对损失 `>= 10%` |
| 层次压缩 | `spread_a >= 1.0` 且 `spread_a - spread_b >= 1.0` 且相对损失 `>= 10%` |
| 新增黑位裁切 | `black_clip_pct_b - black_clip_pct_a >= 1.0` 个百分点 |
| 新增高光裁切 | `white_clip_pct_b - white_clip_pct_a >= 1.0` 个百分点 |
| 色偏/颜色误差增加 | `color_error_b - color_error_a >= 1.0 code8` 且（`a == 0` 或相对增加 `>= 10%`） |

无触发则 `CLEAN`（note 以 `guard_clean:` 开头）。目标无变化而 guard 出现代价时，core `finalize` 判 `worse`（`side_effect_cost_without_target_improvement`）。

---

## 4. 经验阈值（项目冻结值，不是行业标准）

以下常量冻结于 `src/contrast_brightness/contrast_brightness.c` 顶部；调整必须同步修改本文件与 `tests/contrast_brightness/` 断言。

| 常量 | 值 | 单位/含义 |
|---|---|---|
| `CB_TARGET_MIN_ABS_DELTA` / `CB_TARGET_MIN_REL_DELTA` | `0.5` / `0.10` | 目标误差显著性最小绝对/相对变化 |
| `CB_PRIMARY_MIN_PIXELS` | `4` | `tone_steps` 最少像素数 |
| `CB_TARGET_MIN_RANGE` / `_CONTRAST` / `_LEVELS` | `16.0` / `6.0` / `3` | 目标映射最小 luma 极差、RMS 对比度、不同码级数 |
| `CB_GUARD_MIN_PIXELS` / `_MIN_DETAIL` / `_MIN_SPREAD` | `4` / `0.5` / `1.0` | guard 最小像素数及 A 侧纹理/层次证据门槛 |
| `CB_CLIP_LUMA_LOW` / `_HIGH` | `4.0` / `251.0` | 输出近黑/近白裁切判定 |
| `CB_CLIP_TARGET_LOW` / `_HIGH` | `8.0` / `247.0` | 目标未裁切判定裕量 |
| `CB_DETAIL_COST_ABS` / `_REL` | `0.5` / `0.10` | guard 细节损失代价阈值 |
| `CB_SPREAD_COST_ABS` / `_REL` | `1.0` / `0.10` | guard 层次压缩代价阈值 |
| `CB_CLIP_COST_PP` | `1.0` | guard 裁切像素百分比增加代价阈值（百分点） |
| `CB_COLOR_ERROR_COST_ABS` / `_REL` | `1.0` / `0.10` | guard 颜色误差增加代价阈值 |

---

## 5. 测试夹具与覆盖

`tests/contrast_brightness/test_contrast_brightness.c` 为纯 C11 内存源测试（NV12 编码 + PPM/RGB24 参考），按 4 个 CTest 套件运行：

- `contrast_brightness.positive`：full/BT.601 与 limited/BT.709 改善、A==B 无变化（含 A==B 偏离目标）、盲提亮/盲拉对比/过冲反向、对称偏离不算改善、guard 细节与层次代价、guard 黑白裁切代价、guard 色偏代价、无目标变化仅 guard 代价、guard 无纹理证据拦为 `UNVERIFIED`、额外 ROI 忽略、结果模块/指标域/理由冻结。
- `contrast_brightness.reference`：缺/无效/未打开参考、参考非 PPM、参考多帧、参考维度不符、参考 reset/read/EOF/帧校验失败、维度帧不一致、全平坦目标、仅 2 级目标、主区平坦但 guard 有纹理等退化参考。
- `contrast_brightness.stride`：紧/带 padding stride 等价性（padding 填 `0xFF` 检测越界读取）、A/B/参考不同 padding stride、右/下边界 ROI、单列主区 ROI、单列 guard ROI、多帧源 `start_frame` 跳过前序帧。
- `contrast_brightness.abnormal`：API 空指针、缺 manifest/臂源、开关未确认、源 info/reset/next 错误与 EOF、多帧/预热/越界/零帧序列、非 NV12 臂、命名 ROI 缺失/角色错误/越界/过小、非法帧视图、视图维度与源信息不一致、A/B range/matrix/dimensions/frame_count 不匹配、非法源信息。

---

## 6. 限制

- 结果只描述**输出域目标符合度与 guard 副作用**；不能认证 RAW 内部对比度/亮度/Gamma 模块、寄存器、标定或增益，也不能替代硬件线。
- 目标参考由外部提供且不得从 A/B 反推；缺失、无效、退化目标或证据不足一律 `UNVERIFIED`，不是默认通过。
- 本模块不修改清单 schema、公共头、报告字段或任何其他模块路径。
