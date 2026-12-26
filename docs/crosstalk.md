# crosstalk 评估器（`isp_eval_eval_crosstalk`）冻结分析定义

本文档冻结 `src/crosstalk` 中 `isp_eval_eval_crosstalk` 的输入约定、ROI 语义、指标定义、聚合方式、经验阈值、防误判规则与限制。实现位于 `src/crosstalk/crosstalk.c`，测试位于 `tests/crosstalk/test_crosstalk.c`，构建目标 `isp_eval_crosstalk` / `isp_eval_test_crosstalk`，CTest 名 `crosstalk.analysis`。

> 本文档只描述**项目内部冻结约定**；所有阈值均为**项目经验值，不是行业标准、规范或真机画质验收门限**。本模块只测**单帧同源 NV12 输出的症状**，不读取 RAW/Bayer、不推断传感器串扰根因，也不能仅凭 4:2:0 输出证明 Bayer 域原因。

---

## 1. 输入范围与前置条件

| 项 | 约定 |
|---|---|
| 入口函数 | `isp_eval_status isp_eval_eval_crosstalk(const isp_eval_eval_input *input, isp_eval_module_result *out, isp_eval_error *err)`，结果 `module = ISP_EVAL_MODULE_CROSSTALK`（清单 token `crosstalk`） |
| 格式 | 仅 NV12 8-bit（`ISP_EVAL_PIX_NV12`）；非 NV12 → `UNVERIFIED`，原因 `unsupported_format:expected_nv12:got=<format>` |
| 帧数 | 仅单帧：`manifest->frame_count == 1`；否则 `UNVERIFIED`，原因 `unsupported_frame_count:expected_1:got=<n>`。支持 `warmup_frames >= 0`：预热帧跳过，只分析唯一计分帧 |
| 必需 ROI | ≥1 个 `primary`（约定命名 `maze`）：平坦背景上附局部交替亮度串扰纹；每个 primary ROI 亮度宽高均 ≥ 4，否则 `primary_too_small:roi=<name>:min_4x4_luma` → 全部指标无效 + `UNVERIFIED`。缺 primary/越界由 `pair_reader_open` 统一拒绝并保留原因 |
| 副作用 ROI | ≥1 个 `guard`（约定命名 `texture`）：真实纹理区。缺失 → 副作用 `UNMEASURED`（`missing_roi:guard`）；存在但 A 侧无有效纹理（`guard_texture_detail(A) < 2.0` 或无邻接对）→ `UNMEASURED`（`no_texture_evidence`），绝不假报 `CLEAN` |
| 必需参考 | 无（不读取任何 `ref.*`） |
| 分析域 | Y 平面使用原始 8-bit 码值（0..255，不按 `range` 展开）；guard 饱和度使用原生 UV 网格原始 8-bit U/V 码值（中性 128，不做 limited→full 缩放/插值）。A/B 的 `format/width/height/frame_count/range/matrix` 由 pair reader 校验一致 |
| 流式约束 | 只通过 `isp_eval_pair_reader_next` 读取；**零堆分配**；不保留帧视图、不修改/释放源与像素、不关闭源；只读取 ROI 内像素，按各自帧的 `stride[0]` / `stride[1]` 步进，忽略行 padding |
| 失败语义 | 比较无法成立（开关未确认、A/B 不匹配、序列越界/缺帧、ROI 缺失/越界、非 NV12、多帧、读取/视图错误）或场景证据不足 → 返回 `ISP_EVAL_OK` + `UNVERIFIED` + 明确原因，并把全部指标置无效、副作用 `UNMEASURED`、note `not_measured: <reason>`；仅 API 误用（`out/input == NULL`）与加指标失败返回非 OK 错误码 |

本模块约定 ROI 名称仅为示例/样本建议；判定只依赖 `role = primary/guard`，不强制 ROI 名称。

---

## 2. 指标总表（固定 8 项，ID/角色/方向/单位冻结）

