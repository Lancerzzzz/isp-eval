# luma_nr 评估器（`isp_eval_eval_luma_nr`）冻结分析定义

本文档冻结 `src/luma_nr` 中 `isp_eval_eval_luma_nr` 的分析域、指标定义、聚合方式、经验阈值、证据/异常处理与防误判规则。实现位于 `src/luma_nr/luma_nr.c`，测试位于 `tests/luma_nr/test_luma_nr.c`。公共头、顶层 CMake、CLI 与公共文档由公共冻结提交 `9dfd40c` 维护，本模块只写独占路径；接口遵循 `docs/contract.md` 与 `include/isp_eval/*.h`。

本文档只描述**项目内部冻结约定**；所有阈值均为**项目经验值，不是行业标准、规范或真机画质验收门限**。

当前集成状态：已合并公共冻结基线 `9dfd40c`，使用真实公共头中的 `ISP_EVAL_MODULE_LUMA_NR`（7）与冻结原型 `isp_eval_eval_luma_nr`；清单 token `luma_nr`、顶层 `ISP_EVAL_MODULE_STREAMS` 自动登记与 CLI `run` 调度已由该公共基线提供。入口 `isp_eval_eval_luma_nr`，库目标 `isp_eval_luma_nr`，测试目标 `isp_eval_test_luma_nr`，CTest 名 `luma_nr.analysis`。

---

## 1. 输入范围与前置条件

| 项 | 约定 |
|---|---|
| 模块 | `isp_eval_eval_luma_nr`，结果 `module = ISP_EVAL_MODULE_LUMA_NR`（清单 token `luma_nr`） |
| 格式 | 仅 NV12 8-bit（`ISP_EVAL_PIX_NV12`）。非 NV12 → `UNVERIFIED`，原因 `unsupported_format:expected_nv12:got=<format>` |
| 帧数 | **单帧**评估：仅接受 `manifest->frame_count == 1`；`frame_count != 1` → `UNVERIFIED`，原因 `unsupported_frame_count:expected_1:got=<n>`。支持 `warmup_frames >= 0`：预热帧全部跳过，只分析唯一一个 `is_warmup == false` 计分帧 |
| 必需 ROI | ≥1 个 `primary`（平坦目标区域，每个 ROI 至少 3×3 亮度像素）；由 `isp_eval_pair_reader_open` 统一校验缺 primary/越界；本模块额外拒绝过小 primary |
| 副作用 ROI | ≥1 个 `guard`（真实纹理/细节区域）；缺失不阻止目标指标计算，但副作用状态为 `UNMEASURED`（`missing_roi:guard`）；guard 存在但缺乏真实纹理（细节梯度不足）同样为 `UNMEASURED`（`no_texture_evidence`），绝不假报 CLEAN |
| 必需参考 | 无（不依赖 `ref.*`；参考源不读取） |
| 分析域 | **仅 Y 亮度原始 8-bit 码值（0..255）**，不按 `range` 展开、不做 RGB 转换；UV 平面完全不读取。A/B 的 `format/width/height/frame_count/range/matrix` 已由 pair reader 校验一致 |
| 流式约束 | 只通过 `isp_eval_pair_reader_next` 读取；只保留当前帧视图并在下一次 `next()` 前完成计算；不保留帧视图、不分配堆内存、不修改/释放源与像素、不关闭源 |
| 失败语义 | 比较无法成立（开关未确认、A/B 不匹配、序列越界、ROI 缺失/越界、缺帧、不支持格式/帧数、**平坦区异常**）→ 返回 `ISP_EVAL_OK` + `UNVERIFIED` + 明确原因；仅 API 误用（`input/out == NULL`）与内部错误（加指标失败）返回非 OK 错误码 |

`isp_eval_pair_reader_open` 返回的错误文本（`switch_not_confirmed`、`ab_mismatch: ...`、`sequence_out_of_range: ...`、`missing_primary_roi`、`invalid_roi: ...`、`source_info_invalid: ...` 等）会原样作为 `verdict_reason`、所有指标的 `invalid_reason` 与副作用 note 的 `not_measured:` 内容写入结果。

