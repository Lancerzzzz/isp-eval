# pfc 评估器（`isp_eval_eval_pfc`）冻结分析定义

本文档冻结 `src/pfc` 中 `isp_eval_eval_pfc` 的输入约定、ROI 语义、原生色度/亮度边缘对应、紫边投影定义、经验阈值、防误判规则与限制。实现位于 `src/pfc/pfc.c`，测试位于 `tests/pfc/test_pfc.c`，构建目标 `isp_eval_pfc` / `isp_eval_test_pfc`，CTest 名 `pfc.analysis`。

> 本文档只描述**项目内部冻结约定**；所有阈值均为**项目经验值，不是行业标准、规范或真机画质验收门限**。本模块只测**单帧同源 NV12 输出的紫边症状**，不读取 RAW/Bayer、不推断镜头/传感器根因，也不能仅凭 4:2:0 输出证明 Bayer 域原因。

---

## 1. 输入范围与前置条件

| 项 | 约定 |
|---|---|
| 入口函数 | `isp_eval_status isp_eval_eval_pfc(const isp_eval_eval_input *input, isp_eval_module_result *out, isp_eval_error *err)`，结果 `module = ISP_EVAL_MODULE_PFC`（清单 token `pfc`） |
| 格式 | 仅 NV12 8-bit（`ISP_EVAL_PIX_NV12`）；非 NV12 → `UNVERIFIED`，原因 `unsupported_format:expected_nv12:got=<format>` |
| 帧数 | 仅单帧：`manifest->frame_count == 1`；否则 `UNVERIFIED`，原因 `unsupported_frame_count:expected_1:got=<n>`。支持 `warmup_frames >= 0`：预热帧跳过，只分析唯一计分帧 |
| 必需 ROI | ≥1 个 `primary`（约定命名 `fringe`）：亮暗边界附近的紫色镶边区；每个 primary ROI 亮度宽高均 ≥ 4，否则 `primary_too_small:roi=<name>:min_4x4_luma` → 全部指标无效 + `UNVERIFIED`。缺 primary/越界由 `pair_reader_open` 统一拒绝并保留原因 |
| 副作用 ROI | ≥1 个 `guard`（约定命名 `purple`）：真实紫色物体。缺失 → 副作用 `UNMEASURED`（`missing_roi:guard`）；存在但缺少紫色物体证据（A 侧确定性紫色饱和度 `< 4.0`、低于噪底，或 guard 有效样点 `< 4` 个 / 像素 `< 4` 个）→ `UNMEASURED`（`no_purple_guard_evidence`），绝不假报 `CLEAN` |
| 必需参考 | 无（不读取任何 `ref.*`） |
| 分析域 | primary 目标在**原生 UV 采样网格**原始 8-bit U/V 码值域（中性 128，不插值/不按 range 缩放）；亮暗边缘由对应 2×2 亮度块及其 1 像素邻域内的相邻亮度梯度判定，并按 4:2:0 色度支撑向相邻原生色度样点膨胀 1 个样本。guard 紫色饱和度/色度细节在原生 UV 网格，guard 亮度细节在原始 Y 域。A/B 的 `format/width/height/frame_count/range/matrix` 由 pair reader 校验一致 |
| 流式约束 | 只通过 `isp_eval_pair_reader_next` 读取；**零堆分配**；不保留帧视图、不修改/释放源与像素、不关闭源；只读取 ROI 内像素，按各自帧的 `stride[0]` / `stride[1]` 步进，忽略行 padding |
| 失败语义 | 比较无法成立（开关未确认、A/B 不匹配、序列越界/缺帧、ROI 缺失/越界、非 NV12、多帧、读取/视图错误）或场景证据不足 → 返回 `ISP_EVAL_OK` + `UNVERIFIED` + 明确原因，并把全部指标置无效、副作用 `UNMEASURED`、note `not_measured: <reason>`；仅 API 误用（`out/input == NULL`）与加指标失败返回非 OK 错误码 |

