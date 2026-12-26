# chroma_nr 评估器（`isp_eval_eval_chroma_nr`）冻结分析定义

本文档冻结 `src/chroma_nr` 中 `isp_eval_eval_chroma_nr` 的分析域、指标定义、聚合方式、经验阈值、证据/异常处理与防误判规则。实现位于 `src/chroma_nr/chroma_nr.c`，测试位于 `tests/chroma_nr/test_chroma_nr.c`。公共头、顶层 CMake、CLI 与公共文档由公共冻结提交 `9dfd40c` 维护，本模块只写独占路径；接口遵循 `docs/contract.md` 与 `include/isp_eval/*.h`。

本文档只描述**项目内部冻结约定**；所有阈值均为**项目经验值，不是行业标准、规范或真机画质验收门限**。

当前集成状态：分支已合入公共冻结基线 `9dfd40c` 与集成基线 `edbd6a0`，使用真实公共头中的 `ISP_EVAL_MODULE_CHROMA_NR`（8）与冻结原型 `isp_eval_eval_chroma_nr`；清单 token `chroma_nr`、顶层 `ISP_EVAL_MODULE_STREAMS` 自动登记与 CLI `run` 调度均由公共基线提供。入口 `isp_eval_eval_chroma_nr`，库目标 `isp_eval_chroma_nr`，测试目标 `isp_eval_test_chroma_nr`，CTest 名 `chroma_nr.analysis`。

---

## 1. 输入范围与前置条件

| 项 | 约定 |
|---|---|
| 模块 | `isp_eval_eval_chroma_nr`，结果 `module = ISP_EVAL_MODULE_CHROMA_NR`（清单 token `chroma_nr`） |
| 格式 | 仅 NV12 8-bit（`ISP_EVAL_PIX_NV12`）。非 NV12 → `UNVERIFIED`，原因 `unsupported_format:expected_nv12:got=<format>` |
| 帧数 | **单帧**评估：仅接受 `manifest->frame_count == 1`；`frame_count != 1` → `UNVERIFIED`，原因 `unsupported_frame_count:expected_1:got=<n>`。支持 `warmup_frames >= 0`：预热帧跳过，只分析唯一 `is_warmup == false` 计分帧 |
| 必需 ROI | ≥1 个 `primary`（平坦色度目标区域，映射到原生 UV 采样网格后每 ROI 至少 3×3 个采样点）；由 `isp_eval_pair_reader_open` 统一校验缺 primary/越界；本模块额外拒绝过小 primary |
| 副作用 ROI | ≥1 个 `guard`（含真实彩边/饱和色度内容的保护区）；缺失 → 副作用 `UNMEASURED`（`missing_roi:guard`）；guard 存在但缺乏饱和彩边证据 → `UNMEASURED`（`no_chroma_guard_evidence`），绝不假报 CLEAN |
| 必需参考 | 无（不依赖 `ref.*`；参考源不读取） |
| 分析域 | **仅 NV12 原生 UV 采样点（half-resolution，无插值/上采样）的原始 8-bit U/V 码值（0..255）**，不按 `range` 展开、不做 RGB 转换；Y 平面不参与统计（仅由 pair reader/core 做格式与视图校验）。A/B 的 `format/width/height/frame_count/range/matrix` 已由 pair reader 校验一致 |
| 流式约束 | 只通过 `isp_eval_pair_reader_next` 读取；只保留当前帧视图并在下一次 `next()` 前完成计算；**零堆分配**；不保留帧视图、不修改/释放源与像素、不关闭源 |
| 失败语义 | 比较无法成立（开关未确认、A/B 不匹配、序列越界、ROI 缺失/越界、缺帧、不支持格式/帧数、**平坦区异常**）→ 返回 `ISP_EVAL_OK` + `UNVERIFIED` + 明确原因；仅 API 误用（`input/out == NULL`）与内部错误（加指标失败）返回非 OK 错误码 |

`isp_eval_pair_reader_open` 返回的错误文本（`switch_not_confirmed`、`ab_mismatch: ...`、`sequence_out_of_range: ...`、`missing_primary_roi`、`invalid_roi: ...`、`source_info_invalid: ...` 等）会原样作为 `verdict_reason`、所有指标的 `invalid_reason` 与副作用 note 的 `not_measured:` 内容写入结果。

读取计分帧时校验顺序与视图：预热帧 `frame_index == start_frame - warmup_frames + warmup_seen`，计分帧 `warmup_seen == warmup_frames`、`frame_index == start_frame`、`frame_count == 1`，且 A/B 视图格式为 NV12 且宽高等于 `source_info`；任何不符/中途 EOF/读错误均全部指标无效并 `UNVERIFIED`，不使用部分统计。读完后必须恰好消费 `warmup_frames` 个预热帧与 1 个计分帧，否则 `insufficient_scoring_frames:...`。

### 1.1 ROI 到原生 UV 采样网格的映射（冻结）

ROI 坐标是全分辨率亮度像素坐标半开区间 `[x, x+width) × [y, y+height)`。按契约“色度取样点 `(x/2, y/2)` 最近邻”映射到原生 UV 采样网格：

```
cx0 = x / 2,  cx1 = (x + width - 1) / 2,  cw = cx1 - cx0 + 1
cy0 = y / 2,  cy1 = (y + height - 1) / 2,  ch = cy1 - cy0 + 1
```

访问位置：UV 平面第 `cy` 行（`0 <= cy < height/2`）第 `cx` 个采样点，在 `data[1] + cy*stride_uv + 2*cx` 处的 2 字节 `U, V`；不做插值/上采样，不读取行 padding/其他采样点。ROI 坐标可奇可偶（`roi.width/height` 为任意正整数）；推荐使用偶数原点和偶数尺寸使映射边界更直观。

---

## 2. 指标总表（固定 8 项，ID/单位/方向冻结）