读取计分帧时额外校验顺序与视图：预热帧 `frame_index == start_frame - warmup_frames + warmup_seen`，计分帧 `warmup_seen == warmup_frames`、`frame_index == start_frame`、`frame_count == 1`，且 A/B 视图格式为 NV12 且宽高等于 `source_info`；任何不符/中途 EOF/读错误均全部指标无效并 `UNVERIFIED`，不使用部分统计。读完后必须恰好消费 `warmup_frames` 个预热帧与 1 个计分帧，否则 `insufficient_scoring_frames:...`。

---

## 2. 指标总表（固定 5 项，ID/单位/方向冻结）

| # | 指标 ID | role | direction | unit | 含义 | 备注 |
|---|---|---|---|---|---|---|
| 1 | `primary_detrended_noise` | `target` | `lower_is_better` | `Y code` | primary ROI 内逐块平面去趋势后的亮度残差 RMS（平坦区高频波动） | 唯一 TARGET；绝对量（不乘百分比）；越小表示平坦区亮度波动越低 |
| 2 | `primary_spatial_texture` | `side_effect` | `none` | `Y code` | primary ROI 内原始 Y 图的平均绝对邻域梯度 | 平坦区异常诊断：区分真实结构与噪声 |
| 3 | `primary_mean_luma` | `side_effect` | `none` | `Y code` | primary ROI 平均亮度（A/B 各值） | 防压暗/提亮误判；`delta = B - A` |
| 4 | `primary_clipped_fraction` | `side_effect` | `none` | `fraction` | primary ROI 内处于 range 对应裁切码值的像素占比 | 平坦区异常诊断；按 `range` 区分 limited/full |
| 5 | `guard_detail_gradient` | `side_effect` | `higher_is_better` | `Y code` | guard ROI 每帧邻域差的均方根（RMS neighbour gradient，A/B 各值） | 检测过度模糊/细节退化；guard 缺纹理或缺失时无效 |

约束：`unit = Y code` 表示原始 8-bit Y 码值单位（0..255 码值域，未做 limited→full 缩放）；`fraction` 为无量纲 `[0,1]`。所有有效指标值均为有限 `double`；无效指标必填 `invalid_reason`。`delta` 由 core 统一按 `b - a` 报告；CSV 只输出绝对差，不输出百分比。

---

## 3. 冻结的单帧分析算法

单帧 NV12 的 A 臂为 OFF/基线，B 臂为 ON/候选。设 primary ROI 集合为 `P`、guard ROI 集合为 `G`；多个同角色 ROI 按像素/边数等权池化。

### 3.1 平坦区逐块平面去趋势（`primary_detrended_noise`）

对每个 primary ROI（宽 `w`、高 `h`，局部坐标 `(dx,dy)`）：

1. 要求 `w >= 3` 且 `h >= 3`，否则立即 `UNVERIFIED`（`primary_too_small:roi=<name>:need_min_3x3_luma`）。
2. 将 ROI 划分为最多 8×8 的块：`nbx = ceil(w/8)`、`nby = ceil(h/8)`；块边界 `x0 = bx*w/nbx`、`x1 = (bx+1)*w/nbx`（整数运算，`y` 同理）。由于 `w,h >= 3`，每块至少 3×3 个像素。
3. 对每块以块中心化坐标 `xx = dx - (bw-1)/2`、`yy = dy - (bh-1)/2` 最小二乘拟合平面
   `p(xx,yy) = a + b·xx + c·yy`。矩形网格上中心化后 `Σxx = Σyy = Σxx·yy = 0`，故系数解耦：
   `a = Σz/n`、`b = Σz·xx / Σxx²`、`c = Σz·yy / Σyy²`（`z` 为原始 Y 码值）。
4. 逐像素残差 `r = z - p`，块内平方和 `SSE_b = Σ r²`。
5. 对所有 primary ROI 的所有块汇总：
   `primary_detrended_noise = sqrt( Σ_blocks SSE_b / Σ_blocks (n_b - 3) )`。
   - 除以 `n_b - 3` 近似扣除每块拟合的 3 个自由度；去除每块 DC 偏移与线性照明/斜率趋势，因此静态空间纹理与缓慢亮度梯度不直接计入平坦区波动。
   - 逐像素先减局部趋势；A/B 分别计算。
   - 线性/平面亮度渐变会被残差去掉；非线性结构（边缘、图案）仍会贡献残差，并由 §4.1 平坦区异常检查显式拦截。