| # | 指标 ID | role | direction | unit | 定义 |
|---|---|---|---|---|---|
| 1 | `primary_maze_alternation` | `target` | `lower_is_better` | `Y code` | 所有 primary ROI 内对齐 2×2 亮度块（局部坐标 `dx,dy = 0,2,4,...`，不足 2 的行/列忽略）的交替分量 RMS：块 `(a b / c d)` 令 `h=(a-b+c-d)/4`、`v=(a+b-c-d)/4`、`k=(a-b-c+d)/4`，每块能量 `h²+v²+k²`，全部块合并 `sqrt(Σenergy / 块数)`。同时覆盖水平/垂直/棋盘交替及任意 2×2 高频纹理 |
| 2 | `primary_luma_texture` | `side_effect` | `none` | `Y code` | primary ROI 内水平+垂直亮度邻接差的 RMS（`sqrt(ΣΔY² / 边数)`），平坦区/局部串扰强度诊断 |
| 3 | `primary_mean_luma` | `side_effect` | `none` | `Y code` | primary ROI 全部亮度像素均值；用于压暗/提亮防误判 |
| 4 | `primary_clipped_fraction` | `side_effect` | `none` | `fraction` | primary ROI 亮度裁切占比：`limited` 时 `Y<=16` 或 `Y>=235`，`full` 时 `Y==0` 或 `Y==255` 记为裁切；分母为 primary 像素总数 |
| 5 | `guard_texture_detail` | `side_effect` | `higher_is_better` | `Y code` | guard ROI 内水平+垂直亮度邻接差的 RMS（真实纹理细节代理）；缺 guard 无效 `missing_roi:guard`；无证据无效 `no_texture_evidence` |
| 6 | `guard_mean_luma` | `side_effect` | `none` | `Y code` | guard ROI 全部亮度像素均值；用于全图压暗/提亮防误判 |
| 7 | `guard_chroma_saturation` | `side_effect` | `higher_is_better` | `C code` | guard 映射到原生 UV 网格后，≤4×4 分块均值向量模的去偏/噪底门控确定性饱和度（§3.2）；缺 guard 无效 `missing_roi:guard` |
| 8 | `guard_chroma_saturation_floor` | `side_effect` | `none` | `C code` | guard 确定性饱和度估计的置信噪底（按样点加权均值）；缺 guard 无效 `missing_roi:guard` |

`unit = Y code` / `C code` 为原始 8-bit 码值域单位；`fraction` 为无量纲 `[0,1]`。所有有效指标值均为有限 `double`；无效指标必填 `invalid_reason`。`delta = b - a` 由 core 统一报告，CSV 不输出百分比。

---

## 3. 冻结的单帧分析算法

A 为 OFF/基线臂，B 为 ON/候选臂。单帧 pair 的 A/B 视图必须在 `frame_index == start_frame` 且格式为 NV12、宽高等于源信息，否则 `frame_view_mismatch` / `sequence_order_invalid` 等全部指标无效。

### 3.1 primary 交替纹代理（`primary_maze_alternation`）

在 ROI 内按局部坐标对齐 2×2 块（不跨 ROI，不读取 ROI 外或 padding）。对块 `(a b / c d)`：

```
h = (a - b + c - d) / 4
v = (a + b - c - d) / 4
k = (a - b - c + d) / 4
energy = h*h + v*v + k*k
```

- 单色平坦背景 → `h=v=k=0`；1 像素棋盘（幅度 A）→ `k=A`，块能量 `A²`；1 像素竖/横交替条纹 → `h` 或 `v` 幅度 A；随机亮度噪声也会贡献。
- 所有 primary ROI 的块统一等权池化：`target = sqrt(Σenergy / N_blocks)`。
- 多个 primary ROI 只合并块能量/块数，不跨 ROI 取块。

### 3.2 辅助诊断与 guard 确定性饱和度

- `primary_luma_texture` / `primary_mean_luma` / `primary_clipped_fraction`：直接遍历 primary ROI 亮度像素；ROI 内邻接边（水平 `w-1 × h` + 垂直 `w × (h-1)`）累加差平方与边数。
- `guard_texture_detail` / `guard_mean_luma`：遍历 guard ROI 亮度像素与 ROI 内水平/垂直邻接对；与 primary 使用同一 RMS 邻接差定义。
- `guard_chroma_saturation`：guard ROI 全分辨率坐标映射到原生 UV 网格 `cx0=x/2, cx1=(x+w-1)/2, cy0=y/2, cy1=(y+h-1)/2`，只读取该矩形内原生 UV 对（无插值/上采样）：
  1. 对矩形内水平+垂直邻接 `|ΔU|`、`|ΔV|` 分别做 256-bin 直方图取中位数 `m_U,m_V`，`σ_U=m_U/0.95`、`σ_V=m_V/0.95`（无邻接对时 `σ=0`）。
  2. 按最大 4×4 UV 样点分块（`nbx=ceil(cw/4)`、`nby=ceil(ch/4)`，边界 `x0=bx*cw/nbx` 等）；块均值向量 `m=(meanU-128, meanV-128)`，`r²=|m|²`，`n=块样点数`，块均值总噪声方差 `noise_var=(σ_U²+σ_V²)/n`，置信噪底 `floor=3·sqrt(noise_var)`。
  3. 若 `r² > floor²`，`g=sqrt(max(0, r²-noise_var))`，否则 `g=0`。
  4. 按样点数加权池化：`sat=Σ(n·g)/Σn`，`floor=Σ(n·floor)/Σn`。

