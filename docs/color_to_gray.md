# color_to_gray 评估器（`isp_eval_eval_color_to_gray`）冻结分析定义

本文档冻结 `src/color_to_gray` 中 `isp_eval_eval_color_to_gray` 的输入约定、目标证据规则、ROI 语义、指标定义、单位、经验阈值、防误判护栏与限制。实现位于 `src/color_to_gray/color_to_gray.c`，测试位于 `tests/color_to_gray/test_color_to_gray.c`，构建目标 `isp_eval_color_to_gray` / `isp_eval_test_color_to_gray`，CTest 名 `color_to_gray.analysis`。本模块只写入独占路径 `src/color_to_gray/**`、`tests/color_to_gray/**`、`docs/color_to_gray.md`。

> 所有阈值均为**项目内部经验值，不是行业标准或真机验收门限**。本模块是**输出域评估器，不是 ISP**：只读取同源单帧 NV12 输出的 A/B 码值与既有 `ref.full_color` PPM 目标中性灰参考，不认证 RAW 内部彩转灰算法、寄存器或标定；合成结果仅用于工具链路自检，不代表真机画质。

---

## 1. 输入范围与前置条件

| 项 | 约定 |
|---|---|
| 入口函数 | `isp_eval_status isp_eval_eval_color_to_gray(const isp_eval_eval_input *input, isp_eval_module_result *out, isp_eval_error *err)`，结果 `module = ISP_EVAL_MODULE_COLOR_TO_GRAY`（清单 token `color_to_gray`） |
| 格式 | 仅 NV12 8-bit（`ISP_EVAL_PIX_NV12`）；非 NV12 → 全部指标无效 + `UNVERIFIED`，原因 `unsupported_format:expected_nv12:got_a=<format>:got_b=<format>` |
| 帧数 | 仅单计分帧：`manifest->frame_count == 1`，否则 `unsupported_frame_count:expected_1:got=<n>` → 全部指标无效 + `UNVERIFIED`。支持 `warmup_frames >= 0`：预热对跳过并校验帧序，只评估唯一计分帧（最低要求 `warmup_frames = 0`） |
| 必需主 ROI | 精确名称 `color_bars` 且 `role = primary`。缺失 → `missing_roi:color_bars`；角色错误 → `roi_role_invalid:color_bars:expected_primary`；像素数 `< 4` → `roi_too_small:color_bars:min_4_pixels`；越界 → `invalid_roi:...` |
| 必需保护 ROI | 精确名称 `gray_steps` 且 `role = guard`。缺失/角色错误/过小/越界 → 全部指标无效 + `UNVERIFIED`（原因 `missing_roi:gray_steps`、`roi_role_invalid:gray_steps:expected_guard`、`roi_too_small:...`、`invalid_roi:...`）；`width < 2 && height < 2` 无法形成相邻灰阶对 → `roi_too_small:gray_steps:requires_adjacent_step_pairs`。**缺保护 ROI 不允许判 `improved`、`no_significant_change` 或 `clean`** |
| 必需目标参考 | 必须有 `valid = yes` 且已打开的 `ref.full_color`：PPM 单帧（`RGB24`, `frame_count = 1`）、与 A/B 臂同宽高。缺失/无效/未打开沿用共享原因：`missing_reference:full_color` / `invalid_reference:full_color:<reason>` / `reference_not_opened:full_color`；格式或帧数不符 → `unsupported_reference:full_color:expected_ppm_single_frame:...`；尺寸不符 → `ab_mismatch:reference_dimensions:...`；读取/帧校验失败 → `reference_read_failed:...` / `invalid_reference_frame:...` / `ab_mismatch:reference_frame:...` |
| 目标内容证据 | 目标必须为中性灰输出图且非退化：全图目标 luma 范围 `max-min >= 8.0 code8`（否则 `reference_degenerate:full_color:flat_target:...`）；全图 RGB 通道展宽均值 `<= 2.0 code8` 且最大 `<= 16.0 code8`（否则 `invalid_reference:full_color:target_not_neutral:...`）；guard 目标 luma 范围 `>= 8.0 code8`（否则 `guard_evidence_missing:gray_steps:flat_target:...`）；guard 目标相邻 luma 梯度 RMS `>= 0.25 code8/px`（否则 `guard_evidence_missing:gray_steps:insufficient_target_step_detail:...`） |
| 数值域与色彩换算 | 臂帧统一通过共享冻结接口 `isp_eval_frame_to_rgb8()` 按帧自带声明 `range`/`matrix`（limited/full、bt601/bt709）转换为 RGB8；目标 PPM 为 full-range RGB8。**不做自由量程归一化、不猜测或重写矩阵、不做自动增益/白平衡/曝光拟合**。帧视图的 `range`/`matrix` 必须与源信息声明一致（否则 `frame_metadata_mismatch:...` → `UNVERIFIED`），A/B 的 `format/width/height/frame_count/range/matrix` 由 pair reader 校验一致 |
| 流式约束 | 只通过 `isp_eval_pair_reader_next` 读取计分帧；一次分配不超过最大 ROI 面积 ×3 字节的转换缓冲并在所有路径释放；不保留帧视图、不修改/释放源或像素、不关闭源；按各帧 `stride_y/stride_uv` 转换 ROI，行 padding 不参与统计 |
| 失败语义 | 比较无法成立（开关未确认、A/B 不匹配、帧元数据错位、序列越界/缺帧、ROI 缺失/越界/过小、非 NV12、多帧、参考缺失/无效/内容退化、读取/转换失败）→ `ISP_EVAL_OK` + `UNVERIFIED` + 明确原因；全部 11 项指标无效且带同一原因，副作用 `UNMEASURED`，note `not_measured: <原因>`；仅 API 误用（`out/input == NULL`）与内存/内部故障返回非 OK 错误码 |