ROI 名称仅为样本/约定建议；判定只看 `role = primary/guard`。

---

## 2. 指标总表（固定 9 项，ID/角色/方向/单位冻结）

| # | 指标 ID | role | direction | unit | 定义 |
|---|---|---|---|---|---|
| 1 | `primary_purple_fringe` | `target` | `lower_is_better` | `C code` | 在 A 固定亮度边缘掩码（§3.1）对应的原生 UV 样点上，A/B 各自**紫色轴投影**的 RMS：`du=U-128, dv=V-128`；当 `du>0 && dv>0` 时 `p=(du+dv)/√2`，否则 `p=0`；`sqrt(Σp² / 掩码样点数)` |
| 2 | `primary_luma_edge_strength` | `side_effect` | `higher_is_better` | `Y code` | primary ROI 内全部水平+垂直相邻亮度对的 RMS 梯度 `sqrt(ΣΔY² / 边数)`（各臂独立计算，与掩码无关） |
| 3 | `primary_mean_luma` | `side_effect` | `none` | `Y code` | primary ROI 全部亮度像素均值；用于压暗/提亮防误判 |
| 4 | `primary_edge_sample_fraction` | `side_effect` | `none` | `fraction` | 固定 A 掩码的边缘关联 UV 样点数 / 全部可评估 2×2 亮度块对应 UV 样点数 |
| 5 | `guard_purple_saturation` | `side_effect` | `higher_is_better` | `C code` | guard 原生 UV ≤4×4 分块均值向量的紫色轴投影，经噪底门控与噪声方差去偏后的样点加权确定性紫色饱和度（§3.2） |
| 6 | `guard_purple_saturation_floor` | `side_effect` | `none` | `C code` | guard 确定性紫色饱和度的置信噪底 |
| 7 | `guard_color_detail` | `side_effect` | `higher_is_better` | `C code` | guard 原生 UV 矩形水平+垂直邻接的 `sqrt(ΔU²+ΔV²)` RMS（真实彩色细节/色边锐度代理） |
| 8 | `guard_luma_detail` | `side_effect` | `higher_is_better` | `Y code` | guard ROI 亮度水平+垂直邻接差的 RMS；用于捕获亮度模糊代价 |
| 9 | `guard_mean_luma` | `side_effect` | `none` | `Y code` | guard ROI 亮度均值；用于全图压暗/提亮防误判 |

`unit = C code` / `Y code` 为原始 8-bit 代码值域单位；`fraction` 为无量纲 `[0,1]`。所有有效指标值均为有限 `double`；无效指标必填 `invalid_reason`。`delta = b - a` 由 core 统一报告，CSV 不输出百分比。

---

## 3. 冻结的单帧分析算法

A 为 OFF/基线臂，B 为 ON/候选臂。必须恰好消费一个计分帧（`frame_index == start_frame`，`is_warmup == false`），视图为 NV12 且宽高匹配源信息。

### 3.1 原生色度位置与亮暗边缘对应（A 固定掩码）

primary ROI 为全分辨率亮度坐标 `[x, x+width) × [y, y+height)`。本模块只评估其完整落在 ROI 内的 2×2 亮度块：

```
cx_min = (x + 1) / 2          (ceil(x/2))
cx_max = (x + width - 2) / 2  (floor((x+width-2)/2))
cy_min = (y + 1) / 2
cy_max = (y + height - 2) / 2
```

每个 `(cx,cy)` 对应原生 UV 采样点 `(cx,cy)` 与 2×2 亮度块 `[2cx,2cx+1] × [2cy,2cy+1]`；ROI 奇数原点/尺寸时忽略不能构成完整 2×2 块的边界 UV 样点。对每个 `(cx,cy)`：

