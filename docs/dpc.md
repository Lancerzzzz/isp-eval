# DPC 输出症状评估器（`isp_eval_eval_dpc`）冻结分析定义

本文档冻结 `src/dpc` 中 `isp_eval_eval_dpc` 的输入前提、A 固定靶点掩码、指标公式、经验阈值、判定规则、受限场景与测试覆盖。实现位于 `src/dpc/dpc.c`，测试位于 `tests/dpc/test_dpc.c`，CMake 目标 `isp_eval_dpc` / `isp_eval_test_dpc`，CTest 名 `dpc.analysis`。

定位：**离线、单帧、同源 NV12 的输出症状评估器**。它不实现 ISP、不读取 RAW/Bayer、不推断传感器永久坏点、不估计 RAW 真值修复率；只比较同一源帧经 A 臂（OFF/基线）与 B 臂（ON/候选）后的 Y 输出在已知靶区内的异常亮暗点和小簇残留变化，并检查 guard 真实细节是否被误杀。

公共契约以 `docs/contract.md` 与 `include/isp_eval/*.h` 为准。本文档只冻结本模块自身约定；所有阈值均为**项目经验值，不是行业标准或通用画质门限**。本路只写 `src/dpc/**`、`tests/dpc/**`、`docs/dpc.md`；新增公共枚举/声明、CLI、顶层构建挂载由集成人统一完成，本路不改公共头或顶层文件。

---

## 1. 输入范围、ROI 约定与失败语义

| 项 | 约定 |
|---|---|
| 模块/求值器 | `isp_eval_eval_dpc(const isp_eval_eval_input *, isp_eval_module_result *, isp_eval_error *)`；结果 `module = ISP_EVAL_MODULE_DPC`（枚举值由公共头唯一指定，本路不假设数值；当前冻结公共接口 `9dfd40c` 指定为 `10`，实现与测试不依赖该具体数值） |
| 格式 | 仅 NV12 8-bit（`ISP_EVAL_PIX_NV12`）。非 NV12 → `UNVERIFIED`，原因 `unsupported_format:expected_nv12:got=<format>` |
| 帧数 | 仅单帧：`manifest->frame_count == 1` 且 `manifest->warmup_frames == 0`；否则 `UNVERIFIED`，原因 `unsupported_sequence:dpc requires frame_count=1 (got=<n>)` 或 `unsupported_sequence:dpc requires warmup_frames=0 (got=<n>)`。`start_frame` 可为源内任意合法绝对帧索引，由 pair reader 精确定位 |
| 必需 ROI | ≥1 个 `primary`，应选**近均匀背景中已知含异常亮暗点/小簇的区域**，且异常像素占 primary 总像素数少于一半（背景中位数无偏假设）；由 `isp_eval_pair_reader_open` 统一校验存在性/边界/格式，缺失或越界转 `UNVERIFIED` 并保留 `err.message` |
| 副作用 ROI | ≥1 个 `guard`，应含**真实细线/边缘与真实亮点**，且这些真实细节相对 guard 背景占少数（中位数代表背景）。缺失或测不到有效细节时副作用必须为 `UNMEASURED`（不得假报 clean），目标改善时由 core `finalize` 拦为 `unverified`（`side_effect_not_measured`） |
| 必需参考 | 无（不依赖 `ref.*`） |
| 分析域 | **仅 Y 亮度原始 8-bit 码值（0..255）**；不按 `range` 展开、不做 RGB 转换、不读 UV。A/B 的 `format/width/height/frame_count/range/matrix` 由 pair reader 校验一致；**A/B 可各自拥有不同的 `stride_y/stride_uv`**，实现始终分别使用 `frame.a.stride[0]` 与 `frame.b.stride[0]`，不读取行填充或 ROI 外像素 |
| 流式约束 | 只通过 `isp_eval_pair_reader_next` 读取计分帧；不修改/释放源或像素、不关闭源、不保留帧视图。单帧求值只在当前回调内读取 A/B 视图并算出标量 |
| 失败语义 | 比较无法成立（开关未确认、A/B 不匹配、序列越界、ROI 缺失/越界、无帧、不支持格式、多帧/预热、读取错误）→ 返回 `ISP_EVAL_OK` + `UNVERIFIED` + 明确原因；所有指标置无效，副作用 `UNMEASURED`，note 为 `not_measured: <reason>`。仅 API 误用（`out == NULL` / `input == NULL`）返回 `ISP_EVAL_ERR_INVALID_ARG`；布局溢出或分配失败返回 `ISP_EVAL_ERR_NO_MEMORY` 并把结果置为全指标无效的 `UNVERIFIED` |