### 3.2 辅助诊断量

- `primary_spatial_texture(A/B)`：对每个 primary ROI 的原始 Y 图求水平+垂直邻接边的绝对差之和，除以边数（多个 primary ROI 按可用边数加权池化）；无边时取 `0.0`。该值包含噪声贡献，仅作平坦度诊断与异常判断，不用于目标判定。
- `primary_mean_luma(A/B)`：对所有 primary 像素等权平均原始 Y 码值。
- `primary_clipped_fraction(A/B)`：统计 primary 像素中处于裁切码值的比例。`range = limited` 时 `Y <= 16` 或 `Y >= 235` 计为裁切；`range = full` 时 `Y == 0` 或 `Y == 255` 计为裁切。
- `guard_detail_gradient(A/B)`：对每个 guard ROI 的水平+垂直邻接边，累加 `(ΔY)²`；汇总所有 guard ROI 与边后
  `guard_detail_gradient = sqrt( Σ_edges (ΔY)² / 边总数 )`；无边时取 `0.0`。原始帧上计算，对模糊敏感（3×3 盒式模糊在纹理上约下降 50%）。

### 3.3 预热与序列顺序

- `isp_eval_pair_reader_next` 按 `[start_frame - warmup_frames, start_frame + frame_count)` 返回帧对。
- `is_warmup == true` 的帧对直接跳过：不读取像素、不做任何统计，只校验 `frame_index` 连续且预热在计分前。
- 唯一计分帧必须位于 `frame_index == start_frame`；若顺序错误、帧视图格式/宽高不符或中途读取失败，全部指标无效并 `UNVERIFIED`，不输出部分统计。

---

## 4. 异常、证据、判定与防误判

### 4.1 平坦区异常与证据不足（明确原因，不默认通过）

| 情况 | 结果 |
|---|---|
| 缺 `primary` ROI / ROI 越界 / 缺源 / A-B 不匹配 / 开关未确认 / 序列越界 | `pair_reader_open` 失败 → 全部指标无效 + `UNVERIFIED`，保留 `err.message` |
| 非 NV12 | `unsupported_format:expected_nv12:got=<format>` → 全部指标无效 + `UNVERIFIED` |
| `frame_count != 1` | `unsupported_frame_count:expected_1:got=<n>` → 全部指标无效 + `UNVERIFIED` |
| primary ROI 宽或高 `< 3` | `primary_too_small:roi=<name>:need_min_3x3_luma` → 全部指标无效 + `UNVERIFIED` |
| primary 裁切占比（A 或 B）`> 0.50` | `primary_clipped:clipped_fraction=%.3f>0.50` → 全部指标无效 + `UNVERIFIED` |
| primary 空间纹理（A 或 B）`> 24.0 Y code` | `primary_not_flat:spatial_texture=%.2f>24.0 Y code` → 全部指标无效 + `UNVERIFIED` |
| 缺 `guard` ROI | 目标指标仍计算；`guard_detail_gradient` 无效 `missing_roi:guard`；副作用 `UNMEASURED`，note `missing_roi:guard; over-blur/texture detail not assessed (not clean)` |
| `guard` 存在但 `guard_detail_gradient(A) < 1.0` 或无可用边（如 1×1） | `guard_detail_gradient` 无效 `no_texture_evidence`；副作用 `UNMEASURED`，note 含 `no_texture_evidence`；不得声称已测模糊 |

上述 `primary_*` 异常路径同时把副作用置为 `UNMEASURED` 并在 note 写 `not_measured: <原因>`；`finalize` 保留明确的 `verdict_reason`。

### 4.2 目标判定与零基线保护

目标基础判定 `base_outcome` 只看 `primary_detrended_noise`（A/B 绝对 `Y code`）：