ROI 名称 `color_bars` / `gray_steps` 与角色按契约固定；额外 ROI 被忽略。

---

## 2. 指标总表（固定 11 项，ID / role / direction / unit 冻结）

通用定义：`out_rgb` 为臂帧经共享换算的 RGB8；`ref_rgb` 为目标 PPM 的 RGB8；`luma = 0.299R + 0.587G + 0.114B`（code8）；`spread = max(R,G,B) - min(R,G,B)`（中性灰为 0）。

| # | 指标 ID | role | direction | unit | 定义 |
|---|---|---|---|---|---|
| 1 | `target_gray_error` | `target` | `lower_is_better` | `code8` | 主 ROI `color_bars` 内像素 RGB MAE 对目标均值：`(1/N)Σ(|ΔR|+|ΔG|+|ΔB|)/3`；唯一 `TARGET` 指标 |
| 2 | `primary_chroma_residual` | `side_effect` | `lower_is_better` | `code8` | 主 ROI 输出平均通道展宽 `(1/N)Σ spread`（去色后中性度诊断） |
| 3 | `primary_luma_error` | `side_effect` | `lower_is_better` | `code8` | 主 ROI 输出 luma 与目标 luma 的平均绝对误差（亮度/灰阶目标偏差） |
| 4 | `primary_mean_luma` | `side_effect` | `none` | `code8` | 主 ROI 输出平均 luma（信息向，识别整体压暗/提亮） |
| 5 | `primary_clip_pct` | `side_effect` | `lower_is_better` | `% pixels` | 主 ROI 相对目标的“非预期截断”像素百分比（§3.3） |
| 6 | `guard_target_error` | `side_effect` | `lower_is_better` | `code8` | 保护 ROI `gray_steps` 全像素 RGB MAE 对目标 |
| 7 | `guard_luma_error` | `side_effect` | `lower_is_better` | `code8` | 保护 ROI 输出 luma 对目标 luma 的平均绝对误差（灰阶层次/亮度保护） |
| 8 | `guard_step_detail` | `side_effect` | `higher_is_better` | `code8/px` | 保护 ROI 内水平+垂直相邻 luma 差的 RMS `sqrt(ΣΔY²/边数)`（灰阶台阶层次保留） |
| 9 | `guard_clip_pct` | `side_effect` | `lower_is_better` | `% pixels` | 保护 ROI 相对目标的非预期截断像素百分比 |
| 10 | `guard_chroma_residual` | `side_effect` | `lower_is_better` | `code8` | 保护 ROI 输出平均通道展宽（灰阶偏色/残留彩色） |
| 11 | `guard_mean_luma` | `side_effect` | `none` | `code8` | 保护 ROI 输出平均 luma（信息向） |

`code8` = 8-bit 0..255 码值差；`code8/px` = 每像素步长的码值梯度；`% pixels` = 0..100 像素百分比。所有有效指标为有限 `double`；`delta = b - a` 由 core/报告统一生成，CSV 不输出百分比列。

---

## 3. 冻结算法

### 3.1 目标与 ROI 证据