### 1.1 检查顺序与原因优先级

1. `out == NULL` → `INVALID_ARG`；初始化结果后 `input == NULL` → `INVALID_ARG`。指标追加失败 → `INTERNAL`。
2. `isp_eval_pair_reader_open`：原样保留 `missing_manifest`、`missing_source:arm_a|arm_b`、`switch_not_confirmed`、`ab_mismatch: ...`、`sequence_invalid: ...`、`sequence_out_of_range: ...`、`missing_roi`、`invalid_roi: ...`、`missing_primary_roi` 等错误文本。
3. A 臂源信息读取失败原样保留；格式非 NV12 → `unsupported_format:expected_nv12:got=<format>`。
4. `frame_count != 1` / `warmup_frames != 0` → `unsupported_sequence:dpc requires frame_count=1 (got=<n>)` / `unsupported_sequence:dpc requires warmup_frames=0 (got=<n>)`。
5. 布局溢出或 primary 为空 → 硬错误 `ISP_EVAL_ERR_NO_MEMORY`（`roi_layout_invalid_or_overflow`）；掩码缓冲分配失败 → 硬错误 `ISP_EVAL_ERR_NO_MEMORY`（`no_memory:failed to allocate dpc mask buffers`）。
6. 读取计分帧：pair reader 错误原样保留（如 `source_eof_before_expected_frame: ...`）；预热帧意外出现或 `frame_index != start_frame` → `sequence_order_invalid: ...`；帧视图格式/宽高与源信息不符 → `frame_view_mismatch: ...`；未恰好消费 1 个计分帧 → `insufficient_scoring_frames:got=<n> expected=1`。
7. A 侧 primary 未发现任何满足触发条件的异常亮暗点或小簇 → 全部指标无效为 `no_defect_trigger`，副作用 `UNMEASURED`，`verdict_reason = no_defect_trigger`（绝不把“B 看起来更平”判成改善）。

---

## 2. A 固定靶点掩码（两臂公平）

掩码**只由 A 臂的 primary ROI 决定**，在查看 B 之前固定；B 不参与异常检测、不重新定义位置，两臂使用完全相同的像素集合、相同的像素权重和相同的 ROI/像素顺序。这保证部分修复、B 引入新位置伪影或 B 局部平滑都不会偷偷改变靶点集合。

1. 对每个 primary ROI 分别计算 A、B 的 Y **下中位数**（256-bin 直方图，累计计数首次达到 `(n+1)/2` 的码值）作为该臂背景 `bg_A` / `bg_B`。`bg` 以 `double` 保存。
2. 仅用 A：计算 `d(p) = Y_A(p) - bg_A`：
   - `d >= 12.0` → 亮候选（polarity = bright）；
   - `d <= -12.0` → 暗候选（polarity = dark）；
   - 其余 → 非候选。
3. 在**同一 primary ROI 内**对候选像素做 8 邻域、同极性连通域标记（不跨 ROI、不把相邻亮/暗像素合并）：
   - 连通域面积 `== 1` → **孤立点**（亮点或暗点）；
   - 面积 `2..64` 且外接框宽、高均 `<= 8` → **小簇**（亮/暗簇合并为 cluster 类）；
   - 面积 `> 64` 或外接框任一方向 `> 8` → 忽略（不算点、不算小簇；若 A 只有此类大块异常，则不触发）。