| # | 指标 ID | role | direction | unit | 含义 | 备注 |
|---|---|---|---|---|---|---|
| 1 | `primary_chroma_noise` | `target` | `lower_is_better` | `C code` | primary ROI 原生 UV 样点逐块平面去趋势后的残差 RMS（U/V 合并池化） | 唯一 TARGET；绝对量（不乘百分比） |
| 2 | `primary_chroma_texture` | `side_effect` | `none` | `C code` | primary ROI 原生 UV 采样点平均绝对邻域差（U/V 合并） | 平坦区异常诊断 |
| 3 | `primary_chroma_saturation` | `side_effect` | `higher_is_better` | `C code` | primary ROI 原生 UV 分块稳健均值向量的模（去偏、置信噪底门控后的确定性彩度幅度） | 真实饱和度损失检查；与随机色噪分离 |
| 4 | `primary_chroma_saturation_floor` | `side_effect` | `none` | `C code` | primary ROI 确定性彩度估计的置信噪底（分块噪声 RMS 半径 × 3，按样点加权均值） | 噪声底/证据诊断 |
| 5 | `primary_chroma_clipped_fraction` | `side_effect` | `none` | `fraction` | primary ROI 原生 U/V 通道值处于 range 裁切码值的占比 | 平坦区异常诊断；按 `range` 区分 limited/full |
| 6 | `guard_chroma_edge_gradient` | `side_effect` | `higher_is_better` | `C code` | guard ROI 原生 UV 在固定 3×3 盒式平滑后水平+垂直邻接的色度矢量梯度 RMS | 色边扩散/模糊检查；需饱和彩边证据 |
| 7 | `guard_chroma_saturation` | `side_effect` | `higher_is_better` | `C code` | guard ROI 原生 UV 分块稳健均值向量的模（去偏、置信噪底门控后的确定性彩度幅度） | 真实饱和度损失检查；缺 guard 时无效 |
| 8 | `guard_chroma_saturation_floor` | `side_effect` | `none` | `C code` | guard ROI 确定性彩度估计的置信噪底 | 噪声底/证据诊断；缺 guard 时无效 |

约束：`unit = C code` 表示原始 8-bit U/V 色度码值单位（0..255 码值域，未做 limited→full 缩放；色度幅度以中性 128 为原点）；`fraction` 为无量纲 `[0,1]`。`primary_chroma_saturation`/`guard_chroma_saturation` 及其 `*_floor` 是**确定性彩度**与其**置信噪底**（定义见 §3.2），不再是含随机噪声偏置的逐样点平均幅度。所有有效指标值均为有限 `double`；无效指标必填 `invalid_reason`。`delta` 由 core 统一按 `b - a` 报告；CSV 只输出绝对差，不输出百分比。

---

## 3. 冻结的单帧分析算法

单帧 NV12 的 A 臂为 OFF/基线，B 臂为 ON/候选。所有统计均在**原生 UV 采样网格**上进行；设 primary 采样点集合为 `P_c`、guard 采样点集合为 `G_c`，多个同角色 ROI 按样点/边数等权池化。

### 3.1 原生 UV 样点逐块平面去趋势（`primary_chroma_noise`）

对每个 primary ROI 映射后的采样矩形（宽 `cw`、高 `ch`，局部坐标 `(dx,dy)`）：

1. 要求 `cw >= 3` 且 `ch >= 3`，否则立即 `UNVERIFIED`（`primary_too_small:roi=<name>:chroma_min_3x3`）。注意：亮度坐标 4×4 的 ROI 仅映射为 2×2 UV 采样点，会被拒绝；建议 primary 亮度 ROI 宽高至少 6 且为偶数。
2. 与 luma_nr 相同的 8×8 上限分块：`nbx = ceil(cw/8)`、`nby = ceil(ch/8)`，块边界 `x0 = bx*cw/nbx`、`x1 = (bx+1)*cw/nbx`（`y` 同理）。每块至少 3×3 个采样点。
3. 对块内 **U 和 V 分别**做中心化最小二乘平面拟合 `p = a + b·xx + c·yy`，残差 `rU = U - pU`、`rV = V - pV`。
4. 汇总所有 primary ROI 的所有块：
   `primary_chroma_noise = sqrt( (Σ_blocks SSE_U + Σ_blocks SSE_V) / (2 · Σ_blocks (n_b - 3)) )`。
   - 合并 U/V 两通道与所有 primary 块，按自由度池化；去除每块 DC 偏移与线性趋势。
   - A/B 分别计算；单位 `C code`（原始码值域）。

### 3.2 辅助诊断量

- `primary_chroma_texture(A/B)`：对每个 primary 采样矩形内水平+垂直邻接边，累加 `|ΔU| + |ΔV|` 并计数 `2 × 边数`；所有 primary ROI 合并后取平均（即每通道每边的平均绝对差）；无边时取 `0.0`。包含噪声贡献，仅作平坦度诊断/异常判断。
- `primary_chroma_clipped_fraction(A/B)`：统计 primary 所有 U、V 通道值中的裁切比例。`range = limited` 时 `C <= 16` 或 `C >= 240` 计为裁切；`range = full` 时 `C == 0` 或 `C == 255` 计为裁切；分母为 `2 × 采样点数`。
- `guard_chroma_edge_gradient(A/B)`：先对每个 guard 采样矩形 **分别**做截断在 ROI 内的 3×3 盒式均值（包含中心，边界用可用邻域）得到 `U_s, V_s`；再对平滑后图的水平+垂直邻接边累加 `ΔU_s² + ΔV_s²`；所有 guard ROI 合并后
  `guard_chroma_edge_gradient = sqrt( Σ_edges (ΔU_s² + ΔV_s²) / 边总数 )`；无边时取 `0.0`。
  - 固定 3×3 平滑对 A/B 完全一致地应用，目的是抑制单像素色度噪声：单纯降噪不会让平滑后的彩边梯度明显下降；而真正的色边扩散/模糊会降低平滑后梯度。该指标是**彩边锐度代理**，不是直接测得的边宽。

