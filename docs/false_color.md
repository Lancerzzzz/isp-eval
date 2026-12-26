# false_color 评估器（`isp_eval_eval_false_color`）冻结分析定义

本文档冻结 `src/false_color` 中 `isp_eval_eval_false_color` 的输入约定、ROI 语义、原生色度/亮度边缘对应、指标定义、经验阈值、防误判规则与限制。实现位于 `src/false_color/false_color.c`，测试位于 `tests/false_color/test_false_color.c`，构建目标 `isp_eval_false_color` / `isp_eval_test_false_color`，CTest 名 `false_color.analysis`。

> 本文档只描述**项目内部冻结约定**；所有阈值均为**项目经验值，不是行业标准、规范或真机画质验收门限**。本模块只测**单帧同源 NV12 输出的假色症状**，不读取 RAW/Bayer、不推断去马赛克/传感器根因，也不能仅凭 4:2:0 输出证明 Bayer 域原因。

> 版本说明（v0.7.0）：v0.7.0 在 v0.6.0 基础上仅新增 `false_color` 的 A 侧来源证据门控有限修复（见 §3.3、§4.2.1）；未调整既有测量定义、单位、顺序或旧门限。该修复只抑制“来源不明的目标改善声明”，不消除全部误判，残留与边界见 §6。公开复验记录见 [`validation/false-color.md`](validation/false-color.md)。

---

## 1. 输入范围与前置条件

| 项 | 约定 |
|---|---|
| 入口函数 | `isp_eval_status isp_eval_eval_false_color(const isp_eval_eval_input *input, isp_eval_module_result *out, isp_eval_error *err)`，结果 `module = ISP_EVAL_MODULE_FALSE_COLOR`（清单 token `false_color`） |
| 格式 | 仅 NV12 8-bit（`ISP_EVAL_PIX_NV12`）；非 NV12 → `UNVERIFIED`，原因 `unsupported_format:expected_nv12:got=<format>` |
| 帧数 | 仅单帧：`manifest->frame_count == 1`；否则 `UNVERIFIED`，原因 `unsupported_frame_count:expected_1:got=<n>`。支持 `warmup_frames >= 0`：预热帧跳过，只分析唯一计分帧 |
| 必需 ROI | ≥1 个 `primary`（约定命名 `neutral_edges`）：黑白网纹/中性高对比边缘上的假色区；每个 primary ROI 亮度宽高均 ≥ 4，否则 `primary_too_small:roi=<name>:min_4x4_luma` → 全部指标无效 + `UNVERIFIED`。缺 primary/越界由 `pair_reader_open` 统一拒绝并保留原因。A 侧还须满足 §3.3 的假彩色度来源证据（边缘局部异常、相邻色度格交替或单相位主导），否则按 §4.2.1 保留全部已测指标与副作用、仅抑制原会声称的目标改善为 `scene_not_triggered:ambiguous_primary_chroma` + `UNVERIFIED` |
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

### 3.3 A 侧假彩色度来源证据（不改变测量定义）

`primary_false_color` 的测量定义仍完全按 §3.1（固定 A 边缘掩码上的色度偏离 RMS），本小节只是在 A 侧证据有效（`scene_not_triggered:insufficient_neutral_edges` / `no_false_color_evidence` 均未命中）后，对“这份 A 侧彩度是否像假色而非原本存在的真实弱色/噪声”附加保守的来源证据门控；它**不改变任何指标的 A/B 计算公式、单位、有效位或旧门限，也不抹掉已验证的副作用测量**——仅在 A 侧来源不明且原判定本会声称目标改善时，将最终结论抑制为 `unverified` / `scene_not_triggered:ambiguous_primary_chroma`（见 §4.2.1）：

在 primary 全部完整 2×2 亮度块对应的原生色度格 `[cx_min,cx_max]×[cy_min,cy_max]` 上记 `c=(U-128,V-128)`，`E = primary_false_color`（A 侧边缘掩码 RMS，已要求 `E >= 1.0`）：