4. 固定标签数组（0 非靶点 / 1 亮点 / 2 暗点 / 3 小簇）用于两臂残差统计；标签 255 仅为内部已访问的大连通域标记，不参与统计。
5. 残差定义：对固定靶点像素 `p`，各自相对**本臂本 ROI 背景**计算绝对偏差：
   - `r_A(p) = |Y_A(p) - bg_A(ROI)|`
   - `r_B(p) = |Y_B(p) - bg_B(ROI)|`
   使用绝对偏差可同时惩罚**修正不足**与**过修正到反极性**；两臂各用自己的背景中位数避免把全图亮度漂移误算成残差变化（亮度漂移另由副作用检查捕获）。

同一 ROI 内背景中位数不做空间插值；多个 primary ROI 之间独立求背景与连通域，只在得到各自均值后按像素数池化目标指标。重叠 ROI 按 manifest 顺序分别统计（与 3DNR/其他模块一致的逐 ROI 累加约定）。

---

## 3. 指标定义（固定 7 项）

单位 `Y code` 为原始 8-bit Y 码值域单位（0..255，未做 limited→full 展开）；所有有效指标为有限 `double`，无效指标必须给出 `invalid_reason`。`delta = b - a` 由 core 统一计算，CSV 不输出百分比。

| # | 指标 ID | role | direction | unit | 定义（固定 A 掩码） | 有效性 |
|---|---|---|---|---|---|---|
| 1 | `bright_point_residual` | `target` | `lower_is_better` | `Y code` | A 判定为孤立亮点的像素集合上，A 臂 `mean(r_A)` 与 B 臂 `mean(r_B)` | 存在任一 A 异常触发时有效；若该子类无像素则 `A=B=0.0`（有效，空集）；全无触发时无效 `no_defect_trigger` |
| 2 | `dark_point_residual` | `target` | `lower_is_better` | `Y code` | A 判定为孤立暗点的像素集合上，A 臂 `mean(r_A)` 与 B 臂 `mean(r_B)` | 同上 |
| 3 | `cluster_residual` | `target` | `lower_is_better` | `Y code` | A 判定为小簇的全部像素（亮/暗簇合并）上，A 臂 `mean(r_A)` 与 B 臂 `mean(r_B)` | 同上 |
| 4 | `primary_background_luma` | `side_effect` | `none` | `Y code` | 所有 primary ROI 的 A/B 背景下中位数按 ROI 面积加权平均 `Σ(area·bg_roi)/Σarea` | 异常触发后恒有效；用于全图压暗/提亮防误判 |
| 5 | `guard_detail_gradient` | `side_effect` | `higher_is_better` | `Y code` | 所有 guard ROI 原始帧水平+垂直邻接差的均方根（RMS neighbour gradient，A/B 各值），按可用边数池化：`sqrt(Σ_roi(dx^2+dy^2)/Σ_roi((w-1)h+w(h-1)))` | guard 存在且 `guard_detail_gradient(A) >= 2.0`（且边数>0）；否则无效 `no_valid_guard_detail` |
| 6 | `guard_bright_peak_contrast` | `side_effect` | `higher_is_better` | `Y code` | 以 A 的 guard 背景中位数选出真实亮点/亮线像素（`Y_A - bg_A >= 12.0`），在这些固定像素上计算：A 臂 `mean(Y_A - bg_A)`；B 臂 `mean(max(0, Y_B - bg_B))`（各 ROI 自己的 guard 背景中位数，跨 guard ROI 按像素数池化） | guard 存在且 A 选出的 guard 亮点像素数 `>= 1`；否则无效 `no_valid_guard_bright_points` |
| 7 | `guard_background_luma` | `side_effect` | `none` | `Y code` | 所有 guard ROI 的 A/B 背景下中位数按 ROI 面积加权平均 | guard 存在时有效；缺失时无效 `missing_roi:guard` |

