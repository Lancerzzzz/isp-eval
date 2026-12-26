# false_color 评估器（`isp_eval_eval_false_color`）冻结分析定义

本文档冻结 `src/false_color` 中 `isp_eval_eval_false_color` 的输入约定、ROI 语义、原生色度/亮度边缘对应、指标定义、经验阈值、防误判规则与限制。实现位于 `src/false_color/false_color.c`，测试位于 `tests/false_color/test_false_color.c`，构建目标 `isp_eval_false_color` / `isp_eval_test_false_color`，CTest 名 `false_color.analysis`。

> 本文档只描述**项目内部冻结约定**；所有阈值均为**项目经验值，不是行业标准、规范或真机画质验收门限**。本模块只测**单帧同源 NV12 输出的假色症状**，不读取 RAW/Bayer、不推断去马赛克/传感器根因，也不能仅凭 4:2:0 输出证明 Bayer 域原因。

---

## 1. 输入范围与前置条件

| 项 | 约定 |
|---|---|
| 入口函数 | `isp_eval_status isp_eval_eval_false_color(const isp_eval_eval_input *input, isp_eval_module_result *out, isp_eval_error *err)`，结果 `module = ISP_EVAL_MODULE_FALSE_COLOR`（清单 token `false_color`） |
| 格式 | 仅 NV12 8-bit（`ISP_EVAL_PIX_NV12`）；非 NV12 → `UNVERIFIED`，原因 `unsupported_format:expected_nv12:got=<format>` |
| 帧数 | 仅单帧：`manifest->frame_count == 1`；否则 `UNVERIFIED`，原因 `unsupported_frame_count:expected_1:got=<n>`。支持 `warmup_frames >= 0`：预热帧跳过，只分析唯一计分帧 |
| 必需 ROI | ≥1 个 `primary`（约定命名 `neutral_edges`）：黑白网纹/中性高对比边缘上的假色区；每个 primary ROI 亮度宽高均 ≥ 4，否则 `primary_too_small:roi=<name>:min_4x4_luma` → 全部指标无效 + `UNVERIFIED`。缺 primary/越界由 `pair_reader_open` 统一拒绝并保留原因 |
| 副作用 ROI | ≥1 个 `guard`（约定命名 `color_detail`）：真实彩色细节区。缺失 → 副作用 `UNMEASURED`（`missing_roi:guard`）；存在但缺少确定性彩色细节证据（A 侧饱和度 `< 4.0`、低于噪底或色度梯度 `< 1.0 C code` 或无可测色度邻接）→ `UNMEASURED`（`no_color_detail_evidence`），绝不假报 `CLEAN` |
| 必需参考 | 无（不读取任何 `ref.*`） |
| 分析域 | primary 目标在**原生 UV 采样网格**原始 8-bit U/V 码值域（中性 128，不插值/不按 range 缩放）；亮度边缘由对应 2×2 亮度块及其 1 像素邻域内的相邻亮度梯度判定，并按 4:2:0 色度支撑向相邻原生色度样点膨胀 1 个样本。guard 饱和度/色度细节在原生 UV 网格，guard 亮度细节在原始 Y 域。A/B 的 `format/width/height/frame_count/range/matrix` 由 pair reader 校验一致 |
| 流式约束 | 只通过 `isp_eval_pair_reader_next` 读取；**零堆分配**；不保留帧视图、不修改/释放源与像素、不关闭源；只读取 ROI 内像素，按各自帧的 `stride[0]` / `stride[1]` 步进，忽略行 padding |
| 失败语义 | 比较无法成立（开关未确认、A/B 不匹配、序列越界/缺帧、ROI 缺失/越界、非 NV12、多帧、读取/视图错误）或场景证据不足 → 返回 `ISP_EVAL_OK` + `UNVERIFIED` + 明确原因，并把全部指标置无效、副作用 `UNMEASURED`、note `not_measured: <reason>`；仅 API 误用（`out/input == NULL`）与加指标失败返回非 OK 错误码 |

ROI 名称仅为样本/约定建议；判定只看 `role = primary/guard`。

---

## 2. 指标总表（固定 9 项，ID/角色/方向/单位冻结）