1. **边缘局部异常（非边缘基线对照）**：令 `N_mask` 为完整块中属于 A 固定边缘掩码的格点，`N_nonmask` 为其余格点；若 `N_nonmask` 非空，计算 `F = RMS(|c| over N_nonmask)`。若 `E >= 1.5 · F`（`FALSE_COLOR_EDGE_LOCAL_RATIO`），认为彩度集中在边缘附近（如窄假彩/边缘色边），保留可评估；若 `F` 与 `E` 同量级（真实整体弱色偏/均匀色噪/彩色纹理覆盖平坦与边缘），此证据不成立。
2. **相邻色度格交替（Nyquist/棋盘）证据**：在完整块色度格上对全部水平+垂直相邻格点对计算向量点积均值 `mean_dot` 与单格 `|c|²` 均值 `mean_sq`，令 `rho = mean_dot / mean_sq`（全部格点含零值参与，`mean_sq > 0` 且至少 1 对相邻格）。若 `rho <= -0.5`（`FALSE_COLOR_ALT_CORR_MAX`），认为彩度沿色度格呈负相关交替（经典去马赛克 Nyquist 假色/棋盘相位），保留可评估；平滑真实色偏/同号纹理的 `rho` 为正，随机色噪与随机彩色纹理的 `rho` 接近 0。
3. **单色度相位主导证据**：按原生色度格奇偶相位 `(cx+cy)&1` 分两组计算 RMS `rms0/rms1`；若两组都存在，且 `(max(rms0,rms1)-min(rms0,rms1))/max(rms0,rms1) >= 0.5`（`FALSE_COLOR_PHASE_IMBALANCE_MIN`），认为彩度集中在单一色度相位（如仅亮/暗相位出现假色），保留可评估。

三条证据任一成立即可按 §4 正常计算并判定；三条均不成立时记为“来源不明（ambiguous）”，原始指标和副作用检查仍照常完成并保留，仅按 §4.2.1 抑制原会声称改善的结论。例如：

- 低饱和真实色偏（均匀/平滑渐变、或跨边缘与平坦区一致的暖/冷色）→ `rho` 接近 +1、相位平衡、`F≈E`，不满足任一证据 → 来源不明，不把局部去色误当作改善；
- 随机色噪、随机/平滑彩色纹理 → `rho≈0` 或为正、相位平衡、无边缘局部异常 → 来源不明；
- 窄边缘假彩（交替或同号、单侧或双侧、奇偶相位翻转）→ 边缘局部异常和/或交替/单相位证据成立 → 仍可评估，`primary_false_color` 定义与数值不变；
- 旧合成 1px 棋盘/网纹交替假色与单相位相位样本 → 分别满足交替/单相位证据 → 原测试期望与数值不变。

> 残留边界：若真实场景本身恰好是“沿色度格交替的彩色棋盘/彩色网纹”，其输出与同相位假色在单帧 8-bit NV12 上结构不可区分，本门控无法排除，必须在场景选择时避免（见 §6）。本门控不使用提高 `FALSE_COLOR_MIN_EVIDENCE`、也不改 `FALSE_COLOR_EDGE_MIN` 的方式掩盖问题。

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
| A 侧 `primary_false_color >= 1.0 C code`，但 §3.3 三条来源证据（边缘局部异常、相邻色度格交替、单相位主导）均不成立，且原目标判定会声称 `IMPROVED` | 保留全部已测指标（有效/无效及数值）与已测副作用；抑制目标改善为 `target_outcome=inconclusive`，最终 `UNVERIFIED` / `scene_not_triggered:ambiguous_primary_chroma`。无法区分真实微弱色/色噪与边缘局部假彩，保守不判提升 |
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

### 4.2.1 来源不明（ambiguous）时的判定流程

A 侧 §3.3 来源证据三条均不成立时，不再提前中止模块或把指标/副作用置无效，而是完整执行 §4.2 目标变化与 §4.3 全部副作用检查后再按以下流程收敛：