---

## 4. 证据、判定、副作用与防误判

### 4.1 异常与证据不足（绝不判提升）

| 情况 | 结果 |
|---|---|
| 缺 `primary` / ROI 越界 / 开关未确认 / A-B 不匹配 / 序列越界 / 缺源 | `pair_reader_open` 失败 → 全部指标无效 + `UNVERIFIED`，保留 `err.message` |
| 非 NV12 | `unsupported_format:expected_nv12:got=<format>` → 全部指标无效 + `UNVERIFIED` |
| `frame_count != 1` | `unsupported_frame_count:expected_1:got=<n>` → 全部指标无效 + `UNVERIFIED` |
| primary ROI 亮度宽或高 `< 4` | `primary_too_small:roi=<name>:min_4x4_luma` → 全部指标无效 + `UNVERIFIED` |
| primary 裁切占比（A 或 B）`> 0.50` | `primary_clipped:clipped_fraction=%.3f>0.50` → 全部指标无效 + `UNVERIFIED` |
| A 侧 `primary_maze_alternation < 1.0 Y code` | `scene_not_triggered:no_maze_pattern` → 全部指标无效 + `UNVERIFIED`（无有效串扰证据，B 即使更平也不判提升） |
| 缺 `guard` ROI | 目标指标照常计算；全部 guard 指标无效 `missing_roi:guard`；副作用 `UNMEASURED`；目标改善时 core `finalize` 判 `UNVERIFIED`/`side_effect_not_measured` |
| guard 存在但 A 侧 `guard_texture_detail < 2.0 Y code` 或无邻接对 | `guard_texture_detail` 无效 `no_texture_evidence`；其他 guard 诊断量可报告实测值；副作用 `UNMEASURED`（note 含 `no_texture_evidence`，不得称 clean） |

上述整体异常路径把全部指标无效并写同一原因；guard 证据不足路径保留目标指标以便报告实测目标，但最终仍因副作用未测被拦为 `UNVERIFIED`。

### 4.2 目标判定（仅看 `primary_maze_alternation`）

A 侧证据有效（`a >= 1.0 Y code`）后：

```
gain = a - b
loss = b - a
if gain >= 0.25 Y code and gain / a >= 0.10: base = IMPROVED
elif loss >= 0.25 Y code and loss / a >= 0.10: base = WORSE
else: base = NO_SIGNIFICANT_CHANGE
```

A/B 完全相同 → 目标无变化、副作用 `CLEAN`、`no_significant_change`，绝不判改善。

### 4.3 副作用代价与防误判

| 检查 | 触发条件（项目经验阈值） | 说明 |
|---|---|---|
| 亮度漂移 `mean_shift` | `|primary_mean_b - primary_mean_a| > 2.0` 或（guard 存在时）`|guard_mean_b - guard_mean_a| > 2.0` Y code | 防整图/区域压暗或提亮造成的幅度下降假提升 |
| 纹理细节损失 `detail_cost` | 要求 guard 纹理证据有效，且 `detail_A - detail_B >= 0.5 Y code` 且相对损失 `>= 12%` | 防整图/guard 模糊、去纹理被当作改善 |
| 彩度损失 `color_cost` | 要求 guard 饱和度证据有效（`sat_A >= 4.0` 且 `sat_A >= floor_A`），且 `sat_A - sat_B >= 1.0 C code` 且相对损失 `>= 15%` | 防整图去色；guard 无彩色证据时不触发该代价，但 note 注明 `chroma_saturation_unmeasured:no_color_evidence` |

`any_cost = mean_shift || detail_cost || color_cost`。副作用状态：