| # | 指标 ID | role | direction | unit | 定义 |
|---|---|---|---|---|---|
| 1 | `primary_false_color` | `target` | `lower_is_better` | `C code` | 在 A 固定的亮度边缘掩码（§3.1）对应的原生 UV 样点上，A/B 各自色度偏离中性的幅度 RMS：`sqrt(Σ((U-128)²+(V-128)²) / 掩码样点数)` |
| 2 | `primary_luma_edge_strength` | `side_effect` | `higher_is_better` | `Y code` | primary ROI 内全部水平+垂直相邻亮度对的 RMS 梯度 `sqrt(ΣΔY² / 边数)`（各臂独立计算，与掩码无关） |
| 3 | `primary_mean_luma` | `side_effect` | `none` | `Y code` | primary ROI 全部亮度像素均值；用于压暗/提亮防误判 |
| 4 | `primary_edge_sample_fraction` | `side_effect` | `none` | `fraction` | 固定 A 掩码的边缘关联 UV 样点数 / 全部可评估 2×2 亮度块对应 UV 样点数 |
| 5 | `guard_color_detail` | `side_effect` | `higher_is_better` | `C code` | guard 映射到原生 UV 网格后水平+垂直邻接的 `sqrt(ΔU²+ΔV²)` RMS（真实彩色细节/色边锐度代理）；无证据时无效 `no_color_detail_evidence` |
| 6 | `guard_chroma_saturation` | `side_effect` | `higher_is_better` | `C code` | guard 原生 UV ≤4×4 分块均值向量的去偏/噪底门控确定性饱和度（§3.2）；缺 guard 无效 `missing_roi:guard` |
| 7 | `guard_chroma_saturation_floor` | `side_effect` | `none` | `C code` | guard 确定性饱和度估计的置信噪底；缺 guard 无效 `missing_roi:guard` |
| 8 | `guard_luma_detail` | `side_effect` | `higher_is_better` | `Y code` | guard ROI 亮度水平+垂直邻接差的 RMS；用于捕获亮度模糊代价 |
| 9 | `guard_mean_luma` | `side_effect` | `none` | `Y code` | guard ROI 亮度均值；用于全图压暗/提亮防误判 |

`unit = C code` / `Y code` 为原始 8-bit 代码值域单位；`fraction` 为无量纲 `[0,1]`。所有有效指标值均为有限 `double`；无效指标必填 `invalid_reason`。`delta = b - a` 由 core 统一报告，CSV 不输出百分比。

---

## 3. 冻结的单帧分析算法

A 为 OFF/基线臂，B 为 ON/候选臂。必须恰好消费一个计分帧（`frame_index == start_frame`，`is_warmup == false`），视图为 NV12 且宽高匹配源信息。

### 3.1 原生色度位置与亮度边缘对应（A 固定掩码）

primary ROI 为全分辨率亮度坐标 `[x, x+width) × [y, y+height)`。本模块只评估其完整落在 ROI 内的 2×2 亮度块：

```
cx_min = (x + 1) / 2          (ceil(x/2))
cx_max = (x + width - 2) / 2  (floor((x+width-2)/2))
cy_min = (y + 1) / 2
cy_max = (y + height - 2) / 2
```

每个 `(cx,cy)` 对应原生 UV 采样点 `(cx,cy)`（UV 偏移 `cy*stride_uv + 2*cx`）和 2×2 亮度块 `[2cx,2cx+1] × [2cy,2cy+1]`。ROI 原点/尺寸为奇数时，只忽略不能构成完整 2×2 块的边界 UV 样点，不读取 ROI 外像素。

对每个 `(cx,cy)` 的 2×2 亮度块 `[2cx,2cx+1] × [2cy,2cy+1]`：