1. **先保留测量与独立副作用**：9 项指标按原定义逐项写入 `valid`/数值/`invalid_reason`（primary/guard 的无效条件与旧版完全一致）；`side_effect_status` 与 `side_effect_note` 按 §4.3 写出已测的 `clean` / `cost`（含全部触发项与百分比）或 `unmeasured`（缺 guard / guard 无彩色细节证据）。
2. **只有会声称改善时才抑制**：仅当 §4.2 的 `base = IMPROVED` 且来源不明时，令 `target_outcome = INCONCLUSIVE` 并设置显式原因 `scene_not_triggered:ambiguous_primary_chroma`（由 core `finalize` 生成 `unverified`；已测 `clean` 或 `cost` 副作用原样保留，绝不以 `unmeasured` 覆盖）。若 `base = NO_SIGNIFICANT_CHANGE` 或 `WORSE`，保留原结论与原因（A=A 诊断、已测恶化、`side_effect_cost_without_target_improvement` 等均不丢失）。
3. **已测代价照常显示**：来源不明 + 仅局部去色/全局去色/guard 局部平滑等场景中，`target_outcome=inconclusive` 时最终 verdict 为 `unverified`（原因 `scene_not_triggered:ambiguous_primary_chroma`），但 `side_effect=cost` 及其 `side_effect_note`（如 `guard_color_detail_loss=…`、`guard_chroma_saturation_loss=…`、`guard_luma_detail_loss=…`）和对应 guard 指标有效值完整保留；`summary.txt` / `metrics.csv` / v0.6 HTML `report` 因此同时呈现“结论未验证—来源不明”与“副作用：有代价—损失明细”，不把已知强去色写成 clean，也不把不可归因的下降写成改善。
4. **原有真正未触发/无效输入不变**：缺边缘、A 侧 `primary_false_color < 1.0`、缺 guard、格式/ROI/帧数/开关等失败路径仍按 §4.1 提前返回，全部指标无效或原语义不变；`anti_misjudgment:luma_level_shift` 优先级保持高于来源不明抑制（亮度和来源均异常时保留 luma_level_shift 原因）。
5. **明确注入假彩不受影响**：满足 §3.3 任一证据（含交替、单相位、窄边）时流程与旧版一致，按 §4.2/§4.3 给出 `improved`/`improved_with_cost`/`no_significant_change`/`worse`。

> 与公共层兼容性（只读核对 v0.6.0）：`finalize` 允许 `target_outcome=inconclusive` 与任意合法 `side_effect` 组合，`summary.txt`/`metrics.csv` 会原样写出 `verdict/verdict_reason/side_effect/side_effect_note` 与全部有效指标；v0.6 `report` 解析器只校验 token/字段与 CSV 同 summary 的数量/标识/有效性一致，不要求 `unverified` 与 `unmeasured` 绑定；HTML 在“结论与报告说明”“主收益与代价摘要”“缺失证据”中分别展示 `unverified` 原因与 `cost` 明细/有效指标，不重算也不改判。因此“未验证结论 + 已测代价 + 有效数值”可被完整、无误解地表达，无需改公共层或解析规则。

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
| `FALSE_COLOR_EDGE_LOCAL_RATIO` | `1.5` | ratio | A 固定边缘掩码 RMS / 非掩码完整块基线 RMS 达到即认为存在边缘局部色度异常（非掩码存在时） |
| `FALSE_COLOR_ALT_CORR_MAX` | `-0.5` | ratio | 相邻原生色度格向量点积相关 `rho` 不超过即认为呈 Nyquist/棋盘交替假色 |
| `FALSE_COLOR_PHASE_IMBALANCE_MIN` | `0.5` | ratio | 两色度相位 RMS 的相对不平衡达到即认为单相位假色主导 |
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

除上述三个来源证据常量外，本增量未调整任何既有门限、单位或指标顺序。

---

## 6. 限制与边界