### 3.2.1 确定性彩度饱和度与置信噪底（`primary_chroma_saturation*` / `guard_chroma_saturation*`）

旧定义“逐样点 `sqrt((U-128)^2+(V-128)^2)` 的均值”把**随机色噪云的平均半径**也计入饱和度：中性灰墙 `U=V=128` 叠加 `±18` 随机噪声时，旧值 A 侧为 `14.1169 C code`、B 侧降噪到 `±1` 后为 `1.11874 C code`，于是被误报为“饱和度下降 92.1%”，而实际 UV 确定性均值仍在中性 128。现改为以下噪声分离估计（primary/guard 同一算法、按 ROI 分别计算、按样点加权池化）：

1. **ROI 逐通道稳健噪声尺度**：对 ROI 内全部原生 UV 水平+垂直邻接差 `|ΔU|`、`|ΔV|` 分别构造 256-bin 直方图并取中位数 `m_U`、`m_V`（中位数对局部色边不敏感，因为多数邻接对位于色块内部）：`σ_U = m_U / 0.95`、`σ_V = m_V / 0.95`（0.95 为高斯噪声 `median|Δ|≈0.954σ` 的标定；均匀噪声下该式略偏保守）。
2. **分块稳健均值向量**：每个 primary/guard 采样矩形按最大 4×4 UV 样点分块（`nbx = ceil(cw/4)`、`nby = ceil(ch/4)`，块边界 `x0 = bx*cw/nbx`、`x1 = (bx+1)*cw/nbx`，`y` 同理）；每块内对 U、V 分别求算术均值，得到块均值向量 `m_b = (mean_U - 128, mean_V - 128)` 及其模 `r_b = |m_b|`。按块（而非全 ROI）取模，避免相反颜色在不同空间块/多 ROI 间相互抵消。
3. **置信噪底**：块样点数 `n_b` 下，块均值噪声方差和为 `(σ_U²+σ_V²)/n_b`，其 RMS 半径为 `sqrt((σ_U²+σ_V²)/n_b)`；置信噪底
   `floor_b = CHROMA_SAT_CONF_K · sqrt((σ_U²+σ_V²)/n_b)`，`CHROMA_SAT_CONF_K = 3.0`。各向同性噪声下 `floor_b = 3√2 σ/√n_b`，单块随机噪声超过该门限的 Rayleigh 尾概率约 `exp(-9) ≈ 1.2e-4`。
4. **门控与噪声偏置校正**：若 `r_b <= floor_b`，该块无可信确定性彩度证据，贡献 `g_b = 0`；否则作均值噪声方差去偏
   `g_b = sqrt(max(0, r_b² - (σ_U²+σ_V²)/n_b))`。
5. **聚合**：ROI（或同类 ROI 合并）的确定性饱和度
   `sat = Σ_b (n_b · g_b) / Σ_b n_b`，置信噪底
   `sat_floor = Σ_b (n_b · floor_b) / Σ_b n_b`，单位 `C code`；A/B 分别计算。

效果与判据：

- 中性灰墙上的零均值随机色噪：块均值向量模主要来自噪声，绝大多数块 `< floor_b` → 门控为 0；降低噪声幅度只改变 `*_floor`，不再产生“饱和度下降”。只有确定性彩色偏移（主平坦色块、彩边色条、多 ROI 相反颜色）才留下显著 `sat`。
- 低饱和带噪彩色平面：`r_b > floor_b` 时方差去偏使 `sat` 接近真实确定性幅度，不随噪声幅度漂移；真实去色仍会按比例降低 `sat`。
- 空间色彩抵消（同 ROI 内左右相反色块，或多个 primary ROI 的色度向量互相抵消）：全局带符号均值向量可近 0，但逐块/逐 ROI 取模后再聚合，仍保留真实彩度并检测去色。
- `*_floor` 明确报告当前 ROI 的噪声置信尺度；`sat < 4.0` 或 `sat < sat_floor` 视为**饱和度证据不足**（见 §4），不把它当作去色结论，也不触碰原有相对/绝对损失阈值。

### 3.3 预热与序列顺序

- `is_warmup == true` 的帧对直接跳过：不读取像素、不做任何统计，只校验 `frame_index` 连续且预热在计分前。
- 唯一计分帧必须位于 `frame_index == start_frame`；顺序错误、视图不符或读取失败 → 全部指标无效 + `UNVERIFIED`。

---

## 4. 异常、证据、判定与防误判

### 4.1 平坦区异常与证据不足（明确原因，不默认通过）

| 情况 | 结果 |
|---|---|
| 缺 `primary` ROI / ROI 越界 / 缺源 / A-B 不匹配 / 开关未确认 / 序列越界 | `pair_reader_open` 失败 → 全部指标无效 + `UNVERIFIED`，保留 `err.message` |
| 非 NV12 | `unsupported_format:expected_nv12:got=<format>` → 全部指标无效 + `UNVERIFIED` |
| `frame_count != 1` | `unsupported_frame_count:expected_1:got=<n>` → 全部指标无效 + `UNVERIFIED` |
| primary 映射后 UV 采样宽或高 `< 3` | `primary_too_small:roi=<name>:chroma_min_3x3` → 全部指标无效 + `UNVERIFIED` |
| primary 裁切占比（A 或 B）`> 0.50` | `primary_clipped:clipped_fraction=%.3f>0.50` → 全部指标无效 + `UNVERIFIED` |
| primary UV 空间纹理（A 或 B）`> 20.0 C code` | `primary_not_flat:spatial_texture=%.2f>20.0 C code` → 全部指标无效 + `UNVERIFIED` |
| 缺 `guard` ROI | 目标指标仍计算；`guard_chroma_edge_gradient`/`guard_chroma_saturation`/`guard_chroma_saturation_floor` 无效 `missing_roi:guard`；副作用 `UNMEASURED`，note 含 `missing_roi:guard` |
| `guard` 存在但不满足彩边证据：`guard_chroma_edge_gradient(A) < 1.0 C code` 或 `< 1.5 × primary_chroma_noise(A)` 或 `guard_chroma_saturation(A) < 4.0 C code` 或 `guard_chroma_saturation(A) < guard_chroma_saturation_floor(A)` 或无可用边（如 1×1 采样） | `guard_chroma_edge_gradient` 无效 `no_chroma_guard_evidence`；`guard_chroma_saturation`/`*_floor` 仍报告实测值（若 guard 存在）；副作用 `UNMEASURED`，note 含 `no_chroma_guard_evidence`；不得声称已测色边扩散/饱和度保持 |