```
if primary_noise_a <= 0.05:                       # 零基线/近似零基线
    if primary_noise_b - primary_noise_a >= 0.25: base = WORSE
    else:                                         base = NO_SIGNIFICANT_CHANGE
else:
    gain = primary_noise_a - primary_noise_b
    loss = primary_noise_b - primary_noise_a
    if gain >= 0.25 and gain / primary_noise_a >= 0.10: base = IMPROVED
    elif loss >= 0.25 and loss / primary_noise_a >= 0.10: base = WORSE
    else:                                                 base = NO_SIGNIFICANT_CHANGE
```

- A 侧波动 ≤ 0.05 Y code 时不报 `IMPROVED`（即使 B 更小）；B 变差超过 0.25 仍报 `WORSE`。
- 相对变化只在 A 侧基线 > 0.05 时使用；报告/CSV 只输出绝对 `delta = b - a`。

### 4.3 副作用代价与防误判（防压暗、防过度模糊得分）

| 检查 | 触发条件（经验阈值，见 §5） | 说明 |
|---|---|---|
| 均值漂移 `mean_shift` | `|primary_mean_luma(B) - primary_mean_luma(A)| > 2.0 Y code` | 覆盖压暗与提亮；note 标记 `darkened`/`brightened` |
| 细节退化 `detail_cost` | guard 有效（`detail_A >= 1.0` 且有边）且 `Δ = A - B >= 0.5` 且 `Δ / A >= 20%` | 检测过度模糊/纹理损失；对静态/真实纹理 guard 生效 |

`any_cost = mean_shift || detail_cost`。副作用状态与 note：

1. `any_cost == true` → `COST`；note 以 `side_effect_cost:` 开头，列出触发项（`primary_mean_shift=...`、`guard_detail_loss=...%`）；若缺 guard 或 guard 无纹理证据，附加 `missing_guard_roi:detail_unmeasured` 或 `guard_texture_unmeasured:no_texture_evidence`。
2. 否则缺 guard → `UNMEASURED`（`missing_roi:guard`，明确 not clean）。
3. 否则 guard 无纹理证据 → `UNMEASURED`（`no_texture_evidence`，明确 not clean）。
4. 否则 → `CLEAN`；note 以 `texture_present:` 开头，列出 `detail_loss=...%(<20%)` 与 `primary_mean_shift=...(<=2.0 Y code)`。

**防压暗/提亮得分（anti-misjudgment）**：若 `base_outcome == IMPROVED` 且 `mean_shift`：

- `target_outcome = INCONCLUSIVE`，通过 `isp_eval_module_result_set_unverified` 写入 `anti_misjudgment:primary_mean_shift`；副作用保持 `COST`（note 记录压暗/提亮数值）。core `finalize` 得到 `UNVERIFIED`，不会把压暗/增益变化造成的平坦区波动下降判为 `improved` 或 `improved_with_cost`。

**过度模糊**：若 `base_outcome == IMPROVED` 且仅 `detail_cost` 触发，则副作用 `COST` → core `finalize` 得到 `improved_with_cost`（`target_improved_with_side_effect_cost`），明确附带代价，绝不输出 clean `improved`。若目标无显著变化而存在代价 → `worse`（`side_effect_cost_without_target_improvement`）；目标改善但副作用 `UNMEASURED` → `unverified`（`side_effect_not_measured`）。

判定完全由 core `isp_eval_module_result_finalize` 按契约 §4.2 表生成，模块不自行写“全面改善”。

---

## 5. 阈值清单（项目经验值，不是标准）

以下常量冻结于 `src/luma_nr/luma_nr.c` 顶部；调整必须同步文档与测试。