1. **局部亮度边缘强度**（只用 A 臂，B 不参与掩码选择）：取该 2×2 块外扩 1 个亮度像素并截断在 primary ROI 内的窗口 `x0=max(roi.x, 2cx-1), x1=min(roi.x+roi.width-1, 2cx+2)`（`y` 同理），计算窗口内所有水平+垂直相邻亮度对的最大绝对梯度 `g_A=max|ΔY|`。该窗口同时覆盖块内边缘和块边界上的边缘（含亮暗边界落在偶数/奇数坐标、与 2×2 色度格点对齐或错开 1 像素的情况），因此不依赖边缘相位与方向（垂直/水平/对角）。
2. **原始边缘样点**：`g_A >= 24.0 Y code` 记为原始亮暗边缘格点。
3. **边缘关联掩码**：4:2:0 色度样点覆盖 2×2 亮度足迹，边缘紫边可占据紧邻边界的 1–2 个原生色度样本（v0.3 样本中 4px 紫边跨 2 个原生色度样本）；在原生色度格点（`[cx_min,cx_max] × [cy_min,cy_max]`）上对原始边缘样点做 8 邻域膨胀 1 格，得到固定 A 掩码。所有 primary ROI 的掩码样点计入 `edge_cells`，全部完整 2×2 块计入 `total_cells`；从 A/B 读取掩码内原生 UV 样点，按紫色轴投影定义计算 `pA`、`pB` 并累加平方。
4. **边缘保留指标**：`primary_luma_edge_strength` 独立遍历 primary ROI 全部水平+垂直相邻亮度对，按边数池化计算各臂 RMS 邻接梯度（不依赖固定掩码）；`primary_mean_luma` 仍为 primary ROI 全部亮度像素均值。所有 primary ROI 按样点数/边数统一池化。

`primary_purple_fringe` 为边缘关联掩码上紫色投影 RMS（C code）。采用“双正分量”紫色轴投影是为了只统计偏紫/品红方向（`Cb` 与 `Cr` 均高于中性 128）的镶边，不把绿色/青色/纯蓝等其他边缘色计为紫边；`du,dv` 均在原始 8-bit 码值域计算，不做 limited→full 缩放。

v0.3 合成样本 `synthetic_pfc` 的 primary 为 96×64 中 48×48 区域（ROI 8,8,48,48）：亮暗边界在 x=31/32（恰好与 2×2 色度格点边界对齐），Y=32/224 各 1152 像素；A 侧窄紫边在暗侧 x=28..31（原生 UV cx14,15 × 24 行 = 48 个非中性样点，U=150,V=164，`du=22,dv=36`，紫色投影 58/√2≈41.012 C code）。旧版只在 2×2 块内求范围得到 0/576 个边缘样点而误报 `insufficient_edge_samples`；改用上述局部窗口最大相邻梯度（保持 24 Y code 阈值不变）+ 1 样本色度支撑后，原始边缘格点 cx15,16（48 个）膨胀为掩码 cx14..17（96/576 样点，`edge_sample_fraction=1/6`），48 个紫边样点全部落入掩码，紫边目标 RMS = 41.012×√(48/96)=29.0 C code，B 清中性后为 0。修复的是检测器原理缺陷（不是放宽阈值或特判样本）。

### 3.2 辅助诊断与 guard 确定性紫色饱和度