上述 `primary_*` 异常路径同时把副作用置为 `UNMEASURED` 并在 note 写 `not_measured: <原因>`；`finalize` 保留明确的 `verdict_reason`。

彩边证据的相对门限 `guard_edge_A >= 1.5 × primary_noise_A` 用于排除“guard 只是带色度噪声的纯色平坦块”：纯色噪声块经 3×3 平滑后的梯度约为 `0.385σ`，而 primary 噪声约 `σ`，达不到 1.5 倍；真实饱和彩边梯度远高于噪声底。

饱和度证据规则：`primary_sat_evidence = primary_sat_A >= 4.0 && primary_sat_A >= primary_sat_floor_A`；`guard_sat_evidence = guard_sat_A >= 4.0 && guard_sat_A >= guard_sat_floor_A`。噪声底以下（例如中性灰墙的随机色噪、或被强色噪淹没的极低饱和区）视为饱和度证据不足：不计算/不触发饱和度损失（避免把降噪误判为去色）；guard 饱和度证据不足同时使 guard 彩边证据不成立，副作用为 `UNMEASURED`，目标改善最终 `unverified`（`side_effect_not_measured`），绝不宣称 clean improved。

### 4.2 目标判定与零基线保护

目标基础判定 `base_outcome` 只看 `primary_chroma_noise`（A/B 绝对 `C code`）：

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

- A 侧色度波动 ≤ 0.05 C code 时不报 `IMPROVED`；B 变差超过 0.25 仍报 `WORSE`。
- 相对变化只在 A 侧基线 > 0.05 时使用；报告/CSV 只输出绝对 `delta = b - a`。

### 4.3 副作用代价与防误判（防“去色当改善”、查色边扩散）

| 检查 | 触发条件（经验阈值，见 §5） | 说明 |
|---|---|---|
| primary 色彩饱和度损失 | 满足 `primary_sat_evidence` 且 `loss = A - B >= 1.0 C code` 且 `loss / A >= 15%` | 防止把 primary 平坦彩色平面去色/拉向 128 当作降噪改善 |
| guard 色彩饱和度损失 | guard 存在且满足 `guard_sat_evidence` 且 `loss >= 1.0` 且 `loss / A >= 15%` | 彩边保护区/全局去色代价检查 |
| 色边扩散 `edge_cost` | guard 彩边证据有效（§4.1）且 `loss = edge_A - edge_B >= 0.5 C code` 且 `loss / edge_A >= 12%` | 色边变软/扩散/过度模糊检查；固定 3×3 平滑使理想阶跃经 3×3 盒式模糊约下降 16%，门限定在 12% 以检出过度模糊，同时远高于单纯降噪的下降（测试中 <1%） |

`saturation_loss = primary_sat_loss || guard_sat_loss`；`any_cost = saturation_loss || edge_cost`。副作用状态与 note：

1. `any_cost == true` → `COST`；note 以 `side_effect_cost:` 开头，列出 `primary_chroma_saturation_loss=...%`、`guard_chroma_saturation_loss=...%`、`guard_chroma_edge_loss=...%(A=... B=...)` 等触发项；若缺 guard 或 guard 无彩边证据，附加 `missing_guard_roi:chroma_edge_unmeasured` 或 `guard_edge_unmeasured:no_chroma_guard_evidence`。
2. 否则缺 guard → `UNMEASURED`（`missing_roi:guard; chroma edge/saturation side effects not assessed (not clean)`）。
3. 否则 guard 无彩边证据 → `UNMEASURED`（`no_chroma_guard_evidence: ... (not clean)`）。
4. 否则 → `CLEAN`；note 以 `color_edge_present:` 开头，列出 `edge_loss=...%(<12%)`、`saturation_loss=...%(<15%)`、`guard_sat=... C code`。

**彩色平面真实去色 / 全局灰化保护（anti-misjudgment）**：若 `base_outcome == IMPROVED` 且 `primary_sat_loss`（primary 平坦彩色平面自身的确定性饱和度显著下降）：

- `target_outcome = INCONCLUSIVE`，通过 `isp_eval_module_result_set_unverified` 写入 `anti_misjudgment:chroma_saturation_loss`；副作用保持 `COST`（note 记录具体损失百分比）。core `finalize` 得到 `UNVERIFIED`，不会把彩色平面去色/全局去色造成的 UV 波动下降判为 `improved` 或 `improved_with_cost`。

**彩边保护区去色 / 色边扩散**：若 `base_outcome == IMPROVED` 且无 primary 饱和度损失，但触发 `guard_sat_loss`（彩边保护区确定性饱和度显著下降）或 `edge_cost`：

- 副作用为 `COST`，core `finalize` 得到 `improved_with_cost`（`target_improved_with_side_effect_cost`）：彩边保护区的去色被明确识别为代价，而不是被当作无副作用改善；若 primary 本身为中性灰墙（无确定性彩度）而被误判，则由 §3.2.1 噪底门控排除。若目标无显著变化而存在代价 → `worse`（`side_effect_cost_without_target_improvement`）；目标改善但副作用 `UNMEASURED` → `unverified`（`side_effect_not_measured`）。

判定完全由 core `isp_eval_module_result_finalize` 按契约 §4.2 表生成，模块不自行写“全面改善”。

---

## 5. 阈值清单（项目经验值，不是标准）