| 常量 | 值 | 单位 | 用途 |
|---|---|---|---|
| `LUMA_BLOCK_SIZE` | `8` | pixel | 平面去趋势块最大边长（实际块数取 `ceil(w/8)` 等分） |
| `LUMA_MIN_ROI_SIDE` | `3` | pixel | primary ROI 最小宽高 |
| `LUMA_ZERO_BASELINE_NOISE` | `0.05` | Y code | A 侧平坦区波动视为零基线的上限 |
| `LUMA_TARGET_MIN_ABS_DELTA` | `0.25` | Y code | 目标显著变化的最小绝对差（改善/退化共用） |
| `LUMA_TARGET_MIN_REL_DELTA` | `0.10` | ratio | 基线非零时目标显著变化的最小相对差（10%） |
| `LUMA_PRIMARY_MEAN_SHIFT_MAX` | `2.0` | Y code | primary 均值漂移（压暗/提亮）防误判门限，严格大于触发 |
| `LUMA_FLAT_TEXTURE_MAX` | `24.0` | Y code | primary ROI 视为“平坦区”的最大平均绝对邻域梯度，严格大于报异常 |
| `LUMA_CLIP_FRACTION_MAX` | `0.50` | fraction | primary 裁切占比上限，严格大于报异常 |
| `LUMA_GUARD_DETAIL_MIN_BASE` | `1.0` | Y code | guard 视为有真实纹理的最小细节梯度；低于此值不判细节损失且副作用 unmeasured |
| `LUMA_GUARD_DETAIL_LOSS_ABS` | `0.5` | Y code | 细节绝对损失门限 |
| `LUMA_GUARD_DETAIL_LOSS_REL` | `0.20` | ratio | 细节相对损失门限（20%） |

已知局限与边界：

- 平坦区异常用绝对空间纹理门限（24 Y code）和裁切占比（0.50）做粗筛；强噪声平坦区（平均绝对邻域梯度接近 24）或细小局部缺陷可能未被判异常。真机素材建议 primary 选大面积均匀区并确认平坦度诊断值远低于门限。
- `guard_detail_gradient` 在原始 Y 上计算，含 guard 噪声贡献；若 B 对 guard 同时做强力空域降噪，梯度下降也可能部分来自噪声减少。建议 guard 使用高对比真实纹理（见 §8），弱纹理/低对比 guard 上需结合真机复核。
- `primary_detrended_noise` 的平面去趋势只去除每块 DC 与一阶线性趋势；非线性大尺度结构会被计入残差，因此由平坦区异常检查显式拦截；若结构较缓（纹理 < 24）仍可能轻度抬高目标值。这是轻量实现的已知边界。
- 阴影/高光方向（limited range 的 16/235 端或 full range 的 0/255 端）大比例像素会被判 `primary_clipped` 异常，要求换用非裁切的平坦区。

---

## 6. ROI 与夹具构造建议

### 6.1 ROI 建议

- 单帧 NV12，宽高偶数；建议至少 32×24 或更大，给 primary 与 guard 留出非重叠区域；ROI 坐标越界/缺失 primary 由 pair reader 报错。
- `primary`：平坦区域，建议至少 16×16 且宽高 ≥ 3；选低空间结构区域，避免边缘、文字、图案、彩边或色牌；允许缓慢照明渐变（平面去趋势可去除）。在 64×48 帧上可用 `[roi.flat] x=0 y=0 width=40 height=32 role=primary`。
- `guard`：真实纹理/细节区域，建议至少 16×16；含高对比、多个方向的边缘/条纹/棋盘/文字，使 `guard_detail_gradient(A) >= 1.0`（建议远大于 1，例如几十 Y code），且不要整块纯色或只有噪声。在 64×48 帧上可用 `[roi.texture] x=40 y=0 width=24 height=48 role=guard`。
- 多个 primary/guard ROI 可同时存在：primary 按像素/块自由度汇总，guard 按边数汇总；建议保持 ROI 内语义一致（不要混入平坦与纹理）。
- 允许 guard 贴右/下帧边界；所有读取都使用 stride 并限制在有效像素内，padding 字节不被读取。

### 6.2 夹具构造（同源 OFF/ON 单帧）

`tests/luma_nr/test_luma_nr.c` 用内存 NV12 源构造了以下夹具（可直接映射到文件源清单）：