- `primary_mean_luma`：遍历 primary ROI 全部亮度像素取均值。
- `guard_luma_detail` / `guard_mean_luma`：遍历 guard ROI 亮度像素与 ROI 内水平/垂直邻接对，`RMS ΔY` 与均值。
- `guard_color_detail`：guard ROI 映射到原生 UV 矩形 `cx0=x/2, cx1=(x+w-1)/2, cy0=y/2, cy1=(y+h-1)/2`；累加矩形内水平+垂直邻接 `ΔU²+ΔV²`，`sqrt(Σ/边数)`。
- `guard_purple_saturation` / `_floor`：对同一 UV 矩形：
  1. 邻接 `|ΔU|`、`|ΔV|` 256-bin 直方图取中位数，`σ=m/0.95`（无邻接对时 `σ=0`）。
  2. ≤4×4 UV 样点分块（`ceil(cw/4) × ceil(ch/4)` 等分）；块均值 `m=(meanU-128, meanV-128)`，`proj=(du+dv)/√2` 仅当块均值 `du>0 && dv>0`，否则 `proj=0`。
  3. 块样点数 `n`，投影噪声方差 `noise_var_proj=(σ_U²+σ_V²)/(2n)`，置信噪底 `floor=3·sqrt(noise_var_proj)`。
  4. 若 `proj > floor`，`g=sqrt(max(0, proj²-noise_var_proj))`，否则 `g=0`。
  5. `sat=Σ(n·g)/Σn`，`floor=Σ(n·floor)/Σn`；`sat_samples=Σn`。

只有 `sat_samples >= 4`、`guard 像素数 >= 4`、`sat_A >= 4.0 C code` 且 `sat_A >= floor_A` 时，guard 才具有效紫色物体证据；单像素/过小 guard 或非紫色物体（灰、绿、蓝等）不得作为有效保护证据。

---

## 4. 证据、判定、副作用与防误判

### 4.1 异常与证据不足（绝不判提升）

| 情况 | 结果 |
|---|---|
| 缺 `primary` / ROI 越界 / 开关未确认 / A-B 不匹配 / 序列越界 / 缺源 | `pair_reader_open` 失败 → 全部指标无效 + `UNVERIFIED`，保留 `err.message` |
| 非 NV12 | `unsupported_format:expected_nv12:got=<format>` → 全部指标无效 + `UNVERIFIED` |
| `frame_count != 1` | `unsupported_frame_count:expected_1:got=<n>` → 全部指标无效 + `UNVERIFIED` |
| primary ROI 亮度宽或高 `< 4` | `primary_too_small:roi=<name>:min_4x4_luma` → 全部指标无效 + `UNVERIFIED` |
| primary 可评估 2×2 块为空，或 A 侧边缘关联掩码样点数 `< 4` | `scene_not_triggered:insufficient_edge_samples` → 全部指标无效 + `UNVERIFIED` |
| A 侧 `primary_purple_fringe < 1.0 C code` | `scene_not_triggered:no_purple_fringe_evidence` → 全部指标无效 + `UNVERIFIED`（无有效紫边证据，B 即使更中性也不判提升） |
| 缺 `guard` ROI | 目标指标照常计算；5 项 guard 指标无效 `missing_roi:guard`；副作用 `UNMEASURED`；目标改善由 core 拦为 `UNVERIFIED`/`side_effect_not_measured` |
| guard 存在但无有效紫色物体证据（§3.2） | 紫色饱和度/噪底仍报告实测值；其他 guard 诊断量可报告实测值（无邻接对时对应细节指标无效 `no_luma_detail_samples`/`no_color_detail_samples`）；副作用 `UNMEASURED`（`no_purple_guard_evidence`，not clean） |

### 4.2 目标判定（仅看 `primary_purple_fringe`）

A 侧证据有效（边缘样点数 ≥4 且 `a >= 1.0 C code`）后：

```
gain = a - b
loss = b - a
if gain >= 0.5 C code and gain / a >= 0.10: base = IMPROVED
elif loss >= 0.5 C code and loss / a >= 0.10: base = WORSE
else: base = NO_SIGNIFICANT_CHANGE
```

A/B 完全相同 → 目标无变化、副作用 `CLEAN`、`no_significant_change`，绝不判改善。

### 4.3 副作用代价与防误判