1. **局部亮度边缘强度**（只用 A 臂，B 不参与掩码选择）：取该 2×2 块外扩 1 个亮度像素并截断在 primary ROI 内的窗口 `x0=max(roi.x, 2cx-1), x1=min(roi.x+roi.width-1, 2cx+2)`（`y` 同理），计算窗口内所有水平+垂直相邻亮度对的最大绝对梯度 `g_A=max|ΔY|`。该窗口同时覆盖块内边缘（1px 条纹/棋盘）和块边界上的边缘（2×2 块棋盘、与 2×2 色度网格对齐或错开 1 像素的边界），因此不依赖边缘相位（对齐色度格点或偏移 1 像素）与方向（水平/垂直/对角/网纹）。
2. **原始边缘样点**：`g_A >= 24.0 Y code` 记该原生色度块为原始 luma-edge cell。
3. **边缘关联掩码**：4:2:0 色度样点覆盖 2×2 亮度足迹，边缘相关假色/串色可扩散到紧邻的 1 个原生色度样点；在原生色度格点（`[cx_min,cx_max] × [cy_min,cy_max]`）上对原始边缘样点做 8 邻域膨胀 1 格，得到固定 A 掩码。所有 primary ROI 的掩码样点计入 `edge_cells`，全部完整 2×2 块计入 `total_cells`；掩码内的 A/B 原生 UV 样点累加 `(U-128)²+(V-128)²`。
4. **边缘保留指标**：`primary_luma_edge_strength` 独立遍历 primary ROI 全部水平+垂直相邻亮度对，按边数池化计算各臂 RMS 邻接梯度（不依赖固定掩码）；`primary_mean_luma` 仍为 primary ROI 全部亮度像素均值。所有 primary ROI 的样点/边按样点数或边数统一池化。

`primary_false_color` 为掩码内色度偏差幅度 RMS（C code）；`primary_edge_sample_fraction = edge_cells / total_cells`（A/B 同 mask 同分母，所以 A/B 值相同）。

该定义直接体现“原生色度位置 + 亮度边缘对应”：落在远离亮度边缘（超过 1 个原生色度样本支撑）的平坦区色偏不计入目标；只有与 A 侧真实亮度边缘对应的 UV 样点才进入假色统计。v0.3 合成样本 `synthetic_false_color` 的 primary 为 2×2 黑白块网纹（Y=40/192 各 1152 像素）且块边界恰好落在 2×2 色度格点边界上；旧版只在 2×2 块内求 `max-min` 得到 0/576 个边缘样点而误报 `insufficient_neutral_edges`。改用上述局部窗口最大相邻梯度（保持 24 Y code 阈值不变）+ 1 样本色度支撑后，576/576 样点进入掩码，A/B 假色目标 22.6274→0 C code，修复的是检测器原理缺陷（不是放宽阈值或特判样本）。

### 3.2 辅助诊断与 guard 确定性饱和度/色度细节

- `primary_mean_luma`：遍历 primary ROI 全部亮度像素取均值。
- `guard_luma_detail` / `guard_mean_luma`：遍历 guard ROI 亮度像素与 ROI 内水平/垂直邻接对，`RMS ΔY` 与均值。
- `guard_color_detail`：guard ROI 映射到原生 UV 矩形 `cx0=x/2, cx1=(x+w-1)/2, cy0=y/2, cy1=(y+h-1)/2`；累加矩形内水平+垂直邻接的 `ΔU²+ΔV²`，`sqrt(Σ/边数)`；无边时无样本。
- `guard_chroma_saturation` / `_floor`：对同一 UV 矩形：
  1. 邻接 `|ΔU|`、`|ΔV|` 256-bin 直方图取中位数，`σ=m/0.95`（无邻接对时 `σ=0`）。
  2. ≤4×4 UV 样点分块（`ceil(cw/4) × ceil(ch/4)` 等分），块均值向量 `m=(meanU-128, meanV-128)`，`r²=|m|²`，`n=块样点数`，`noise_var=(σ_U²+σ_V²)/n`，`floor=3·sqrt(noise_var)`。
  3. `r² > floor²` 时 `g=sqrt(max(0, r²-noise_var))`，否则 `g=0`。
  4. `sat=Σ(n·g)/Σn`，`floor=Σ(n·floor)/Σn`。

---

## 4. 证据、判定、副作用与防误判

### 4.1 异常与证据不足（绝不判提升）