1. **只声明输出症状**：本模块只看 NV12 输出上原生 UV 与亮度边缘对应的假色幅度，不能从 4:2:0 输出证明去马赛克/Bayer/传感器原因，也不能彻底区分假色、压缩色度伪影、色差或场景真实细色；结论必须表述为“输出假色症状变化”。§3.3 只用输出域结构证据排除“平滑真实弱色/随机色噪/彩色纹理”等常见混杂，不能证明物理根因。
2. **primary 内容假设**：primary 应为黑白/中性高对比网纹（亮度边缘明确、理想无色），且 A 侧存在可测假色（≥1.0 C code、≥4 个边缘关联样点）并满足 §3.3 来源证据；否则按 `scene_not_triggered` 判 `UNVERIFIED`，不把“原本没有假色”或“真实弱色/色噪被局部去色”视作改善证据。亮度梯度低于 24 Y code 的低对比纹理仍不触发（测试覆盖 20 与 24 边界）。
3. **A 固定掩码限制**：边缘位置只由 A 的局部亮度梯度（2×2 块外扩 1 像素）及 1 个原生色度样本支撑决定；B 新增边缘或只在 A 非边缘/支撑外位置产生的假色不进入目标统计（只能通过 guard 与亮度边缘损失间接约束）；A 侧亮度边缘被严重模糊时 B 可能不再有清晰边缘，但固定掩码仍按 A 位置读取 UV 并单独以 `primary_luma_edge_strength`（primary ROI 全局 RMS 邻接梯度）/`edge_cost` 记录模糊代价。距任何 luma 边缘超过 1 个原生色度样本的平坦区真实颜色/偏色不会被当作假色统计。
4. **真实弱色/来源证据边界**：目标仍为色度偏离中性的 RMS，任意色度偏置（含轻微整体色偏）都会计入测量值；来源门控只影响是否声称目标改善，不改测量定义。§3.3 已对平滑/均匀真实低饱和色偏、随机色噪、平滑/随机彩色纹理做保守拒判（`ambiguous_primary_chroma`），但若真实场景本身沿色度格交替（例如真实彩色棋盘/彩色 Nyquist 网纹），其输出与假色结构不可区分，仍可能被当作假色；此外，若真实彩色细结构只出现在 A 掩码边缘格范围内且非掩码区中性，也会满足边缘局部证据。因此仍须按约定选用真正中性黑白 ROI。
5. **防误判边界**：整图/guard 模糊通过 `guard_color_detail`/`guard_luma_detail`/`primary_luma_edge_strength` 代价识别；整图去色通过 `guard_chroma_saturation` 代价识别；整图压暗/提亮通过主/guard 均值漂移 >2.0 判 `anti_misjudgment:luma_level_shift`（`unverified`）；A 侧来源证据不足时按 §4.2.1 仅抑制原会声称的目标改善并保留所有已测数值/副作用（`unverified` + `clean`/`cost`/`unmeasured` 并存，不伪造 `worse` 或 `clean`）。但只作用于 primary 的局部色度模糊/局部去色若无亮度边缘损失可能不触发副作用代价；对于满足 §3.3 证据的真实彩色细结构/彩色棋盘，单帧输出仍无法与真实假色抑制区分；阈值触发依赖 guard 的彩色细节内容。
6. **guard 有效性保守**：只有同时存在确定性彩色饱和度（≥4.0 且 ≥噪底）与可测色度梯度（≥1.0 C code）才认为 guard 彩色细节可测；低饱和、灰阶、纯色平坦或 1×1/过小 guard 会得到 `UNMEASURED`/`no_color_detail_evidence`，即使真实画质可能没问题。
7. **测量域与单帧限制**：只处理原始 8-bit Y/U/V 码值，不做 range 展开或 RGB 转换；不同 range/matrix 的绝对 C 码值不可跨案例比较（A/B 已由 pair reader 强制一致）。仅支持 `frame_count == 1`；多帧直接 `UNVERIFIED`。阈值为项目经验值，真机数据需重新标定并同步实现/文档/测试。

---

## 7. 测试覆盖与自测