| 检查 | 触发条件（项目经验阈值） | 说明 |
|---|---|---|
| 亮度漂移 `mean_shift` | `|primary_mean_b - primary_mean_a| > 2.0` 或（guard 存在时）`|guard_mean_b - guard_mean_a| > 2.0` Y code | 防整图/区域压暗或提亮假提升 |
| 主区亮暗边缘损失 `edge_cost` | `edge_A - edge_B >= 1.0 Y code` 且相对损失 `>= 10%` | 防整图/主区模糊抹平亮暗边界导致紫边“消失” |
| guard 紫色饱和度损失 `purple_cost` | 紫色物体证据有效，且 `sat_A - sat_B >= 1.0 C code` 且 `>= 15%` | 防整图去色/真实紫色物体褪色被当作去紫边 |
| guard 彩度细节损失 `detail_cost` | guard 存在、有 UV 邻接且 `guard_color_detail(A) >= 1.0 C code`，损失 `>= 0.5 C code` 且 `>= 12%` | 防整图/guard 色度模糊 |
| guard 亮度细节损失 `luma_detail_cost` | guard 存在、有亮度邻接且 `guard_luma_detail(A) >= 2.0 Y code`，损失 `>= 0.5 Y code` 且 `>= 12%` | 防 guard 真实纹理/边缘被亮度模糊 |

`any_cost = mean_shift || edge_cost || purple_cost || detail_cost || luma_detail_cost`。副作用状态：

1. `any_cost` → `COST`；note 以 `side_effect_cost:` 开头列出触发的 `luma_level_shift=`、`primary_luma_edge_loss=`、`guard_purple_saturation_loss=`、`guard_color_detail_loss=`、`guard_luma_detail_loss=`；缺 guard 或无紫色证据附加 `missing_roi:guard;` / `no_purple_guard_evidence;`。
2. 否则缺 guard → `UNMEASURED`（`missing_roi:guard`）。
3. 否则无紫色物体证据 → `UNMEASURED`（`no_purple_guard_evidence`）。
4. 否则 → `CLEAN`；note 以 `purple_object_present:` 开头列出边缘损失、紫色损失、彩度/亮度细节损失与亮度漂移。

**压暗/提亮防误判（anti-misjudgment）**：若基础 `target_outcome == IMPROVED` 且 `mean_shift`，模块调用 `set_unverified("anti_misjudgment:luma_level_shift")`，`target_outcome=INCONCLUSIVE`，副作用保持 `COST`，最终 `UNVERIFIED`。

其余组合由 core `finalize` 生成：目标改善 + 代价（整图/guard 模糊或去色）→ `improved_with_cost`；目标无变化 + 代价 → `worse`（`side_effect_cost_without_target_improvement`）；目标改善 + 副作用未测 → `unverified`（`side_effect_not_measured`）；目标变差 → `worse`。

---

## 5. 阈值清单（项目经验值，不是标准）

常量冻结于 `src/pfc/pfc.c` 顶部：