| 情况 | 结果 |
|---|---|
| 缺 `primary` / ROI 越界 / 开关未确认 / A-B 不匹配 / 序列越界 / 缺源 | `pair_reader_open` 失败 → 全部指标无效 + `UNVERIFIED`，保留 `err.message` |
| 非 NV12 | `unsupported_format:expected_nv12:got=<format>` → 全部指标无效 + `UNVERIFIED` |
| `frame_count != 1` | `unsupported_frame_count:expected_1:got=<n>` → 全部指标无效 + `UNVERIFIED` |
| primary ROI 亮度宽或高 `< 4` | `primary_too_small:roi=<name>:min_4x4_luma` → 全部指标无效 + `UNVERIFIED` |
| primary 可评估 2×2 块为空，或 A 侧边缘关联掩码样点数 `< 4` | `scene_not_triggered:insufficient_neutral_edges` → 全部指标无效 + `UNVERIFIED`（无足够黑白边缘证据，不判提升） |
| A 侧 `primary_false_color < 1.0 C code` | `scene_not_triggered:no_false_color_evidence` → 全部指标无效 + `UNVERIFIED`（即使 B 更中性也不判提升） |
| 缺 `guard` ROI | 目标指标照常计算；5 项 guard 指标无效 `missing_roi:guard`；副作用 `UNMEASURED`；目标改善由 core 拦为 `UNVERIFIED`/`side_effect_not_measured` |
| guard 存在但饱和度证据（`sat_A>=4.0` 且 `sat_A>=floor_A`）或色度细节证据（有邻接且 `guard_color_detail(A)>=1.0`）不成立 | `guard_color_detail` 无效 `no_color_detail_evidence`；其他 guard 诊断量可报告实测值（guard luma 无邻接对时无效 `no_luma_detail_samples`）；副作用 `UNMEASURED`（not clean） |

### 4.2 目标判定（仅看 `primary_false_color`）

A 侧证据有效（边缘样点数 ≥4 且 `a >= 1.0 C code`）后：

```
gain = a - b
loss = b - a
if gain >= 0.25 C code and gain / a >= 0.10: base = IMPROVED
elif loss >= 0.25 C code and loss / a >= 0.10: base = WORSE
else: base = NO_SIGNIFICANT_CHANGE
```

A/B 完全相同 → 目标无变化、副作用 `CLEAN`、`no_significant_change`，绝不判改善。

### 4.3 副作用代价与防误判

| 检查 | 触发条件（项目经验阈值） | 说明 |
|---|---|---|
| 亮度漂移 `mean_shift` | `|primary_mean_b - primary_mean_a| > 2.0` 或（guard 存在时）`|guard_mean_b - guard_mean_a| > 2.0` Y code | 防整图/区域压暗或提亮假提升 |
| 主区亮度边缘损失 `edge_cost` | `edge_A - edge_B >= 1.0 Y code` 且相对损失 `>= 10%` | 防整图/主区模糊，假色指标不能靠抹掉边缘下降 |
| guard 彩度细节损失 `detail_cost` | 要求 guard 证据有效，且 `detail_A - detail_B >= 0.5 C code` 且 `>= 12%` | 防整图/guard 色度模糊；真实彩边细节必须保留 |
| guard 亮度细节损失 `luma_detail_cost` | guard 存在、有亮度邻接且 `guard_luma_detail(A) >= 2.0 Y code`，且损失 `>= 0.5 Y code` 且 `>= 12%` | 防 guard 真实纹理/边缘被亮度模糊 |
| guard 饱和度损失 `sat_cost` | 饱和度证据有效，且 `sat_A - sat_B >= 1.0 C code` 且 `>= 15%` | 防整图去色/真彩色细节褪色被当作去假色 |

`any_cost = mean_shift || edge_cost || detail_cost || luma_detail_cost || sat_cost`。副作用状态：

1. `any_cost` → `COST`；note 以 `side_effect_cost:` 开头列出触发的 `luma_level_shift=`、`primary_luma_edge_loss=`、`guard_color_detail_loss=`、`guard_luma_detail_loss=`、`guard_chroma_saturation_loss=`；缺 guard/无证据时附加 `missing_roi:guard;` / `no_color_detail_evidence;`。
2. 否则缺 guard → `UNMEASURED`（`missing_roi:guard`）。
3. 否则无有效彩色细节证据 → `UNMEASURED`（`no_color_detail_evidence`）。
4. 否则 → `CLEAN`；note 以 `color_detail_present:` 开头列出边缘损失、色度细节损失、饱和度损失与亮度漂移。

**压暗/提亮防误判（anti-misjudgment）**：若基础 `target_outcome == IMPROVED` 且 `mean_shift`，模块调用 `set_unverified("anti_misjudgment:luma_level_shift")`，`target_outcome=INCONCLUSIVE`，副作用保持 `COST`，最终 `UNVERIFIED`。