说明：

- 标签中的 `(symptom)` 与 note 中的 `output_symptom_only` 明确表示这些指标只描述**输出帧上的残留症状**，不是永久坏点数量、坏点坐标真值或 RAW 域修复率。
- 目标三指标均为 `lower_is_better`；A 与其自身对照（B 与 A 逐像素相同）时三项 `delta = 0`，目标 `NO_SIGNIFICANT_CHANGE`，不会改善。
- 若 A 只有亮异常而暗点/小簇子类为空，则空子类输出 `0/0` 且有效，不阻断亮点的真实改善判定；若三类全空则整体 `no_defect_trigger` 使目标无效。
- guard 指标独立于目标掩码：细线梯度检测强模糊/线条抹平，亮点对比保持检测真实亮点被误杀/压暗；前者对 A 真实细节基线太弱（`<2.0`）时不判无代价，而是直接 `UNMEASURED`。

---

## 4. 经验阈值与判定规则

### 4.1 冻结常量（`src/dpc/dpc.c` 顶部，均为项目经验值）

| 常量 | 值 | 单位 | 用途 |
|---|---|---|---|
| `DPC_DEFECT_TRIGGER_Y` | `12.0` | `Y code` | A 侧异常亮/暗候选与 guard 真实亮点选取的绝对偏差门限（`>=` 触发；亮 `d>=12`、暗 `d<=-12`） |
| `DPC_CLUSTER_MAX_PIXELS` | `64` | 像素 | 小簇连通域最大面积；超过即忽略 |
| `DPC_CLUSTER_MAX_DIM` | `8` | 像素 | 小簇连通域外接框最大宽/高；超过即忽略 |
| `DPC_ZERO_BASELINE` | `0.05` | `Y code` | 目标指标零基线保护上限；`a <= 0.05` 时绝不判改善 |
| `DPC_ABS_DELTA_MIN` | `1.0` | `Y code` | 目标显著变化最小绝对差（改善/退化共用） |
| `DPC_REL_DELTA_MIN` | `0.10` | ratio | 基线非零时目标显著变化最小相对差（10%） |
| `DPC_LUMA_SHIFT_MAX` | `2.0` | `Y code` | primary/guard 背景中位数漂移门限（严格 `> 2.0` 触发防误判与代价） |
| `DPC_GUARD_BRIGHT_TRIGGER_Y` | `12.0` | `Y code` | guard 真实亮点/亮线像素选取门限（`Y_A - bg_A >= 12.0`） |
| `DPC_GUARD_DETAIL_MIN_BASE` | `2.0` | `Y code` | guard 细节 RMS 梯度最小有效基线；低于此值视为无有效细节（`unmeasured`） |
| `DPC_GUARD_DETAIL_LOSS_ABS` | `0.5` | `Y code` | guard 细节绝对损失门限 |
| `DPC_GUARD_DETAIL_LOSS_REL` | `0.20` | ratio | guard 细节相对损失门限（20%） |
| `DPC_GUARD_BRIGHT_MIN_BASE` | `3.0` | `Y code` | guard 亮点对比最小有效基线 |
| `DPC_GUARD_BRIGHT_LOSS_ABS` | `1.5` | `Y code` | guard 亮点对比绝对损失门限 |
| `DPC_GUARD_BRIGHT_LOSS_REL` | `0.20` | ratio | guard 亮点对比相对损失门限（20%） |

上述阈值不做逐样本调参；若未来调整必须同步修改实现、文档与测试。

### 4.2 目标判定（三目标指标聚合）

每个目标指标 `lower_is_better` 独立判定（`a` 为 A 值，`b` 为 B 值）：