1. 读取 `ref.full_color` 源信息与唯一帧：必须是 `RGB24`/单帧/与臂帧同宽高，帧校验通过；目标按 RGB24 原样读取。
2. 全图统计目标 luma 最小/最大值与 RGB 展宽；再统计 `gray_steps` 目标 luma 最小/最大值与相邻 luma 梯度 RMS（只用 ROI 内像素与 ROI 内相邻对）。按 §1 证据门槛拒绝平坦/非中性/无灰阶目标。
3. `color_bars`/`gray_steps` 尺寸与边界按源信息宽高校验；guard 必须有至少一侧 `>= 2` 以形成相邻对。

### 3.2 像素统计

对 A/B 各臂分别用 `isp_eval_frame_to_rgb8()` 将两个 ROI 转为 RGB8 缓冲（按各自 stride 读取，padding 不读取），逐像素对目标计算：

- RGB MAE、输出 `spread`、`|luma_out - luma_target|`、输出 luma、相对目标非预期截断计数；
- guard ROI 额外计算 ROI 内水平与垂直相邻 luma 差平方和与边数，得到 `guard_step_detail`。

### 3.3 非预期截断定义

像素任一通道满足以下条件即记一次非预期截断：

- 输出通道 `<= 0`（四舍五入后为 0）且目标通道 `> 4.0`（目标不是黑而输出被压黑）；
- 输出通道 `>= 255` 且目标通道 `< 251.0`（目标不是白而输出被拉白）。

因此目标本身的黑/白端点匹配不会被误记为截断；只有相对目标“剪掉”才有代价。

### 3.4 目标变化判定

令 `E_A/E_B` 为 `target_gray_error`（越低越好）：

```
threshold = max(0.5 code8, 0.05 * E_A)
if E_A - E_B >= threshold: base_outcome = IMPROVED
elif E_B - E_A >= threshold: base_outcome = WORSE
else: base_outcome = NO_SIGNIFICANT_CHANGE
```

A 与 B 完全相同 → 全部指标 A/B 值相同、delta=0、`NO_SIGNIFICANT_CHANGE`。

---

## 4. 副作用代价、防误判与结果生成

### 4.1 代价（`side_effect_status = COST`）触发条件（均相对 A 的变化，且需方向为正）

| 代价项 | 触发条件（项目经验阈值） |
|---|---|
| `guard_target_error_increase` | `guard_target_error` 增加 `>= max(0.5, 0.05*A)` |
| `guard_luma_error_increase` | `guard_luma_error` 增加 `>= max(0.5, 0.05*A)` |
| `guard_step_detail_loss` | A 侧 detail `>= 0.25` 且相对 A 损失 `>= max(0.25, 0.10*A)`，且相对**目标** detail 也损失 `>= max(0.25, 0.10*target_detail)`（防止 A 本身噪声/较高对比掩盖、而 B 精确匹配目标却被误罚） |
| `guard_clip_increase_pp` | `guard_clip_pct` 相对 A 增加 `>= 1.0` 百分点 |
| `primary_clip_increase_pp` | `primary_clip_pct` 相对 A 增加 `>= 1.0` 百分点 |
| `guard_chroma_cast_increase` | `guard_chroma_residual` 增加 `>= max(1.5, 0.10*A)` |

任一触发 → side effect `COST`，note 以 `side_effect_cost:` 开头列出各项增量/损失；否则 `CLEAN`，note 以 `gray_steps_preserved:` 开头列出 `guard_target_error`、`guard_luma_error`、`guard_step_detail`、`guard_clip_pct`、`guard_chroma_residual`。

### 4.2 反误判（即使基础目标误差下降也不给干净改善）

基础 `target_outcome == IMPROVED` 时额外检查：

1. **中性灰达标**：`primary_chroma_residual(B) <= target_primary_chroma_residual + 4.0 code8`（目标主区平均展宽 + 容差）。若 B 仅靠提亮/压暗/剪切让 RGB MAE 下降但输出仍明显带色（残留展宽 > 目标+4）→ `set_unverified("anti_misjudgment:chroma_not_neutralized")`。
2. **亮度不退化**：`primary_luma_error(B)` 相对 A 的增加不得达到 `max(0.5, 0.05*A)`；否则 `set_unverified("anti_misjudgment:luma_error_regression")`。

反误判裁定把 `target_outcome` 置 `INCONCLUSIVE`，最终 `verdict = UNVERIFIED` 且保留 `anti_misjudgment:...` 原因（副作用状态保留已测的 `CLEAN/COST`）。

其余组合完全交给 core `isp_eval_module_result_finalize`：目标改善 + 代价 → `improved_with_cost`；目标无变化 + 代价 → `worse`（`side_effect_cost_without_target_improvement`）；目标改善 + 无代价 → `improved`；目标变差 → `worse`；无效目标最终 `UNVERIFIED`。