| 常量 | 值 | 单位 | 用途 |
|---|---|---|---|
| `PFC_MIN_PRIMARY_SIDE` | `4` | 像素 | primary ROI 最小宽/高 |
| `PFC_EDGE_MIN` | `24.0` | Y code | 2×2 块外扩 1 像素窗口内最大相邻亮度梯度达到即判为原始亮暗边缘样点（阈值未放宽） |
| `PFC_MIN_EDGE_SAMPLES` | `4` | UV 样点 | 目标有效所需最小 A 侧边缘关联掩码样点数（含 1 个原生色度样本支撑） |
| `PFC_MIN_EVIDENCE` | `1.0` | C code | A 侧紫边投影最小有效证据；低于即 `scene_not_triggered:no_purple_fringe_evidence` |
| `PFC_TARGET_ABS_MIN` | `0.5` | C code | 目标显著变化最小绝对差 |
| `PFC_TARGET_REL_MIN` | `0.10` | ratio | 目标显著变化最小相对差（10%） |
| `PFC_MEAN_SHIFT_MAX` | `2.0` | Y code | primary/guard 平均亮度漂移门限（严格大于触发） |
| `PFC_EDGE_LOSS_ABS` | `1.0` | Y code | primary 亮暗边缘损失绝对门限 |
| `PFC_EDGE_LOSS_REL` | `0.10` | ratio | primary 亮暗边缘损失相对门限（10%） |
| `PFC_GUARD_PURPLE_MIN` | `4.0` | C code | guard 紫色物体证据最小确定性紫色饱和度（还须 ≥ 噪底） |
| `PFC_MIN_GUARD_SAMPLES` | `4` | UV 样点 | guard 有效紫色证据所需最小 UV 样点数 |
| `PFC_MIN_GUARD_PIXELS` | `4` | 像素 | guard 有效紫色证据所需最小亮度像素数 |
| `PFC_PURPLE_LOSS_ABS` | `1.0` | C code | 紫色饱和度损失绝对门限 |
| `PFC_PURPLE_LOSS_REL` | `0.15` | ratio | 紫色饱和度损失相对门限（15%） |
| `PFC_DETAIL_MIN` | `1.0` | C code | guard 彩度细节代价所需最小基线 |
| `PFC_LUMA_DETAIL_MIN` | `2.0` | Y code | guard 亮度细节代价所需最小基线 |
| `PFC_DETAIL_LOSS_ABS` | `0.5` | C code/Y code | guard 彩度/亮度细节损失绝对门限 |
| `PFC_DETAIL_LOSS_REL` | `0.12` | ratio | guard 彩度/亮度细节损失相对门限（12%） |
| `PFC_SAT_BLOCK` | `4` | UV sample | 确定性紫色饱和度最大分块边长 |
| `PFC_SAT_CONF_K` | `3.0` | ratio | 置信噪底乘子 |
| `PFC_DIFF_MEDIAN_TO_SIGMA` | `0.95` | ratio | 邻接差中位数到噪声 σ 的标定系数 |

---

## 6. 限制与边界

1. **只声明输出症状**：本模块只看 NV12 输出上原生 UV 与亮暗边缘对应的紫色投影，不能从 4:2:0 输出证明镜头色散/传感器/Bayer 原因，也不能区分紫边、真实紫色细物、色差或压缩伪影；结论必须表述为“输出紫边症状变化”。
2. **紫色方向限定**：目标只统计 `du>0 && dv>0` 的紫色/品红方向；其他颜色边缘（绿边、青边、纯蓝/纯红边）投影为 0，不计入目标。若真实紫边在 limited 范围内极低幅度或偏色方向异常（如 V 低于中性），可能漏检并按 `scene_not_triggered` 转 `UNVERIFIED`，而不是误判改善。
3. **primary 内容假设**：primary 应包含明显亮暗边界（A 侧边缘关联样点 ≥4、局部相邻亮度梯度 ≥24 Y code）且 A 侧存在可测紫边（双正分量紫色投影 ≥1.0 C code）；否则 `UNVERIFIED`。平坦背景上的全局紫色偏色、距边缘超过 1 个原生色度样本支撑的真实紫色物体、以及非紫色（绿/青/蓝/红等）边缘色不作为紫边计入（测试覆盖 20 与 24 梯度边界及绿色/蓝青色反例）。
4. **A 固定掩码限制**：边缘位置只由 A 的局部亮度梯度（2×2 块外扩 1 像素）及 1 个原生色度样本支撑决定；B 在 A 非边缘/支撑外位置新产生的紫边不进入目标统计；B 模糊亮暗边界使紫边下降时，固定掩码仍按 A 位置统计并以 `primary_luma_edge_strength`（primary ROI 全局 RMS 邻接梯度）/`edge_cost` 记录代价。
5. **防误判边界**：整图/guard 模糊通过 `guard_color_detail`/`guard_luma_detail`/`primary_luma_edge_strength` 代价识别；整图去色/真实紫色物体褪色通过 `guard_purple_saturation` 损失代价识别；整图压暗/提亮通过主/guard 均值漂移 >2.0 判 `anti_misjudgment:luma_level_shift`（`unverified`）。若局部处理只作用于 primary 且不改变亮暗边界，单帧输出无法与真实紫边校正区分；阈值触发依赖 guard 紫色物体内容。
6. **guard 有效性保守**：只有 guard 足够大（≥4 像素且 ≥4 UV 样点）且 A 侧确定性紫色饱和度 ≥4.0、≥噪底时才认为紫色物体可测；过小 guard、非紫色物体、噪声主导的弱紫色块会得到 `UNMEASURED`/`no_purple_guard_evidence`。
7. **测量域与单帧限制**：只处理原始 8-bit Y/U/V 码值，不做 range 展开或 RGB 转换；`C code` 为 U/V 偏离 128 的码值域单位，不同 range/matrix 的绝对幅度不可跨案例比较（A/B 已由 pair reader 强制一致）。仅支持 `frame_count == 1`；多帧直接 `UNVERIFIED`。阈值为项目经验值，真机数据需重新标定并同步实现/文档/测试。