1. **正例（改善且无副作用）**：A primary 平坦灰度 `100 ± 5` 确定性伪随机噪声，B 同基值 `100 ± 1` 噪声；A/B guard 同一高对比纹理（如 60/190 棋盘/条纹，噪声 ±3 vs ±1）。期望 `primary_detrended_noise` 明显下降（>10% 且绝对差 >0.25 Y code）、两臂均值差 ≤2、guard 细节损失 <20% → `improved`/`target_improved`，副作用 `clean`。
2. **无变化**：B 为 A 的逐字节拷贝（含噪声与 guard 纹理相同）→ 所有指标 A=B、目标 `no_significant_change`、副作用 `clean`。
3. **反向**：A primary 噪声 `±1`，B 同基值噪声 `±6` → 目标上升 → `worse`/`target_outcome_worse`。
4. **改善但有代价（过度模糊）**：A primary `100±5`，B 从 A 经 3×3 盒式模糊（块内截断/边界复制）后 primary 噪声大跌、均值不变；对 guard 同一 3×3 模糊使高对比纹理细节梯度下降 >20% → `improved_with_cost`/`target_improved_with_side_effect_cost`，副作用 `cost`、note 含 `guard_detail_loss=`。
5. **压暗反例（防误判）**：B 为 A 整体乘 0.85（round+clamp），primary 噪声随幅度下降约 15%（原本会被判改善），均值下降 >2 Y code → `anti_misjudgment:primary_mean_shift`，`unverified`，副作用 `cost`、note 含 `darkened`。
6. **证据不足**：删去 guard ROI → 目标改善但副作用 `unmeasured`（`missing_roi:guard`），`unverified`/`side_effect_not_measured`；或 guard 填纯色/仅 1×1 → `no_texture_evidence`，同样不得 clean。
7. **平坦区异常**：primary 填 60/180 强棋盘格（空间纹理远超 24）→ `primary_not_flat:...`；primary 全 255（full）或全 16（limited）→ `primary_clipped:...`；primary ROI 2×2 → `primary_too_small:...`。均应全部指标无效 + `unverified`。
8. **异常输入/尺寸/stride**：`frame_count=2` → `unsupported_frame_count`；`switch_confirmed=no` → `switch_not_confirmed`；源截断 → `source_eof_before_expected_frame`；RGB24 源 → `unsupported_format`；奇宽 NV12 → `source_info_invalid`；padded `stride_y/stride_uv` 填哨兵（0x00/0xA5/0xFF）、A/B 不同 stride 与紧致 stride 指标完全一致；guard ROI 贴右下边界正常；帧视图 stride < width 被 pair reader 以 `invalid_frame_view` 拒绝；帧视图宽高与 source info 不符报 `frame_view_mismatch`；`warmup_frames=1` 时预热帧垃圾内容被跳过且指标与单帧夹具一致。

构造要点：A/B 必须是同一源、同一帧内容与同一时序位置，仅外部 ISP 的 luma NR 开关/参数不同；如果只在 B 中改纹理、改亮度或改构图，会破坏同源可比性或触发副作用/防误判，不能作为 NR 效果证据。

---

## 7. 测试覆盖与构建验证

### 7.1 内存自测（`tests/luma_nr/test_luma_nr.c`）

完全使用内存 NV12/RGB24 源（实现 `isp_eval_source_ops`），不依赖 `src/io`、不读写文件、不写项目外文件。覆盖：

- 正例、无变化、反向、改善但有代价（guard 模糊）、压暗防误判；
- 缺 guard、guard 无纹理证据（含 1×1 guard）、目标改善+副作用 unmeasured 拦为 `unverified`；
- 平坦区异常（非平坦/裁切/full 与 limited range、primary 过小）；
- 零基线（A/B 常数；A 零基线 B 加噪 → `worse`，绝不 `improved`）；
- 证据不足/输入无效（多帧、开关未确认、源截断、RGB24、API 空指针、奇宽）；
- 异常尺寸与 stride 内存行为（padded stride 哨兵、不同 stride、A/B 不同 stride、右下边界 guard、非法 stride 视图、帧视图尺寸不匹配）；
- 预热跳过与精确值核对、多 primary ROI 池化与合并 8×8 块网格结果一致、指标角色/方向/单位/标签与 note 断言；
- 模块身份/标识断言：清单 token `luma_nr` ↔ `ISP_EVAL_MODULE_LUMA_NR`、`isp_eval_module_name` 名称、结果 `module`（不采用被错标的清单字段）、与 `chroma_nr`/旧 `ISP_EVAL_MODULE_3DNR` 不混淆、不含 chroma_nr 指标 ID。