1. `any_cost` → `COST`；note 以 `side_effect_cost:` 开头列出 `luma_level_shift=`、`guard_texture_loss=`、`guard_chroma_saturation_loss=` 等触发项；若缺 guard 或无纹理证据附加 `missing_roi:guard;` / `no_texture_evidence;`。
2. 否则缺 guard → `UNMEASURED`（`missing_roi:guard`）。
3. 否则无纹理证据 → `UNMEASURED`（`no_texture_evidence`）。
4. 否则 → `CLEAN`；note 以 `texture_present:` 开头列出细节损失、亮度漂移、彩度损失（或彩度未测原因）。

**压暗/提亮防误判（anti-misjudgment）**：若基础 `target_outcome == IMPROVED` 且 `mean_shift`，模块调用 `set_unverified("anti_misjudgment:luma_level_shift")`，`target_outcome=INCONCLUSIVE`，副作用保持 `COST`，最终 `UNVERIFIED`。

其余组合由 core `finalize` 生成：目标改善 + 代价（模糊/去色）→ `improved_with_cost`；目标无变化 + 代价 → `worse`（`side_effect_cost_without_target_improvement`）；目标改善 + 副作用未测 → `unverified`（`side_effect_not_measured`）；目标变差 → `worse`。

---

## 5. 阈值清单（项目经验值，不是标准）

常量冻结于 `src/crosstalk/crosstalk.c` 顶部：

| 常量 | 值 | 单位 | 用途 |
|---|---|---|---|
| `CROSSTALK_MIN_PRIMARY_SIDE` | `4` | 像素 | primary ROI 最小宽/高 |
| `CROSSTALK_MAZE_MIN_EVIDENCE` | `1.0` | Y code | A 侧 maze 代理最小有效证据；低于即 `scene_not_triggered:no_maze_pattern` |
| `CROSSTALK_TARGET_ABS_MIN` | `0.25` | Y code | 目标显著变化最小绝对差 |
| `CROSSTALK_TARGET_REL_MIN` | `0.10` | ratio | 目标显著变化最小相对差（10%） |
| `CROSSTALK_CLIP_FRACTION_MAX` | `0.50` | fraction | primary 裁切占比异常上限（严格大于触发） |
| `CROSSTALK_GUARD_DETAIL_MIN` | `2.0` | Y code | guard 真实纹理细节最小有效基线 |
| `CROSSTALK_DETAIL_LOSS_ABS` | `0.5` | Y code | guard 纹理细节损失绝对门限 |
| `CROSSTALK_DETAIL_LOSS_REL` | `0.12` | ratio | guard 纹理细节损失相对门限（12%） |
| `CROSSTALK_MEAN_SHIFT_MAX` | `2.0` | Y code | primary/guard 平均亮度漂移门限（严格大于触发） |
| `CROSSTALK_SAT_MIN` | `4.0` | C code | guard 彩度证据最小确定性饱和度（还须 ≥ 噪底） |
| `CROSSTALK_SAT_LOSS_ABS` | `1.0` | C code | 彩度损失绝对门限 |
| `CROSSTALK_SAT_LOSS_REL` | `0.15` | ratio | 彩度损失相对门限（15%） |
| `CROSSTALK_SAT_BLOCK` | `4` | UV sample | 确定性饱和度最大分块边长 |
| `CROSSTALK_SAT_CONF_K` | `3.0` | ratio | 置信噪底乘子 |
| `CROSSTALK_DIFF_MEDIAN_TO_SIGMA` | `0.95` | ratio | 邻接差中位数到噪声 σ 的标定系数 |

---

## 6. 限制与边界