---

## 7. 测试覆盖与自测

`tests/pfc/test_pfc.c` 只使用内存 NV12/RGB24 源，不依赖 `src/io`、不写文件。覆盖：

- 改善（无代价）：64×48 NV12，primary 32×32 为 30/220 亮暗竖条（相邻水平梯度 190 Y code；全局 RMS 邻接梯度 190/√2≈134.350），A 侧原生 UV 交替强/弱紫色偏移 `(36,28)` 与 `(4,4)`（投影 RMS 精确 `sqrt(1040)≈32.249` C code），B 侧设为中性 128；guard 32×48 为紫色物体（多档紫色色条 + 亮度棋盘）；期望 `improved`/`clean`，9 项指标角色/方向/单位与模块 token 断言；
- 无变化（逐字节拷贝 → `no_significant_change`/`clean`，所有 delta=0）；变差（A 投影 √125≈11.18 → B √1241≈35.23 → `worse`）；
- 改善有代价：整帧 UV×0.70 去色（`guard_purple_saturation_loss` + 色度细节损失）与仅 guard 亮度 3×3 模糊（`guard_luma_detail_loss`）→ `improved_with_cost`；
- 防整图压暗：B 去除紫边同时整帧 Y−25 → `anti_misjudgment:luma_level_shift`/`unverified`/`cost`；
- 防整图模糊：整帧 Y+UV 3×3 盒式模糊使紫边投影下降（交替强/弱紫边被平均），但主区亮暗边缘损失与 guard 细节损失触发 `COST` → `improved_with_cost`，绝不 `improved`；
- 防去色无目标变化：仅 guard UV×0.70 → 目标不变 + `COST` → `worse`（`side_effect_cost_without_target_improvement`）；
- 原生色度+亮暗边缘对应与色度支撑：primary 为单条竖直亮暗阶跃 x=15/16（30/220），原生色度格点 cx7,8 为原始边缘格点，膨胀 1 样本后掩码 cx6..9 共 64/256 样点（`edge_sample_fraction=0.25`）；移除远平坦区（cx0..5、cx10..15）紫色偏色目标保持 35/√2≈24.749 不变，仅移除掩码区紫色目标降到 0 → `improved`；
- 样本相位与不同位置/方向：96×64 样本同几何（边界 x=31/32、ROI 8,8,48,48、4px 紫边跨 cx14,15 暗侧或 cx16,17 亮侧）两方向均精确检出紫边目标 29.0、`edge_sample_fraction=1/6` 并判 `improved`/`clean`；水平边界 y=15/16、错位奇边界 x=14/15（掩码 cx6..8，fraction=48/256）、对角边界均检出并判 `improved`/`clean`；
- 强度、颜色特异性与真实紫色物体：弱紫边 `(4,6)` 投影 10/√2≈7.071 与强紫边 `(22,36)` 投影 58/√2≈41.012 均有效；绿色 `(90,128)` 与蓝青 `(160,110)` 边缘色投影为 0 → `no_purple_fringe_evidence`/`unverified`；guard 为中性背景上局部 12×12 紫物体矩形时仍有有效紫色饱和度证据（clean 保留），褪色后触发 `guard_purple_saturation_loss` 代价 → `improved_with_cost`；
- 无边缘与阈值边界：平坦亮度 primary 带紫色偏色、20 Y code 低对比阶跃均保持 `insufficient_edge_samples`/`unverified` 全部指标无效；24 Y code 阶跃恰好触发并判 `improved`/`clean`；
- 边界内存安全：primary ROI 置于帧右下边界 `(32,16,32,32)` 且局部窗口裁剪在 ROI 内；平坦亮度 + 高反差 padding 哨兵（0xFF/0x00）下仍为 `insufficient_edge_samples`/`unverified`（padding 未被当作亮暗边缘），真实边界在 split_x=48 时紧凑 stride 与 padded stride 全部 9 项指标逐项一致（`1e-12`）、`edge_sample_fraction=0.25`、`improved`/`clean`；
- 证据不足：缺 guard、guard 绿色非紫色物体（`no_purple_guard_evidence`）、primary 无亮暗边缘（`scene_not_triggered:insufficient_edge_samples`）、primary 有边缘但 A 无紫边（`scene_not_triggered:no_purple_fringe_evidence`）、1×1 guard（样点不足，`side_effect_not_measured`）均 `UNVERIFIED`/全部无效或 `side_effect_not_measured`；
- 异常边界：primary 3×3 过小、4×4 奇数原点仅 1 个完整边缘样点、15/30 奇数原点尺寸正常路径、ROI 越界、多帧、`switch_confirmed=no`、源截断、RGB24、缺 arm_a、帧视图尺寸不匹配、非法 stride 视图、API 空指针；
- padded stride 与预热：紧凑 stride 64/64 vs padded A(72/68)/B(76/70) 与混合 stride，padding 哨兵 0x11/0x22/0xA5/0x00/0xFF，所有 9 项指标 A/B 值一致（`1e-12`）且 verdict 一致；`warmup_frames=1` 预热垃圾帧被跳过，指标与单帧夹具一致。