### 7.2 构建与集成验证

先以 `build/` 下临时独立 CMake 工程（GCC 8.1.0 + Ninja，C11，`-Wall -Wextra -Wpedantic`）纳入 `src/core`、`src/luma_nr`、`src/chroma_nr` 与两路测试独立验证（临时文件均在 gitignore 的 `build/` 内，不入库）；合并公共冻结基线 `9dfd40c` 后，再以仓库 `scripts/build.ps1 -BuildDir build/nr-full -Clean` 完成真实公共头/顶层/CLI 全量验证：

- 独立构建：Configure/Build 零告警；`luma_nr.analysis` CTest 通过；直接运行 `isp_eval_test_luma_nr.exe` 输出 `luma_nr: 277 checks passed`。
- 全量构建（公共基线合并后的历史记录）：顶层自动登记 `src/luma_nr` 与 `tests/luma_nr`，零告警构建通过；当时 CTest `75/75` 全绿（含 `luma_nr.analysis`、`contract_next_modules`、`cli.next_modules` 与既有 6 模块/报告/QA 测试）。当前 v0.6.0 全量干净构建零告警、CTest 273/273 通过，`sharpness`/`dpc`/`despike` 均已合入并可用。
- CLI 真实文件源冒烟（`build/nr-e2e` 临时生成的 32×24 NV12 单帧与 schema 1 清单，`module = luma_nr`）：退出码 0，`summary.txt` 写出 `module: luma_nr`、`verdict: improved`、`verdict_reason: target_improved`、`side_effect: clean`；`primary_detrended_noise` A=3.0195→B=0.810821 Y code（delta=-2.20868），`guard_detail_gradient` 85.6916→85.5018（note `detail_loss=0.2%(<20%)`），5 项指标、CSV 与局部图均正常写出。

`src/luma_nr/CMakeLists.txt` 构建静态库 `isp_eval_luma_nr` 并 `PUBLIC` 链接 `isp_eval_core`，非 Windows 平台为 `sqrt` 追加 `m`；`tests/luma_nr/CMakeLists.txt` 挂载 `isp_eval_test_luma_nr` 并注册 CTest `luma_nr.analysis`。所有目标调用 `isp_eval_enable_warnings`。

---

## 8. 内存与复杂度

- 时间复杂度：`O(N_p + E_p + N_g + E_g)`，其中 `N_p/N_g` 为 primary/guard ROI 像素数，`E_p/E_g` 为对应边数；单帧分析，工作量与 ROI 面积线性相关，与整帧分辨率、序列长度无关（单帧）。
- 内存：**零堆分配**；固定栈上布局/统计结构（ROI 数量上限 16）。逐像素只用标量累加器；guard/primary 统计均在单次流式帧视图生命周期内完成，不保留帧副本。
- 不读取 UV 平面、不读取 ROI 之外像素或行填充字节（哨兵测试验证）；不修改/释放源内存。

---

## 9. 当前状态与已知限制

1. **样本/QA 联调（已完成）**：公共枚举、清单 token、顶层登记、CLI 调度与报告写出已随公共基线及本模块内存/CLI 冒烟验证通过；`isp_eval_synth_detail` 已包含 `luma_nr` 合成样本，W10 独立 QA 与全量回归已覆盖 `primary_not_flat`、`primary_clipped`、`primary_too_small`、`no_texture_evidence`、`missing_roi:guard`、`anti_misjudgment:primary_mean_shift` 在报告/CSV 中的可读性；当前 v0.6.0 全量 CTest 273/273 通过。
2. **真机阈值复核**：`24.0 Y code` 平坦度上限、`2.0 Y code` 均值漂移、`20%`/`0.5 Y code` 细节损失与 `0.05`/`0.25`/`10%` 目标带均为项目经验值，需按真机场景/噪声水平复核并同步文档与测试。
3. **单帧限制**：当前仅支持 `frame_count == 1`；多帧序列返回 `UNVERIFIED`（`unsupported_frame_count`），如需多帧平均/时域 NR 支持另行扩展契约与实现。