其余组合由 core `finalize` 生成：目标改善 + 代价（整图/guard 模糊或去色）→ `improved_with_cost`；目标无变化 + 代价 → `worse`（`side_effect_cost_without_target_improvement`）；目标改善 + 副作用未测 → `unverified`（`side_effect_not_measured`）；目标变差 → `worse`。

---

## 5. 阈值清单（项目经验值，不是标准）

常量冻结于 `src/false_color/false_color.c` 顶部：

| 常量 | 值 | 单位 | 用途 |
|---|---|---|---|
| `FALSE_COLOR_MIN_PRIMARY_SIDE` | `4` | 像素 | primary ROI 最小宽/高 |
| `FALSE_COLOR_EDGE_MIN` | `24.0` | Y code | 2×2 块外扩 1 像素窗口内最大相邻亮度梯度达到即判为原始边缘样点（阈值未放宽） |
| `FALSE_COLOR_MIN_EDGE_SAMPLES` | `4` | UV 样点 | 目标有效所需最小 A 侧边缘关联掩码样点数（含 1 个原生色度样本支撑） |
| `FALSE_COLOR_MIN_EVIDENCE` | `1.0` | C code | A 侧假色幅度最小有效证据；低于即 `scene_not_triggered:no_false_color_evidence` |
| `FALSE_COLOR_TARGET_ABS_MIN` | `0.25` | C code | 目标显著变化最小绝对差 |
| `FALSE_COLOR_TARGET_REL_MIN` | `0.10` | ratio | 目标显著变化最小相对差（10%） |
| `FALSE_COLOR_MEAN_SHIFT_MAX` | `2.0` | Y code | primary/guard 平均亮度漂移门限（严格大于触发） |
| `FALSE_COLOR_EDGE_LOSS_ABS` | `1.0` | Y code | primary 亮度边缘损失绝对门限 |
| `FALSE_COLOR_EDGE_LOSS_REL` | `0.10` | ratio | primary 亮度边缘损失相对门限（10%） |
| `FALSE_COLOR_DETAIL_MIN` | `1.0` | C code | guard 彩度梯度最小有效基线 |
| `FALSE_COLOR_LUMA_DETAIL_MIN` | `2.0` | Y code | guard 亮度细节代价所需最小基线 |
| `FALSE_COLOR_DETAIL_LOSS_ABS` | `0.5` | C code/Y code | guard 色度/亮度细节损失绝对门限 |
| `FALSE_COLOR_DETAIL_LOSS_REL` | `0.12` | ratio | guard 色度/亮度细节损失相对门限（12%） |
| `FALSE_COLOR_SAT_MIN` | `4.0` | C code | guard 彩色细节饱和度证据最小确定性饱和度（还须 ≥ 噪底） |
| `FALSE_COLOR_SAT_LOSS_ABS` | `1.0` | C code | guard 饱和度损失绝对门限 |
| `FALSE_COLOR_SAT_LOSS_REL` | `0.15` | ratio | guard 饱和度损失相对门限（15%） |
| `FALSE_COLOR_SAT_BLOCK` | `4` | UV sample | 确定性饱和度最大分块边长 |
| `FALSE_COLOR_SAT_CONF_K` | `3.0` | ratio | 置信噪底乘子 |
| `FALSE_COLOR_DIFF_MEDIAN_TO_SIGMA` | `0.95` | ratio | 邻接差中位数到噪声 σ 的标定系数 |

---

## 6. 限制与边界