`tests/false_color/test_false_color.c`（含文件内独立小型纯 C11 交叉矩阵，不新增 CMake/文件）只使用内存 NV12/RGB24 源，不依赖 `src/io`、不写文件。覆盖：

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
- **来源证据与受控反例（所有旧断言保留未删）**：中性灰基线（UV=128）→ `scene_not_triggered:no_false_color_evidence`，全部指标无效、副作用 `unmeasured`；低饱和真实色偏（暖/冷/混合相位、平滑渐变、跨边缘部分 ROI）：A=B 为 `no_significant_change`/clean 且指标有效，B 仅局部置 128 时目标确实下降但来源不明 → `unverified`/`scene_not_triggered:ambiguous_primary_chroma`，**目标指标有效（如 3.606→0）、副作用 clean、`target_outcome=inconclusive`**，绝不 `improved`；窄边缘假彩（交替±(12,9)、反号相位、同号、单侧、水平方向、奇 ROI 原点 + 1px 相位、弱 ±(2,2) 幅度 2.828、单相位 parity 0/1 幅度 13.0）→ 均 `improved`/clean，目标数值与旧定义一致；平滑/随机彩色纹理与弱/强色噪（amp 5/15，含部分边缘 ROI）：A=B 为 `no_significant_change`/clean、指标有效，B 仅局部清色 → `unverified`/`ambiguous_primary_chroma`、副作用 clean、目标有效并下降、绝不 `improved`；相位反例（弱交替 ±(2,2) 两符号相位、单相位两 parity 均 `improved`/clean；低饱和真色 A=B 或局部去色均不判改善）。
- **来源歧义交叉矩阵（同文件 `test_source_ambiguity_cross_matrix`，3 来源 × 7 变更 = 21 例 + 2 个缺 guard 局部去色例，共 181 项断言）**：来源=来源不明低饱和真色 / 明确注入交替假彩 / 彩色纹理与色噪；变更=A=A、仅局部去色、全局去色、guard 局部亮度平滑（配合主区去色）、仅 guard 去色（主区不变）、缺 guard、色噪后局部去色。覆盖：来源不明 × A=A 保留 `no_significant_change`/clean/有效指标；来源不明 × 局部去色/guard 平滑/全局去色/色噪后局部去色 均 `unverified`/`ambiguous_primary_chroma`、`target_outcome=inconclusive`、目标值与 valid 保留，guard 平滑与全局去色保留 `side_effect=cost` 及明细（不降级为 clean/unmeasured），局部去色/色噪保留 clean；来源不明 × 仅 guard 去色保留 `worse`/`side_effect_cost_without_target_improvement`/cost；来源不明 × 缺 guard 保留 `no_significant_change`+`unmeasured`（`missing_roi:guard`）；明确假彩 × A=A/局部去色/全局去色/guard 平滑/仅 guard 去色/缺 guard/带噪去假彩 分别保持原 `no_significant_change`、`improved`/clean、`improved_with_cost`/cost、`worse`/cost、`unmeasured` 语义与精确目标值；两侧缺 guard + 局部去色分别为 `unverified`/`ambiguous_primary_chroma`+`unmeasured`（来源不明）与 `unverified`/`side_effect_not_measured`+`unmeasured`（明确假彩）。

**真实公共接口验证**（公共枚举 `ISP_EVAL_MODULE_FALSE_COLOR=15`、原型、顶层模块流与 `isp_eval_synth_optics` 均已合入）：

- 全量构建零告警；`ctest -R false_color.analysis` 通过、全量 CTest **273/273** 通过（0 failed、0 skipped）；直接运行 `false_color: 874 checks passed`（旧 535 项断言全部保留，含 181 项同文件交叉矩阵断言）；
- 真实 CLI 运行生成器样本（`isp_eval_synth_optics --out build/generated_optics` + `isp_eval run`）：
  - `synthetic_false_color`：`verdict: improved`、`verdict_reason: target_improved`、`side_effect: clean`；`primary_false_color 22.6274→0 C code`，`primary_luma_edge_strength 106.331→106.331`，`primary_edge_sample_fraction 1→1`，guard 彩条饱和度/色度细节保持；
  - `synthetic_false_color_sidefx`：`verdict: improved_with_cost`、`side_effect: cost`；note `side_effect_cost: guard_color_detail_loss=100.0%(A=38.48 B=0.00); guard_chroma_saturation_loss=100.0%(A=35.8 B=0.0);`；
  - `synthetic_false_color_nochange`：`verdict: no_significant_change`、`side_effect: clean`，所有指标 delta=0。

---

## 8. 集成现状与联调边界

- 本模块实现位于 `src/false_color/**`、`tests/false_color/**`、`docs/false_color.md`。公共枚举 `ISP_EVAL_MODULE_FALSE_COLOR=15`、原型、顶层 `ISP_EVAL_MODULE_STREAMS` 与 `isp_eval_synth_optics` 已登记并合入；`tests/qa_optics` 已覆盖 `primary=neutral_edges` 与 `guard=color_detail` 的正常/负例与报告字段。
- §3.3 来源证据判据未改公共头、清单 schema、9 项指标定义/单位/顺序、24 Y code 边缘阈值、1.0 C code 证据阈值或旧测试期望；来源不明时不再提前退出，而是按 §4.2.1 保留全部已测指标与已测副作用、仅抑制原会声称的目标改善，新增分支原因 `scene_not_triggered:ambiguous_primary_chroma`。公开复验记录、固定开发样本差异与残留边界见 [`validation/false-color.md`](validation/false-color.md)。
- 真机素材需另行采集同源 OFF/ON 输出并复核 24 Y code 边缘阈值、1 色度样本支撑与各经验门限（当前结论均为合成自检，不代表真机画质）。