**真实公共接口验证**（公共枚举 `ISP_EVAL_MODULE_PFC=16`、原型、顶层模块流与 `isp_eval_synth_optics` 均已合入）：

- 全量构建零告警；`ctest -R pfc.analysis` 通过，直接运行 `pfc: 486 checks passed`；
- 真实 CLI 运行生成器样本（`isp_eval_synth_optics --out build/generated_optics` + `isp_eval run`）：
  - `synthetic_pfc`：`verdict: improved`、`verdict_reason: target_improved`、`side_effect: clean`；`primary_purple_fringe 29→0 C code`，`primary_luma_edge_strength 19.8033→19.8033`，`primary_edge_sample_fraction 0.166667→0.166667`，`guard_purple_saturation 65.0538→65.0538`；
  - `synthetic_pfc_sidefx`：`verdict: improved_with_cost`、`side_effect: cost`；note `side_effect_cost: guard_purple_saturation_loss=100.0%(A=65.1 B=0.0);`；
  - `synthetic_pfc_nochange`：`verdict: no_significant_change`、`side_effect: clean`，所有指标 delta=0。

---

## 8. 集成现状与联调边界

- 本模块实现位于 `src/pfc/**`、`tests/pfc/**`、`docs/pfc.md`。公共枚举 `ISP_EVAL_MODULE_PFC=16`、原型、顶层 `ISP_EVAL_MODULE_STREAMS` 与 `isp_eval_synth_optics` 已登记并合入；`tests/qa_optics` 已覆盖 `primary=fringe` 与 `guard=purple` 的正常/负例与报告字段。
- 真机素材需另行采集同源 OFF/ON 输出并复核 24 Y code 边缘阈值、1 色度样本支撑与各经验门限（当前结论均为合成自检，不代表真机画质）。