以下常量冻结于 `src/chroma_nr/chroma_nr.c` 顶部；调整必须同步文档与测试。

| 常量 | 值 | 单位 | 用途 |
|---|---|---|---|
| `CHROMA_BLOCK_SIZE` | `8` | UV sample | 平面去趋势块最大边长（按 `ceil(cw/8)` 等分） |
| `CHROMA_MIN_ROI_SIDE` | `3` | UV sample | primary 映射后最小采样宽高 |
| `CHROMA_ZERO_BASELINE_NOISE` | `0.05` | C code | A 侧色度波动视为零基线的上限 |
| `CHROMA_TARGET_MIN_ABS_DELTA` | `0.25` | C code | 目标显著变化的最小绝对差（改善/退化共用） |
| `CHROMA_TARGET_MIN_REL_DELTA` | `0.10` | ratio | 基线非零时目标显著变化的最小相对差（10%） |
| `CHROMA_FLAT_TEXTURE_MAX` | `20.0` | C code | primary 视为平坦色度区的最大平均绝对邻域差，严格大于报异常 |
| `CHROMA_CLIP_FRACTION_MAX` | `0.50` | fraction | primary U/V 裁切占比上限，严格大于报异常 |
| `CHROMA_GUARD_EDGE_MIN_BASE` | `1.0` | C code | guard 平滑色边梯度绝对下限 |
| `CHROMA_GUARD_EDGE_VS_PRIMARY_NOISE` | `1.5` | ratio | guard 色边梯度相对 primary 噪声的最小倍数（排除“彩色噪声平坦块”当彩边） |
| `CHROMA_GUARD_SAT_MIN_BASE` | `4.0` | C code | guard 视为有真实色度内容的最小确定性饱和度（还须 ≥ `guard_chroma_saturation_floor`） |
| `CHROMA_EDGE_LOSS_ABS` | `0.5` | C code | 色边梯度绝对损失门限 |
| `CHROMA_EDGE_LOSS_REL` | `0.12` | ratio | 色边梯度相对损失门限（12%） |
| `CHROMA_SAT_MIN_BASE` | `4.0` | C code | primary/guard 饱和度证据的最小确定性饱和度（还须 ≥ 对应 `*_saturation_floor`） |
| `CHROMA_SAT_LOSS_ABS` | `1.0` | C code | 饱和度绝对损失门限 |
| `CHROMA_SAT_LOSS_REL` | `0.15` | ratio | 饱和度相对损失门限（15%） |
| `CHROMA_SAT_BLOCK_SIZE` | `4` | UV sample | 确定性彩度稳健均值向量的最大分块边长（`ceil(cw/4)` 等分） |
| `CHROMA_SAT_CONF_K` | `3.0` | ratio | 置信噪底乘子：`floor_b = K · 块均值噪声 RMS 半径`（各向同性下约 4.24σ/√n，超过概率 ~1.2e-4/块） |
| `CHROMA_DIFF_MEDIAN_TO_SIGMA` | `0.95` | ratio | 邻接差中位数到逐通道噪声 σ 的标定系数（高斯 `median|Δ|≈0.954σ`；均匀噪声略保守） |

已知局限与边界：

- `primary_chroma_noise` 在原始 UV 码值域计算，不根据亮度/饱和度做增益归一化；因此大幅去色或改变色度幅度会按比例缩小噪声并被目标指标看到——这正是确定性饱和度损失门限与 anti-misjudgment 存在的原因；轻微饱和度变化（<15% 或绝对 <1 C code）不会触发拦截。
- 确定性饱和度对每个 ROI 的 ≤4×4 UV 块取空间均值向量模，再聚合；它能处理跨块/跨 ROI 的空间色彩抵消（如左右相反色块或多个 primary 的色度向量互相抵消），但若相反颜色在每个 4×4 块内部完全等量交替（高频棋盘式色度），块均值会互相抵消而低估饱和度；此时 guard 彩边梯度仍能反映彩边损失，primary 也可能触发平坦区纹理异常。
- 噪声尺度由邻接差中位数估计，若整个 ROI 被高密度、全幅的细彩纹覆盖（邻接差中位数本身被确定性纹理抬高），置信噪底会被抬高、确定性饱和度可能被判为证据不足而转 UNMEASURED（保守：不据此宣称 clean improved）。
- primary 为中性灰（`U=V=128`）时，确定性 `primary_chroma_saturation` 约为 0 而 `primary_chroma_saturation_floor` 由噪声决定；此时 primary 饱和度损失不触发，去色保护依赖 guard 的饱和彩边证据。若 primary 与 guard 都饱和/彩色，primary（anti-misjudgment）与 guard（cost）两处都会检查。
- 低饱和带噪区域若确定性饱和度低于 `*_floor`，被视为饱和度证据不足、不触发饱和度损失；真实去色若同时有显著彩边梯度下降仍可由 guard 侧捕获；阈值与置信噪底调整须同步文档与测试。
- 色边梯度使用固定 3×3 盒式平滑后的 UV 计算；它抑制单像素噪声，但对极窄（1 UV 采样宽）的彩边细节不敏感，且理想阶跃经 3×3 盒式模糊的相对降幅约 16%，因此经验门限定为 12%。真机细彩边/强非线性滤波需结合视觉复核；阈值调整须同步测试。
- 平坦区异常门限 20 C code 对强色度噪声平坦区可能接近；细小局部色边/斑点可能不足以触发 `primary_not_flat` 但会抬高目标噪声与纹理诊断，真机取 ROI 时应避开。
- 确定性饱和度对 guard 大幅空域模糊导致的边缘混合会有小幅下降（与色块尺寸/分块边界相关）；若 guard 很窄且遮住整幅边界，模糊可能同时触发 guard 饱和度损失/色边损失（均为 COST）；这是设计上偏向“不把去色/大幅混合当无代价改善”的保守行为。
- 仅分析原生 UV 样点，不做 YUV→RGB；色度幅度/饱和度以中性 128 为原点，`range=limited` 时未把 16..240 映射到 0..255，跨 range 对比由 pair reader 保证 A/B 相同，不跨案例比较绝对幅度。