1. **只声明输出症状**：本模块只看 NV12 输出帧的亮度 2×2 交替代理与 guard 保留，不能从 4:2:0 输出证明传感器/Bayer 串扰原因，也不能区分串扰、去马赛克残差、压缩伪影或场景纹理；结论必须表述为“输出迷宫纹代理变化”。
2. **primary 内容假设**：primary 应为平坦背景 + 局部交替亮度串扰纹；若含真实纹理，纹理本身会抬高 `primary_maze_alternation` 并在 B 侧被模糊时被误报为下降。本模块不自动识别纹理，只要求 primary 最小 4×4 并通过 guard 约束副作用。
3. **交替代理不区分形状**：`h/v/k` 分解覆盖棋盘/条纹但不区分具体图案，也包含随机噪声贡献；极低幅度串扰（A 侧 RMS <1.0 Y code）会被判 `scene_not_triggered` 而非改善。
4. **局部 vs 全局变换**：guard 可捕获整图/guard 的模糊、去色、压暗；只作用于 primary 的局部模糊与串扰去除在单帧输出上不可区分，不保证识别。彩度去色仅在 guard 有确定性彩色证据（`sat_A>=4.0` 且 ≥噪底）时计入代价；灰度 guard 的去色不可测，note 会注明。
5. **亮度梯度/测量域**：目标/细节均为原始 Y 码值域，不做 range 展开或 gamma 校正；亮暗偏移会直接改变均值与幅度。有限幅下大幅压暗/提亮可能同时触发裁切异常（>50% 直接 `UNVERIFIED`）。
6. **GUI/真机限制**：阈值均为项目经验值，非行业标准；真实设备/场景需重新标定并同步实现、文档与测试。本仓库样本均为合成自检。
7. **单帧限制**：不支持多帧时域平均；`frame_count != 1` 直接 `UNVERIFIED`。

---

## 7. 测试覆盖与自测

`tests/crosstalk/test_crosstalk.c` 只使用内存 NV12/RGB24 源，不依赖 `src/io`、不写文件。覆盖：

- 改善（无代价）：A 侧 32×32 primary 局部 16×16 棋盘串扰（代理 10.0 Y code）、B 去除串扰、guard 真实纹理/彩条保持 → `improved`/`clean`，8 项指标角色/方向/单位与 ROI 命名断言；
- 无变化（A/B 逐字节相同 → `no_significant_change`/`clean`，所有指标 delta=0）；变差（A 代理 5→B 17.5 → `worse`）；
- 改善有代价：guard 亮度 3×3 盒式模糊（`guard_texture_loss`，note 含）与整帧 UV×0.70 去色（`guard_chroma_saturation_loss`）→ `improved_with_cost`；
- 防整图压暗：B 去除串扰同时整帧 Y−25 → `anti_misjudgment:luma_level_shift`/`unverified`/`cost`；
- 防整图模糊：整帧 3×3 模糊使目标下降但 guard 纹理损失触发 `COST` → `improved_with_cost`，绝不 `improved`；
- 防去色无目标变化：仅 guard 去色 → 目标无变化 + `COST` → `worse`（`side_effect_cost_without_target_improvement`）；
- 证据不足：缺 guard、guard 平坦（`no_texture_evidence`）、1×1 guard、A 无串扰纹（`scene_not_triggered:no_maze_pattern`）与幅度低于门限（RMS 0.5 <1.0）均 `UNVERIFIED`/全部指标无效或 `side_effect_not_measured`；
- 异常边界：primary 3×3 过小、primary 裁切 >50%、ROI 越界、奇 ROI 原点/尺寸（贴左/上边界，guard 贴右/下边界）、多帧、`switch_confirmed=no`、源截断、RGB24、缺 arm_a、帧视图尺寸不匹配、非法 stride 视图、API 空指针；
- padded stride 与预热：A 紧凑 stride 64/64、A/B padded stride 72/68 与 76/70（padding 填 0xA5/0x00/0xFF 哨兵）、A/B 不同 stride 与混合 stride 的 8 项指标 A/B 值逐项一致（`1e-12`）且 verdict 一致；`warmup_frames=1` 时预热帧垃圾内容被跳过，指标与单帧夹具一致。

模块自测经项目全量构建验证（C11 无扩展，`-Wall -Wextra -Wpedantic` 零告警）：
CTest `crosstalk.analysis` 通过，测试输出 `crosstalk: 306 checks passed`；
`tests/qa_optics` 经真实 CLI 覆盖 `crosstalk` 3 个正常例与 6 个负例及报告/局部图核对。

---

## 8. 集成现状与联调边界

- 本模块实现位于 `src/crosstalk/**`、`tests/crosstalk/**`、`docs/crosstalk.md`。公共接口已登记 `ISP_EVAL_MODULE_CROSSTALK` 枚举与 token `"crosstalk"`、`isp_eval_eval_crosstalk` 原型、顶层 `ISP_EVAL_MODULE_STREAMS` 与 CLI 调度。
- 样本/QA：`tools/synth_optics` 与 `tests/qa_optics` 已提供 `primary=maze` 与 `guard=texture` 的单帧 NV12 正常例及负例；真机素材需另行采集同源 OFF/ON 输出并复核阈值。