**防误判说明**：

- 盲去色（如整区置固定灰/平均灰）若不符合目标灰阶，主区目标误差不会有效下降，guard 灰阶误差/层次损失触发 `COST`，不会判干净 `improved`；
- 剪切（压黑/拉白或被 limited/full 错解剪掉）由相对目标的非预期截断与端点/层次误差捕捉；
- 单纯拉亮或压暗（保留色度、仅改 Y）使 RGB MAE 表面下降时，残留色度高于目标容差触发 `anti_misjudgment:chroma_not_neutralized`；若亮度误差反向恶化触发 `anti_misjudgment:luma_error_regression`；
- 丢灰阶层次由 `guard_step_detail_loss` / guard 亮度误差捕捉。

---

## 5. 阈值清单（项目经验值，不是标准）

常量冻结于 `src/color_to_gray/color_to_gray.c` 顶部：

| 常量 | 值 | 单位 | 用途 |
|---|---|---|---|
| `C2G_MIN_ROI_PIXELS` | `4` | pixel | `color_bars`/`gray_steps` 最小像素数 |
| `C2G_TARGET_MIN_LUMA_RANGE` | `8.0` | code8 | 目标全图最小 luma 动态范围（防平坦退化） |
| `C2G_TARGET_NEUTRAL_MEAN_MAX` | `2.0` | code8 | 目标平均 RGB 展宽上限（要求中性灰目标） |
| `C2G_TARGET_NEUTRAL_MAX_SPREAD` | `16.0` | code8 | 目标单像素最大 RGB 展宽上限 |
| `C2G_GUARD_TARGET_MIN_RANGE` | `8.0` | code8 | `gray_steps` 目标最小 luma 范围（灰阶层次证据） |
| `C2G_GUARD_TARGET_MIN_DETAIL` | `0.25` | code8/px | `gray_steps` 目标最小相邻 luma 梯度 RMS |
| `C2G_TARGET_ABS_MIN` | `0.5` | code8 | 目标显著变化最小绝对差 |
| `C2G_TARGET_REL_MIN` | `0.05` | ratio | 目标显著变化最小相对差（5%） |
| `C2G_GUARD_ERROR_ABS` / `_REL` | `0.5` / `0.05` | code8 / ratio | guard 目标误差与 luma 误差代价门限 |
| `C2G_LUMA_REGRESSION_ABS` / `_REL` | `0.5` / `0.05` | code8 / ratio | 主区 luma 误差退化反误判门限 |
| `C2G_CHROMA_NEUTRAL_TOL` | `4.0` | code8 | 输出主区平均展宽相对目标容差（中性灰达标） |
| `C2G_GUARD_DETAIL_LOSS_ABS` / `_REL` | `0.25` / `0.10` | code8/px / ratio | guard 灰阶层次损失门限 |
| `C2G_CLIP_TARGET_MARGIN` | `4.0` | code8 | 相对目标非预期截断的目标安全边距 |
| `C2G_CLIP_INCREASE_PP` | `1.0` | 百分点 | 截断像素占比增加代价门限 |
| `C2G_CAST_INCREASE_ABS` / `_REL` | `1.5` / `0.10` | code8 / ratio | guard 残留彩色/偏色增加代价门限 |

---

## 6. 限制与边界

1. **仅输出域**：只评估 NV12 输出与目标中性灰 PPM 的 RGB8 差异，不能认证 RAW 内部彩转灰权重/矩阵、寄存器、增益或标定；也不能区分算法缺陷与外部 ISP 其它模块造成的输出差异。
2. **目标参考独立且显式**：目标必须由清单 `ref.full_color` 提供并显式 `valid = yes`；不从 A/B 反推目标、不接受空白默认值。目标须中性、非平坦并在 guard 含可辨灰阶；否则 `UNVERIFIED`（不把缺证据当通过）。若目标恰好等于 B 输出，属于理想匹配（`target_gray_error(B)=0`），允许并判 `improved`（若 A 误差更大且 guard 无代价）；若 A 已等于目标，则 B 无法改善，按实际误差差判 `no_significant_change` 或 `worse`。
3. **声明元数据解释**：limited/full 与 bt601/bt709 完全由帧/源声明经既有共享换算解释，不做自由归一化或矩阵猜配；源信息与帧视图元数据不一致或 A/B 声明不一致均 `UNVERIFIED`。
4. **ROI 内容假设**：`color_bars` 应含彩条/彩色块；`gray_steps` 应含可辨中性灰阶（目标范围 ≥8 且相邻梯度 ≥0.25）。若 A 本身已与目标完全一致，或 B 仅部分去色但仍残留明显彩度（>目标+4 code8），模块分别按无变化/反误判诚实报告，不夸大改善。
5. **阈值经验性**：所有阈值均为项目自检经验值，真机素材需按实际编码与场景重新标定并同步实现/文档/测试；不按结果挑帧、不使用占位常数或硬编码成功。