---

## 6. ROI 与夹具构造建议

### 6.1 ROI 建议

- 单帧 NV12，宽高偶数；建议至少 48×32；`primary` 与 `guard` 可不重叠，也可相邻（本实现按 ROI 独立读取/平滑，不跨 ROI 混合）。
- `primary`：平坦色度区域（可带噪声），建议亮度 ROI 原点与宽高尽量为偶数，且映射后 UV 采样至少 3×3（建议 ≥8×8 UV 采样，即亮度 ≥16×16 的偶数矩形）；内部不要有色边/彩色纹理；选非裁切色度（避免 limited 的 16/240 或 full 的 0/255 端）。推荐使用带一定饱和度且远离裁切的平坦色块（如 `U=176, V=80` 或 `U=160, V=96`），这样 primary 饱和度损失可测；中性灰平坦块也可评估色度噪声，但去色保护主要依赖 guard。在 64×48 帧上可用 `[roi.flat_color] x=0 y=0 width=24 height=24 role=primary`（映射 12×12 UV 样点）。
- `guard`：必须含**高对比饱和彩边**，建议亮度 ROI 宽高为偶数且至少映射 4×4 或更大 UV 采样；两侧色块各至少 4–8 个 UV 采样宽，避免整块模糊时均值饱和度骤降。示例：一侧 `U=64,V=128`，另一侧 `U=192,V=128`（色度矢量差 128 C code，平均饱和度约 64 C code），边缘位于 ROI 内部远离边界。仅灰度/亮度纹理而 UV 恒定（`U=V=128`）不能作为 chroma_nr 的有效 guard，会得到 `no_chroma_guard_evidence` / UNMEASURED。在 64×48 帧上可用 `[roi.color_edge] x=32 y=8 width=32 height=24 role=guard`（映射 UV 16×12，贴右下边界也可正常工作）。
- 多个 primary/guard ROI 可同时存在，按采样点/边数池化；多个 guard ROI 的 3×3 平滑分别在各 ROI 内截断，不跨 ROI 取样。
- 允许 ROI 贴右/下帧边界；色度坐标必须落在 `width/2 × height/2` 原生 UV 网格内；所有读取按 `stride_uv` 寻址，padding 忽略。

### 6.2 夹具构造（同源 OFF/ON 单帧）

`tests/chroma_nr/test_chroma_nr.c` 使用 48×32 NV12 内存源（primary 亮度 `[0,0,16,16]` → UV `(0,0,8,8)`；guard 亮度 `[16,8,32,24]` → UV `(8,4,16,12)`）：

1. **正例（改善且无副作用）**：primary 平坦彩色 `U=176, V=80`：A 加确定性均匀噪声 `±5`（U/V 独立），B 同基值加 `±1`；guard 垂直高对比彩边（左 8 采样 `U=64`、右 8 采样 `U=192`，`V=128`）：A 噪声 `±4`，B 噪声 `±1`。期望 `primary_chroma_noise` 明显下降（>10% 且绝对差 >0.25 C code），guard 彩边梯度损失 <12%、饱和度损失 <15%、primary 饱和度损失 <15% → `improved`/`target_improved`，副作用 `clean`。
2. **无变化**：B 为 A 的逐字节拷贝（含噪声与彩边相同）→ 所有指标 A=B、`no_significant_change`、副作用 `clean`。
3. **反向**：A primary 噪声 `±1`，B 同基值噪声 `±6` → 目标上升 → `worse`/`target_outcome_worse`。
4. **改善但有代价（色边扩散/过度模糊）**：B 从 A 在 primary 与 guard 采样框内各做 3×3 盒式模糊（框内截断/边界复制）。primary 平坦噪声大跌、色彩幅度保持；guard 彩边经二次平滑后梯度下降 >12%（典型约 16%），同时大尺寸色块使 guard 饱和度平均损失 <15% → `improved_with_cost`/`target_improved_with_side_effect_cost`，副作用 `cost`、note 含 `guard_chroma_edge_loss=`。
5. **去色反例（防误判）**：B 从 A 在 primary 与 guard 框内把 `(U-128, V-128)` 乘 0.75（拉向中性 128），UV 噪声随之降到 75%（原本会被判改善），但 primary/guard 饱和度损失约 25% ≥15% 且绝对损失 >1 C code → `anti_misjudgment:chroma_saturation_loss`，`unverified`，副作用 `cost`，note 含 `primary_chroma_saturation_loss=` 与 `guard_chroma_saturation_loss=`。
6. **证据不足**：删去 guard ROI → 目标改善但副作用 `unmeasured`（`missing_roi:guard`），`unverified`/`side_effect_not_measured`；guard 填中性 `U=V=128` → `no_chroma_guard_evidence`；guard 填带噪声的彩色平坦块（无真实彩边）→ 同样因相对噪声门限判 `no_chroma_guard_evidence`（guard 饱和度仍报告实测值），不得 clean。
7. **平坦区异常**：primary 填 U 64/192 强色块图案（纹理远超 20 C code）→ `primary_not_flat:...`；primary 全 255（full）或 U=16/V=240（limited）→ `primary_clipped:...`；primary 亮度 ROI 4×4（仅映射 2×2 UV 采样）→ `primary_too_small:...`。均应全部指标无效 + `unverified`。
8. **异常输入/尺寸/stride**：`frame_count=2` → `unsupported_frame_count`；`switch_confirmed=no` → `switch_not_confirmed`；源截断 → `source_eof_before_expected_frame`；RGB24 源 → `unsupported_format`；奇宽 NV12 → `source_info_invalid`；padded `stride_y/stride_uv`（`stride_uv` 必须为偶数且 ≥ width）填不同哨兵（0x00/0xA5/0xFF）、A/B 不同 stride 与紧致 stride 所有指标一致；guard ROI 贴右下边界正常；帧视图 `stride_uv < width` 被 pair reader 以 `invalid_frame_view` 拒绝；帧视图尺寸与 source info 不符报 `frame_view_mismatch`；奇数坐标/奇数尺寸 ROI 的原生采样映射不越界；`warmup_frames=1` 时预热帧垃圾内容被跳过且指标与单帧夹具一致。
9. **灰墙去色噪反例（与原算法对照）**：primary 中性灰 `U=V=128` 叠加强随机色噪 `±18`，B 降噪到 `±1`；guard 用多色饱和彩条/彩边（如合成 `synthetic_chroma_nr` 的红/灰/蓝/灰/绿条，或 `paint_uv_guard_bars`）保持不变。旧定义按逐样点平均幅度把 A≈14.12→B≈1.12 误判为“饱和度下降 92.1%”；新定义 `primary_chroma_saturation` A/B 均≈0（噪底 A≈12.33、B≈1.12），无 primary 饱和度损失 → `improved`/`target_improved`/`clean`。若再把 guard 彩条全部抹为 128（`synthetic_chroma_nr_sidefx`），guard 确定性饱和度与彩边梯度 100% 下降 → `guard_chroma_saturation_loss` + `guard_chroma_edge_loss` 触发 `COST` → `improved_with_cost`（不触发 primary anti-misjudgment）。
10. **低饱和带噪反例**：primary 确定性色度偏移很小（如 `U=132,V=128`）叠加 `±18` 噪声，B 降至 `±1` 同基值：旧定义因噪声云缩小出现 >15% 假损失；新定义 A 侧信号低于噪底、噪底远高于 B，不触发饱和度损失 → `improved`/`clean`。若确定性偏移 `U=144`（偏 16 C code）被真实去色 25% 到 `U=140`（偏 12）并同时降噪，新定义仍测得 ≥15% 的确定性饱和度损失 → `anti_misjudgment:chroma_saturation_loss`/`unverified`/`cost`。
11. **空间色彩抵消反例**：(a) guard 左右各半相反色度（`U=64` 与 `U=192`，`V=128`），全 ROI 带符号均值向量模≈0；A/B 对比保留真实块模（A≈64→B≈48，去色 25%）仍被识别为 guard 饱和度/色边代价 → `improved_with_cost`。(b) 两个 primary ROI 分别偏色 `+32` 与 `-32`（合成带符号均值≈0），B 对两者去色 25% 同时降噪；逐块/逐 ROI 模聚合仍测得 `primary_chroma_saturation` ≈32→24（≥15%），触发 `anti_misjudgment:chroma_saturation_loss`/`unverified`。
12. **全局去色反例**：彩色 primary（`U=176,V=80`）+ 饱和彩边 guard，B 对整帧所有 UV 采样把 `(U-128,V-128)` 乘 0.75（噪声随之降到 75%），目标噪声仍显著下降；primary 确定性饱和度约 68→51、guard 约 64→48 且彩边梯度下降 25% → `primary_chroma_saturation_loss` anti-misjudgment 拦为 `unverified`/`anti_misjudgment:chroma_saturation_loss`，副作用 `COST`，note 同时含 primary/guard 饱和度损失与彩边损失。