1. **只声明输出症状**：本模块只看 NV12 输出上原生 UV 与亮度边缘对应的假色幅度，不能从 4:2:0 输出证明去马赛克/Bayer/传感器原因，也不能区分假色、压缩色度伪影、色差或场景真实细色；结论必须表述为“输出假色症状变化”。
2. **primary 内容假设**：primary 应为黑白/中性高对比网纹（亮度边缘明确、理想无色），且 A 侧存在可测假色（≥1.0 C code、≥4 个边缘关联样点）；否则按 `scene_not_triggered` 判 `UNVERIFIED`，不把“原本没有假色”视作改善证据。亮度梯度低于 24 Y code 的低对比纹理仍不触发（测试覆盖 20 与 24 边界）。
3. **A 固定掩码限制**：边缘位置只由 A 的局部亮度梯度（2×2 块外扩 1 像素）及 1 个原生色度样本支撑决定；B 新增边缘或只在 A 非边缘/支撑外位置产生的假色不进入目标统计（只能通过 guard 与亮度边缘损失间接约束）；A 侧亮度边缘被严重模糊时 B 可能不再有清晰边缘，但固定掩码仍按 A 位置读取 UV 并单独以 `primary_luma_edge_strength`（primary ROI 全局 RMS 邻接梯度）/`edge_cost` 记录模糊代价。距任何 luma 边缘超过 1 个原生色度样本的平坦区真实颜色/偏色不会被当作假色统计。
4. **全局零均值/均匀假色**：目标为色度偏离中性的 RMS，任意色度偏置（含轻微整体色偏）都会计入；若 primary 不是中性区域，真实颜色可能被误当作假色，需按约定选用黑白网纹 ROI。
5. **防误判边界**：整图/guard 模糊通过 `guard_color_detail`/`guard_luma_detail`/`primary_luma_edge_strength` 代价识别；整图去色通过 `guard_chroma_saturation` 代价识别；整图压暗/提亮通过主/guard 均值漂移 >2.0 判 `anti_misjudgment:luma_level_shift`（`unverified`）。但只作用于 primary 的局部色度模糊/局部去色若无亮度边缘损失可能不触发代价，单帧输出无法与真实假色抑制区分；阈值触发依赖 guard 的彩色细节内容。
6. **guard 有效性保守**：只有同时存在确定性彩色饱和度（≥4.0 且 ≥噪底）与可测色度梯度（≥1.0 C code）才认为 guard 彩色细节可测；低饱和、灰阶、纯色平坦或 1×1/过小 guard 会得到 `UNMEASURED`/`no_color_detail_evidence`，即使真实画质可能没问题。
7. **测量域与单帧限制**：只处理原始 8-bit Y/U/V 码值，不做 range 展开或 RGB 转换；不同 range/matrix 的绝对 C 码值不可跨案例比较（A/B 已由 pair reader 强制一致）。仅支持 `frame_count == 1`；多帧直接 `UNVERIFIED`。阈值为项目经验值，真机数据需重新标定并同步实现/文档/测试。

---

## 7. 测试覆盖与自测

`tests/false_color/test_false_color.c` 只使用内存 NV12/RGB24 源，不依赖 `src/io`、不写文件。覆盖：