```
if a <= 0.05:                                # 零基线 / 空子类或近零
    if b - a >= 1.0:  WORSE
    else:             UNCHANGED               # 绝不 IMPROVED
else:
    threshold = max(1.0, 0.10 * a)
    if a - b >= threshold:  IMPROVED
    elif b - a >= threshold: WORSE
    else:                   UNCHANGED
```

三指标聚合顺序：任一 `WORSE` → `target_outcome = WORSE`；否则任一 `IMPROVED` → `IMPROVED`；否则 `NO_SIGNIFICANT_CHANGE`。零基线保护只禁止改善，不禁止 B 引入更大残差时判退化。

### 4.3 副作用检查与状态

- `guard_present = (|G| > 0)`。
- `detail_valid = guard_present && guard_detail_gradient(A) >= 2.0 && 边数 > 0`。
- `bright_valid = guard_present && guard 亮点像素数 >= 1`。
- `guard_ok = detail_valid && bright_valid`。

代价触发项（仅在可测时）：

| 触发项 | 条件 | 含义 |
|---|---|---|
| `detail_cost` | `detail_valid && (detail_a - detail_b) >= max(0.5, 0.20*detail_a)` | 真实细线/边缘被强模糊或抹平 |
| `bright_cost` | `bright_valid && guard_bright_a >= 3.0 && (a - b) >= max(1.5, 0.20*a)` | guard 真实亮点对比被误杀/过度抑制 |
| `mean_shift` | `|primary_bg_b - primary_bg_a| > 2.0` 或（guard 存在时）`|guard_bg_b - guard_bg_a| > 2.0` | 全图/区域压暗或提亮（覆盖 primary 与 guard 背景中位数） |

`any_cost = detail_cost || bright_cost || mean_shift`。副作用状态与 note：

1. `any_cost` → `COST`，note 以 `side_effect_cost: output_symptom_only;` 开头，逐项写出 `guard_detail_loss=...`、`guard_bright_loss=...`、`luma_level_shift=primary:...,guard:...`，并在缺 guard 时追加 `missing_guard_roi:guard_details_unmeasured;`，在 guard 不完整时追加 `guard_protection_not_fully_assessed:<reason>;`。
2. 否则缺 guard → `UNMEASURED`，note `missing_roi:guard; guard real-detail protection not assessed (not clean)`。
3. 否则 `!guard_ok` → `UNMEASURED`，note `<reason>: guard real-detail protection not measured (not clean)`，其中 `<reason>` 可为 `no_valid_guard_detail`、`no_valid_guard_bright_points` 或两者组合；guard 指标的有效项仍可报告，但整体不得称 `clean`。
4. 否则 → `CLEAN`，note 以 `output_symptom_only;` 开头，列出 `detail_loss=...(<20%)`、`bright_contrast_loss=...(<20%)` 与 primary/guard 背景漂移（`<=2.0 Y code`）。

### 4.4 防误判与最终结论

- **无异常触发**：A primary 无任何点/小簇 → 全部指标无效 `no_defect_trigger`，副作用 `UNMEASURED`，最终 `unverified`（`no_defect_trigger`）。即便 B 更平也不得声称改善。
- **保护区无有效细节/缺失**：副作用 `UNMEASURED`；目标即使 `IMPROVED`，core `finalize` 也输出 `unverified`（`side_effect_not_measured`），绝不 `improved` / `improved_with_cost`。
- **全图压暗/提亮防误判**：若基础 `target_outcome == IMPROVED` 且 `mean_shift`，模块强制 `target_outcome = INCONCLUSIVE` 并 `set_unverified("anti_misjudgment:luma_level_shift")`；副作用仍为 `COST`；最终 `unverified` 保留 `anti_misjudgment:luma_level_shift`，不把压暗/提亮当作 DPC 改善。
- **强模糊/真实细节误杀代价**：细节或亮点对比损失触发 `COST`；目标改善时经 core 得到 `improved_with_cost`（`target_improved_with_side_effect_cost`），绝不 `improved`；目标无显著变化时得到 `worse`（`side_effect_cost_without_target_improvement`）。
- **反向/退化**：目标任一指标显著变差 → `target_outcome = WORSE` → 最终 `worse`（`target_outcome_worse`）。
- **无变化**：A/B 相同或各指标未达显著性 → `no_significant_change`（副作用 clean/unmeasured 时分别为 `no_significant_change`，cost 时为 `worse`）。
- 最终判定完全由 `isp_eval_module_result_finalize` 按冻结契约表生成，模块不自行输出“全面改善”。