构造要点：A/B 必须同源、同帧、同 ROI；色度噪声为 8-bit 码值域内独立 U/V 噪声。构造“去色反例”时若 primary 为中性灰，则只会看到 guard 饱和度损失；建议至少一个饱和彩色区域（primary 或 guard）以覆盖真实饱和度保护。带强噪声的 primary 中性灰墙需要同样具备足够强彩边/多色条的 guard（经 3×3 平滑的彩边梯度需 ≥ `1.5 × primary_noise_A`），否则 guard 证据不足会按规则转 `unmeasured`/`unverified`。

---

## 7. 测试覆盖与构建验证

### 7.1 内存自测（`tests/chroma_nr/test_chroma_nr.c`）

完全使用内存 NV12/RGB24 源（实现 `isp_eval_source_ops`），不依赖 `src/io`、不读写文件、不写项目外文件。覆盖：

- 正例、无变化、反向、改善但有代价（彩边模糊且饱和度损失低于门限）、去色防误判；
- 缺 guard、guard 无彩边证据（中性/彩色平坦噪声块、1×1 采样 guard）、目标改善+副作用 unmeasured 拦为 `unverified`；
- 平坦区异常（非平坦/裁切/full 与 limited range、primary 映射后过小）；
- 零基线（A/B 常数色块；A 零基线 B 加噪 → `worse`，绝不 `improved`）；
- 证据不足/输入无效（多帧、开关未确认、源截断、RGB24、API 空指针、奇宽）；
- 异常尺寸与 stride 内存行为（padded `stride_y/stride_uv` 哨兵、不同 stride、A/B 不同 stride、右下边界 guard、非法 stride 视图、帧视图尺寸不匹配、奇数 ROI 映射）；
- 预热跳过与精确值核对、多 primary ROI 池化与合并 8×8 块网格结果一致、指标角色/方向/单位与 note 断言；
- 模块身份/标识断言：清单 token `chroma_nr` ↔ `ISP_EVAL_MODULE_CHROMA_NR`、`isp_eval_module_name` 名称、结果 `module`（不采用被错标的清单字段）、与 `luma_nr`/旧 `ISP_EVAL_MODULE_3DNR` 不混淆、不含 luma_nr 指标 ID。
- 饱和度噪声分离反例及与原逐样点幅度定义对照：中性灰墙 `±18→±1`（旧定义视作 92% 去色，新定义确定性饱和度 0/0、噪底 A>4，判 `improved`/clean）；低饱和带噪 `U=132±18→±1` 同基值（旧定义假损失 >15%，新定义 clean）与低饱和真实去色 25%（`U=144→140` 带噪，新定义仍 anti-misjudgment）；guard 相反色度空间抵消（全局带符号均值向量≈0，新定义 guard 饱和度≈64→48 识别代价 `improved_with_cost`）；多 primary ROI 相反色度抵消（合成均值≈0，新定义主饱和度≈32→24 触发 anti-misjudgment）；整帧所有 UV 乘 0.75 的全局去色（primary/guard 饱和度与彩边同时损失，拦为 `unverified`/cost）。