- 改善（无代价）：64×48 NV12，primary 32×32 为 40/200 黑白棋盘，A 侧原生 UV 假色交替 `±(20,15)`（幅度 25.0 C code），B 侧设为中性 128；guard 32×48 真实四色条+亮度棋盘；期望 `improved`/`clean`，9 项指标角色/方向/单位与模块 token 断言；
- 无变化（逐字节拷贝 → `no_significant_change`/`clean`，所有 delta=0）；变差（A 10→B 25 → `worse`）；
- 改善有代价：整帧 UV×0.70 去色（`guard_chroma_saturation_loss` + 色度细节损失）与仅 guard 亮度 3×3 模糊（`guard_luma_detail_loss`）→ `improved_with_cost`；
- 防整图压暗：B 去除假色同时整帧 Y−25 → `anti_misjudgment:luma_level_shift`/`unverified`/`cost`；
- 防整图模糊：整帧 Y+UV 3×3 盒式模糊使目标假色大幅下降，但主区亮度边缘损失与 guard 细节损失触发 `COST` → `improved_with_cost`，绝不 `improved`；
- 防去色无目标变化：仅 guard UV×0.70 → 目标不变 + `COST` → `worse`（`side_effect_cost_without_target_improvement`）；
- 原生色度+亮度边缘对应与色度支撑：primary 为单条竖直亮度阶跃 x=15/16（40/200），仅 x=14/15 两侧原生色度格点 cx7,8 为原始边缘格点，膨胀 1 样本后掩码 cx6..9 共 64/256 样点（`edge_sample_fraction=0.25`）；移除远平坦区 cx0..5/cx10..15 的假色目标保持 25.0 不变，仅移除掩码区假色目标降到 0 → `improved`；
- 不同位置/方向/相位：96×64 精确复刻合成样本 ROI `neutral_edges(8,8,48,48)`/`color_detail(64,8,24,48)`（Y=40/192 网纹、UV=112/144 假色）得 target 22.6274→0、`edge_sample_fraction=1`、`improved`/`clean`；覆盖 2×2 网纹对齐/偏移 1 亮度像素相位、水平/垂直 1px 边、对角阶跃边，以及奇偶坐标边界（split_x=16/15 与 split_y=16/15 分别对应掩码比例 0.25/0.1875/0.25/0.1875）；强/弱假色强度（幅度 2.828/50 C code）、亮/暗块色度相位（单相位 RMS 13.0，反转相位同值 13.0）均有效；
- 边界内存安全：primary ROI 置于帧右下边界 `(32,16,32,32)` 且访问器裁剪在 ROI 内；平坦亮度 + 高反差 padding 哨兵（0xFF/0x00）下仍为 `insufficient_neutral_edges`/`unverified`（padding 未被当作亮度边缘），真实 2×2 网纹时紧凑 stride 与 padded stride 全部 9 项指标逐项一致（`1e-12`）；
- 无边缘与阈值边界：平坦亮度 primary（含奇数 ROI 原点）、20 Y code 低对比阶跃均保持 `scene_not_triggered:insufficient_neutral_edges`/`unverified` 全部指标无效；24 Y code 阶跃恰好触发并判 `improved`；仅模糊 primary 亮度边缘（保留假色）触发 `primary_luma_edge_loss` 代价且目标无变化时判 `worse`，不把误伤当无变化；
- 证据不足：缺 guard、guard 灰度无彩色细节（`no_color_detail_evidence`）、primary 无亮度边缘、primary 有边缘但 A 无假色、1×1 guard 均 `UNVERIFIED`/全部无效或 `side_effect_not_measured`；
- 异常边界：primary 3×3 过小、4×4 奇数原点仅 1 个完整块（不足 4 边缘样点）、15/30 奇数原点尺寸正常路径、ROI 越界、多帧、`switch_confirmed=no`、源截断、RGB24、缺 arm_a、帧视图尺寸不匹配、非法 stride 视图、API 空指针；
- padded stride 与预热：紧凑 stride 64/64 vs padded A(72/68)/B(76/70) 与混合 stride，padding 哨兵 0x11/0x22/0xA5/0x00/0xFF，所有 9 项指标 A/B 值一致（`1e-12`）且 verdict 一致；`warmup_frames=1` 预热垃圾帧被跳过，指标与单帧夹具一致。

**真实公共接口验证**（公共枚举 `ISP_EVAL_MODULE_FALSE_COLOR=15`、原型、顶层模块流与 `isp_eval_synth_optics` 均已合入）：

- 全量构建零告警；`ctest -R false_color.analysis` 通过，直接运行 `false_color: 535 checks passed`；
- 真实 CLI 运行生成器样本（`isp_eval_synth_optics --out build/generated_optics` + `isp_eval run`）：
  - `synthetic_false_color`：`verdict: improved`、`verdict_reason: target_improved`、`side_effect: clean`；`primary_false_color 22.6274→0 C code`，`primary_luma_edge_strength 106.331→106.331`，`primary_edge_sample_fraction 1→1`，guard 彩条饱和度/色度细节保持；
  - `synthetic_false_color_sidefx`：`verdict: improved_with_cost`、`side_effect: cost`；note `side_effect_cost: guard_color_detail_loss=100.0%(A=38.48 B=0.00); guard_chroma_saturation_loss=100.0%(A=35.8 B=0.0);`；
  - `synthetic_false_color_nochange`：`verdict: no_significant_change`、`side_effect: clean`，所有指标 delta=0。

---

## 8. 集成现状与联调边界

- 本模块实现位于 `src/false_color/**`、`tests/false_color/**`、`docs/false_color.md`。公共枚举 `ISP_EVAL_MODULE_FALSE_COLOR=15`、原型、顶层 `ISP_EVAL_MODULE_STREAMS` 与 `isp_eval_synth_optics` 已登记并合入；`tests/qa_optics` 已覆盖 `primary=neutral_edges` 与 `guard=color_detail` 的正常/负例与报告字段。
- 真机素材需另行采集同源 OFF/ON 输出并复核 24 Y code 边缘阈值、1 色度样本支撑与各经验门限（当前结论均为合成自检，不代表真机画质）。