---

## 5. 受限场景与结论边界

1. **只声明输出症状**：本模块只看单帧 NV12 的 Y 输出残差，不能推断传感器是否存在永久坏点、坏点是否为真机 DPC 缺陷、ISP 内部 DPC/去噪/去马赛克处理细节，也不能给出 RAW 真值域的修复率或坏点漏检率。结果必须表述为“A 固定靶点上的输出残留症状变化”，不得表述为“永久坏点已修复/已消除”。
2. **同源与单帧前提**：A/B 必须来自同源同帧的 NV12 输出且 `switch_confirmed=yes`；本模块只信任契约与 pair reader 的元数据校验，不能证明采集同源或开关真实生效。单帧无法区分坏点、瞬时噪声、压缩伪影或场景细节；无时间信息。
3. **A 固定靶点掩码限制**：靶点位置/类别完全由 A 决定；若 A 的异常在门限以下（`<12` 或大块 `>64 px`/`>8 px` 外接框）则不触发并整体 `unverified`，不是“无坏点”的证明。B 在非掩码位置引入的新异常、或只在 A 亮/暗点之外产生的伪影，目标指标不统计；只能由 guard 细节/亮点/背景漂移等副作用间接约束。文档与报告不得把目标下降解释成“B 没有任何新伪影”。
4. **近均匀背景中位数假设**：背景估计为每个 primary/guard ROI 的下中位数，要求异常/真实亮点占 ROI 像素少数（通常 <50%）。强纹理、明显光照梯度、暗角或异常/亮点占多数时中位数不再代表背景，可能误触发或漏触发；应把 ROI 选在真正近均匀目标区，guard 的背景占多数且包含可测细线/亮点。
5. **小簇定义**：8 邻域、同极性连通域；亮暗相邻像素分开；面积 `2..64` 且外接框 `<=8×8` 才计小簇，超出即忽略且不提供其他 fallback。非常大的缺陷块需用更大 ROI 或无候选场景单独评估，本版不把它计入点/小簇指标。
6. **guard 有效性保守性**：只有同时存在可测细线梯度（A 的 RMS 邻域梯度 `>=2.0`）和 A 选中亮点像素（`>=12` 码值）才算副作用可测；平 guard、弱对比线（如 11 码值）或仅有暗线而无可辨亮点会得到 `UNMEASURED`（not clean），即使真实画质可能没问题。这是为了让“保护区无有效细节”不能被误判为改善。
7. **防误判边界**：全图压暗/提亮通过背景中位数漂移 >2 码值检测；局部色调映射、只压暗某条细线、缓变增益或恰好落在 2 码值边界的变化可能不触发或依赖 guard 指标。强模糊/真实亮点误杀通过 guard RMS 梯度与亮点对比损失检测，只在 guard 含有对应细节时有效；对仅作用于 primary 的局部强模糊（guard 未受影响）不保证完全识别。全图 3×3 模糊会同时降低目标残差并触发 guard 细节代价，结果不是 clean improved。
8. **阈值经验性**：12 码值触发、64 px/8×8 小簇、20% 损失、2 码值亮度漂移等均为项目经验门限，不是行业标准；在真机数据上需重新校准并同步更新实现/测试/文档。
9. **数值域限制**：只处理原始 8-bit Y 码值，不同 range/matrix 不展开；饱和/削顶会掩盖缺陷峰值或亮度漂移，limited/full 静态对比需保持同域。