---

## 7. 测试覆盖与自测

`tests/color_to_gray/test_color_to_gray.c` 只使用内存 NV12/RGB24 源，不依赖 `src/io`、不写文件，覆盖：

- **改善**：32×16 limited BT.709，`color_bars` 彩条 → 目标中性灰、`gray_steps` 灰阶层次；B 精确匹配目标 → `improved`/`clean`，校验 11 项指标角色/方向/单位、全部有效且 `target_gray_error` 由 >40 降至 0；
- **无变化**：A=B 相同彩条 → `no_significant_change`/`clean`，所有指标 A/B 相等、delta=0；**反向**：A=目标、B=彩条 → `worse`；
- **代价**：主区改善但 guard 被压黑（非预期截断、`guard_clip_increase_pp`）→ `improved_with_cost`/`cost`；guard 被压平为固定灰（`guard_step_detail_loss`）→ `improved_with_cost`/`cost`；
- **防误判**：盲去色为固定灰（主区 RGB MAE 表面下降、guard 破坏且主区 luma 误差相对 A 退化）→ `anti_misjudgment:luma_error_regression`/`unverified`（guard 代价同时记录），绝不判干净改善；单纯拉亮（保留色度、仅升 Y）导致主区误差表面下降但残留彩度仍高 → `anti_misjudgment:chroma_not_neutralized`/`unverified`；去色后亮度偏离目标（luma 误差退化）→ `anti_misjudgment:luma_error_regression`/`unverified`；
- **参考失效/证据不足**：缺参考、`valid=no`、未打开、参考格式/帧数/尺寸不符、读取失败、参考帧无效/维度不符、平坦目标、非中性目标、guard 目标平坦、guard 目标浅斜坡细节不足 → 全部 11 项无效 + `UNVERIFIED` + 原因为共享或明确前缀；
- **错位/ROI/API**：`switch_confirmed=no`、A/B range/matrix/尺寸不匹配、多帧、非 NV12、缺/错名/错角色 ROI、ROI 过小、ROI 越界、帧视图与源信息尺寸/元数据错位、源帧不足、缺 arm_a、`out/input == NULL`；
- **边界与 stride**：紧凑 stride 与 A(44/40)/B(40/36) padded stride + 不同哨兵 padding（0xFF/0x00）全部指标逐项一致（`1e-12`）；右下角边界 ROI、奇数原点/尺寸 ROI；最小 2×2（4 像素）ROI；`warmup_frames=1` 垃圾预热帧被跳过且计分结果一致；
- **声明量程/矩阵与共享换算**：A/B 帧必须与源信息 range/matrix 一致，否则 `frame_metadata_mismatch`；测试以 limited BT.709 夹具验证共享 `isp_eval_frame_to_rgb8` 换算与目标精确匹配。

**全量验收**：干净构建（`scripts/build.ps1 -Clean`）零告警，CTest 168/168 通过、0 skipped；直接运行 `isp_eval_test_color_to_gray` 输出 `color_to_gray test: 1135 checks passed`；`tests/qa_render` 已覆盖 27 个正常例与 94 个负例的真实 CLI 验收。

---

## 8. 样本与 QA 建议

1. **正例**：`color_bars` 主区为 saturated 彩条（红/绿/蓝/黄等），`gray_steps` guard 为多级中性灰阶（含明暗层次）；A 为未去色彩条输出，B 为按目标正确转换的中性灰输出；`ref.full_color` 为目标中性灰 PPM，与臂帧同宽高，`valid = yes`；期望 `improved`/`clean` 且 `target_gray_error` 明显下降。
2. **反例**：A=A 无变化；盲去色（固定灰/平均灰）与压暗；单纯提亮；guard 灰阶压平/过曝压黑/偏色；多帧；缺/错名/错角色 ROI；缺参考、`valid=no`、参考尺寸/格式不符、平坦或带色目标；全部应不判干净 `improved` 且给出明确原因。
3. 真机数据另行采集同源 OFF/ON 输出与独立目标参考；当前所有验证仅为合成自检与单元测试，不代表真实 ISP 或真机画质。