### 7.2 构建与集成验证

先以 `build/` 下临时独立 CMake 工程（GCC 8.1.0 + Ninja，C11，`-Wall -Wextra -Wpedantic`）纳入 `src/core`、`src/luma_nr`、`src/chroma_nr` 与两路测试独立验证（临时文件均在 gitignore 的 `build/` 内，不入库）；合入公共冻结基线 `9dfd40c` 与集成基线 `edbd6a0` 后，以仓库 `scripts/build.ps1 -BuildDir build/nr-fix -Clean` 完成真实公共头/顶层/CLI 全量验证：

- 独立构建与全量构建：Configure/Build 零告警；顶层自动登记 `src/chroma_nr` 与 `tests/chroma_nr`；CTest `87/87` 全绿（含 `chroma_nr.analysis`、`luma_nr.analysis`、`sharpness.analysis`、`dpc.analysis`、`despike.analysis`、`synth_detail.*`、`contract_next_modules`、`cli.next_modules` 与既有模块/报告/QA 测试）。
- CTest / 直接运行 `isp_eval_test_chroma_nr.exe` 输出 `chroma_nr: 384 checks passed`。
- 真实 CLI 端到端复核（`isp_eval_synth_detail --out build/nr-synth-fix` 生成 schema 1 样本，`isp_eval run` 逐例运行；修复前两例均为 `unverified` / `anti_misjudgment:chroma_saturation_loss`，note 误报 `primary_chroma_saturation_loss=92.1%`）：
  - `synthetic_chroma_nr`：退出码 0，`verdict: improved`、`verdict_reason: target_improved`、`side_effect: clean`；`primary_chroma_noise` 10.6867→0.847699 C code（delta=-9.83904）；`primary_chroma_saturation` 0→0、`primary_chroma_saturation_floor` 12.332→1.11648；`guard_chroma_saturation` 62.1937→62.1937、`guard_chroma_saturation_floor` 0→0；8 项指标、CSV 9 行（表头+8）与 8 个局部图文件正常写出。
  - `synthetic_chroma_nr_sidefx`：退出码 0，`verdict: improved_with_cost`、`verdict_reason: target_improved_with_side_effect_cost`、`side_effect: cost`；note `side_effect_cost: guard_chroma_saturation_loss=100.0%; guard_chroma_edge_loss=100.0%(A=19.35 B=0.00);`；`primary_chroma_saturation` 0→0 且无 primary 误报，`guard_chroma_saturation` 62.1937→0，目标噪声同正例下降。
  - `synthetic_chroma_nr_nochange`：退出码 0，`verdict: no_significant_change`、`side_effect: clean`，所有指标 delta=0。

`src/chroma_nr/CMakeLists.txt` 构建静态库 `isp_eval_chroma_nr` 并 `PUBLIC` 链接 `isp_eval_core`，非 Windows 平台为 `sqrt` 追加 `m`；`tests/chroma_nr/CMakeLists.txt` 挂载 `isp_eval_test_chroma_nr` 并注册 CTest `chroma_nr.analysis`。所有目标调用 `isp_eval_enable_warnings`。

---

## 8. 内存与复杂度

- 时间复杂度：`O(S_p + E_p + E_g × 9)`，其中 `S_p` 为 primary 原生 UV 采样点数，`E_p/E_g` 为 primary/guard UV 采样边数；确定性饱和度额外做常数遍邻接差直方图（每 ROI 每臂 2×256 直方图）与 ≤4×4 分块均值，仍与 ROI 采样数线性相关；guard 3×3 局部均值对每条边端点做常数邻域读取；单帧分析，无整帧缓存。
- 内存：**零堆分配**；固定栈上布局/统计结构（ROI 上限 16）与每 ROI 邻接差直方图（2 KiB 栈）；所有统计在当前帧视图生命周期内完成，不保留帧副本。
- 不读取 Y 平面像素、不读取 ROI 之外 UV 采样点或行填充字节（哨兵测试验证）；guard 3×3 平滑仅在各自 guard ROI 采样矩形内截断；不修改/释放源内存。

---

## 9. 当前状态与已知限制

1. **样本/QA 联调（已完成）**：已合入集成基线（含 `isp_eval_synth_detail` 的 `synthetic_chroma_nr` / `_sidefx` / `_nochange` 样本）；真实 CLI 复核三例分别为 `improved` / `improved_with_cost` / `no_significant_change`，修复了灰色墙去色噪被误判为饱和度下降 92.1% 的问题。W10 独立 QA 与全量回归已覆盖新模块文件链、报告字段及 `primary_chroma_saturation_floor`、`guard_chroma_saturation_floor` 两行指标；当前 v0.6.0 全量 CTest 273/273 通过。
2. **真机阈值复核**：`20.0 C code` 平坦度上限、`12%`/`0.5 C code` 彩边损失、`15%`/`1.0 C code` 饱和度损失、`4.0 C code` 饱和度证据下限、`CHROMA_SAT_CONF_K=3.0` 与邻接差中位数标定 `0.95`、`1.5×` 噪声相对彩边门限及 `0.05`/`0.25`/`10%` 目标带均为项目经验值，需按真机色度噪声/彩边场景复核并同步文档与测试；必要时评估对 UV 做亮度/饱和度归一化或改用更直接的边宽指标。既有损失阈值（`15%`/`1.0 C code`、`12%`/`0.5 C code`）未放宽，样本夹具未改动。
3. **单帧限制**：当前仅支持 `frame_count == 1`；多帧序列返回 `UNVERIFIED`（`unsupported_frame_count`），如需多帧平均/时域色度 NR 支持另行扩展契约与实现。