---

## 6. 测试覆盖与本机自测

`tests/dpc/test_dpc.c` 完全使用内存 NV12/RGB24 源（实现 `isp_eval_source_ops`），不依赖 `src/io`、不写项目外文件。`tests/dpc/CMakeLists.txt` 构建 `isp_eval_test_dpc` 并注册 CTest `dpc.analysis`；`src/dpc/CMakeLists.txt` 构建 `isp_eval_dpc`（链接 `isp_eval_core`，UNIX 额外链接 `m`），均启用 `-Wall -Wextra -Wpedantic`。

覆盖内容：

- **改善**：64×48 NV12，primary 16×16 背景 100 含 3 个孤立亮点（+80/+100/+60，均值 80）、2 个孤立暗点（-80/-60，均值 70）、2×2 亮簇（+90）；B 将靶点像素置回背景 100，guard 24×24 含 1px 亮线（180）与 3×3 亮点（230）保持不变 → `bright_point_residual 80→0`、`dark_point_residual 70→0`、`cluster_residual 90→0`、guard 代价 0、`improved` / `clean`；模块/指标 role、direction、unit、7 项数量全部断言。
- **无变化**：B 为 A 的完全相同拷贝 → `no_significant_change` / `clean`，所有 delta 为 0，绝不改善。
- **反向**：B 将缺陷幅度放大到 150% → 三目标指标均升高 → `worse`（`target_outcome_worse`），guard 仍 clean。
- **过修代价**：全图 3×3 模糊使缺陷被抹平但 guard 细线 RMS 梯度下降 ≥20% → 目标改善 + 细节 `COST` → `improved_with_cost`，note 含 `guard_detail_loss`；仅移除 guard 3×3 真亮点而保留细线 → 亮点对比下降 ≥20% → `improved_with_cost`，note 含 `guard_bright_loss`。
- **全图压暗防误判**：B 在修正缺陷后整帧 Y −30 → 目标残差仍下降，但 primary/guard 背景中位数分别 100→70、80→50（漂移 −30）→ `target_outcome=INCONCLUSIVE`、`verdict=unverified`、原因含 `anti_misjudgment:luma_level_shift`、副作用 `COST`。
- **证据不足**：A primary 无异常（纯背景或仅 ±11 码值变化）而 B 加异常 → `unverified` / `no_defect_trigger`，7 项指标全部无效且原因一致，副作用 unmeasured；缺 guard、guard 全平、guard 仅有 11 码值细线无亮点（细节有效但无亮点）→ 目标改善仍被拦为 `unverified` / `side_effect_not_measured`，对应 guard 指标无效原因 `missing_roi:guard`、`no_valid_guard_detail`、`no_valid_guard_bright_points`，note 注明 not clean。
- **元数据不完整**：`switch_confirmed=no`（`switch_not_confirmed`）、缺 primary ROI（`missing_primary_roi`）、A/B 尺寸不匹配（`ab_mismatch`）、ROI 越界（`invalid_roi`）、序列越界（`sequence_out_of_range`）、源截断（`source_eof_before_expected_frame`）、多帧 `frame_count=2`（`unsupported_sequence:dpc requires frame_count=1`）、`warmup_frames=1`（`requires warmup_frames=0`）、PPM/RGB24（`unsupported_format:expected_nv12:got=ppm`）、缺 arm_a 源（`missing_source:arm_a`）、空 `out/input` API 误用，全部转 `UNVERIFIED` 或 `INVALID_ARG` 且不带任何正向结论。
- **异常边界**：亮/暗候选恰好门限：111（−11）不触发、112（+12）触发；89 不触发、88 触发；单亮点恰触发后 A 值精确 12、B=0，且空暗点/空小簇为有效 `0/0`。小簇边界：9×9=81 px 大块因超面积/超外接框被忽略且无其他异常 → `no_defect_trigger`；8×8=64 px 块被识别为小簇且 `cluster_residual 100→0`、亮/暗点指标 0/0 有效 → `improved`。仅暗点时亮/簇子类 0/0 有效；多 primary ROI 按像素池化（两点残差 60 与 100 → 均值 80）。
- **定位与预热**：源 4 帧、`start_frame=2, frame_count=1, warmup_frames=0`，其余帧填入极端冻结内容，只分析第 2 帧且指标与单帧场景一致；通过 `warmup_frames!=0` 拒绝路径覆盖预热元数据。
- **双 stride 与边界**：A 使用 `stride_y=76, stride_uv=72`、B 使用 `stride_y=72, stride_uv=68`（均与宽 64 不同），Y 填充位与 UV 全填哨兵字节、ROI 外亮度与紧凑版不同，7 项指标 A/B 与紧凑 stride 结果逐项一致到 `1e-12`；另测右下角 primary `(56,40,8,8)` + 右边界 guard `(40,0,24,24)`（宽 stride 下）→ 正确统计且不越界读。

### 6.1 本机临时自测记录

因当前冻结公共头尚未含 `ISP_EVAL_MODULE_DPC` 枚举与 `isp_eval_eval_dpc` 声明、顶层固定子目录列表也由集成人更新，本路按协调约定在**忽略的 `build/` 下**放置临时公共头副本（仅用于本地编译，不提交、不改仓库 `include/` 或顶层 CMake）：

```powershell
# 临时 build 兼容头仅存在于 build/local_defects/include/isp_eval/
gcc -std=c11 -Wall -Wextra -Wpedantic -Werror -O2 \
  -I build/local_defects/include -I include \
  src/core/types.c src/core/error.c src/core/frame.c src/core/roi.c \
  src/core/metric.c src/core/source.c src/core/pair.c src/core/analysis.c \
  src/dpc/dpc.c tests/dpc/test_dpc.c -o build/local_defects/dpc_test.exe -lm
.\build\local_defects\dpc_test.exe
```

本机 GCC 8.1.0 临时头自测：0 告警（`-Werror`），`dpc test: 302 checks passed`。

合入公共接口提交 `9dfd40c` 后已用**真实公共头与顶层构建**复核：`include/isp_eval/types.h` 提供 `ISP_EVAL_MODULE_DPC = 10`，`include/isp_eval/analysis.h` 提供一致签名的 `isp_eval_eval_dpc`，顶层 `CMakeLists.txt` 的 `ISP_EVAL_MODULE_STREAMS` 自动挂载 `src/dpc` 与 `tests/dpc`；执行 `powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build.ps1 -Clean`，全量 87 个构建步骤零告警，CTest `75/75` 通过（含 `dpc.analysis` 与 `cli.next_modules`）。临时 `build/` 兼容头仅存在于忽略目录，未提交；实现和测试未硬编码枚举数值。

---

## 7. 内存、复杂度与集成说明

- 单帧一次扫描 primary 直方图/掩码 + 连通域 + 残差，再扫描 guard；时间复杂度 `O(|P| + |G|)`；内存为 primary 像素数 × (`uint8_t` × 2 + `size_t`) ≈ 10 字节/像素（单帧掩码/连通域栈），guard 仅有常数额外栈（256-bin 直方图 2 KiB）与标量，无帧缓存。
- 不使用 UV、ROI 外像素或行填充；A/B stride 独立；不修改 source/view/manifest。
- `src/dpc/CMakeLists.txt` 与 `tests/dpc/CMakeLists.txt` 均为独立子目录配置，公共接口提交 `9dfd40c` 的顶层模块表会自动发现并挂载它们（已用真实全量构建与 CTest 验证）；本路未改顶层构建、公共头、CLI、其他模块或公共文档。
