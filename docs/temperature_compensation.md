# Temperature Compensation 评估器（v0.4 / `isp_eval_eval_temperature_compensation`）冻结分析定义

本文档冻结 `src/temperature_compensation` 中 `isp_eval_eval_temperature_compensation` 的输入约束、冷→热时序比较、流式算法、指标定义、阈值、副作用检查、防误判规则与已知局限。实现位于 `src/temperature_compensation/temperature_compensation.c`，测试位于 `tests/temperature_compensation/test_temperature_compensation.c`。公共头、顶层 CMake、清单 schema、契约与其它模块目录均未改动；接口遵循 `docs/contract.md` §12、`docs/next.md` §2 与 `include/isp_eval/*.h`。本文档中的全部阈值均为**项目内部经验值，不是行业标准或真实 ISP 验收规范**。

> 定位声明：本模块是**离线、输出域、文件级**时序评估器，只比较同源 NV12 A/B 序列在冷→热帧序下相对外部稳定目标 PPM 的漂移与误差，并检查 `color_guard` 保护区副作用。它**不**读取 RAW、**不**读取设备温度传感器/温度码、**不**把任何像素值或清单文本换算为摄氏度，也**不**控制或验证温补闭环收敛、设备遥测或实机画质收益。`source_frames`、`exposure_group`、`arm_a_config`、`arm_b_config` 仅作为可追溯元数据，绝不作为结构化温度真值。

---

## 1. 输入范围与前置条件

| 项 | 约定 |
|---|---|
| 模块/函数 | `isp_eval_eval_temperature_compensation`，结果 `module = ISP_EVAL_MODULE_TEMPERATURE_COMPENSATION`（枚举 25）；库目标 `isp_eval_temperature_compensation` |
| 输入格式 | 仅 NV12 8-bit（`ISP_EVAL_PIX_NV12`）。A/B 的格式/宽高/帧数/range/matrix 由 `isp_eval_pair_reader_open` 统一校验一致；非 NV12 → `UNVERIFIED`，原因 `unsupported_format:expected_nv12:got=<format>` |
| 帧数 | `manifest->frame_count >= 2`（`warmup_frames` 允许），帧序按清单声明为**冷→热**；`frame_count < 2` → `UNVERIFIED`，原因 `insufficient_frames:frame_count=<n><2` |
| 冷热分段 | 计分帧按顺序切分：前 `floor(N/2)` 帧为**冷半段**，其余 `N - floor(N/2)` 帧为**热半段**。`N=2` 为 1 冷 + 1 热；`N=5` 为 2 冷 + 3 热 |
| 必需 ROI | 必须存在名为 `scene_target` 且 `role = primary` 的主区，以及名为 `color_guard` 且 `role = guard` 的色彩保护区。缺失/角色不符 → `UNVERIFIED`（`missing_roi:<name>` / `roi_role_invalid:<name>:expected_<role>`） |
| 必需参考 | 必须 `valid = yes` 且已打开的 `ref.full_color`：PPM/RGB24 单帧**稳定目标输出参考**，宽高与臂帧完全一致；`isp_eval_ref_available` 的失败原因（`missing_reference:full_color` / `invalid_reference:full_color:<reason>` / `reference_not_opened:full_color`）原样写入结果 |
| 参考退化检查 | 目标参考在 `scene_target` ROI 内任一 RGB 通道空间范围必须 `>= 2.0`，且平均 luma 严格在 `(2.0, 253.0)` 内，否则 `degenerate_reference:full_color:flat_target` 或 `degenerate_reference:full_color:clipped_target` |
| 必需漂移证据 | A 臂（OFF/基线输出）在 `scene_target` ROI 的冷半段均值与热半段均值之间的 RGB 漂移必须 `>= 2.0 RGB code`，否则 `no_measurable_drift:cold_hot_drift=<x><2.00` → `UNVERIFIED`（全部指标无效） |
| 流式约束 | 仅通过 `isp_eval_pair_reader_next` 逐帧读取 A/B；不保留帧视图、不囤积整段序列、不修改/释放/关闭源。峰值仅保留目标参考 `scene_target`/`color_guard` ROI RGB 缓冲与单帧工作 RGB 缓冲，空间与序列长度 `N` 无关，时间 `O(N·(|scene_target|+|color_guard|))` |
| 预热帧 | `is_warmup == true` 的帧对只做顺序校验后跳过：不进入目标误差、冷/热均值、guard 误差、细节梯度或漂移累加器；预热与计分绝对帧序必须连续且符合 `start_frame`/`warmup_frames`，否则 `sequence_order_invalid:...`；读到 EOF 时必须恰好消费 `warmup_frames` 个预热帧与 `frame_count` 个计分帧，否则 `insufficient_scoring_frames:...` |
| 失败语义 | 缺参考/ROI、参考退化、无可测漂移、序列不足或坏帧 → 返回 `ISP_EVAL_OK` + `UNVERIFIED` + 明确原因，全部指标无效；仅 API 误用（`input/out == NULL`）与内存分配失败返回非 OK 错误码 |

参考读取校验失败原因：`reference_info_failed:full_color:...`、`reference_format_invalid:full_color:expected_ppm_rgb24:got=...`、`reference_format_invalid:full_color:expected_full_rgb`、`reference_sequence_invalid:full_color:expected_1_frame:got=...`、`reference_dimension_mismatch:full_color:expected=WxH:got=WxH`、`reference_reset_failed:full_color:...`、`reference_read_failed:full_color:...`、`invalid_reference_frame:full_color:...`、`reference_frame_mismatch:full_color:...`、`reference_convert_failed:full_color:scene_target|color_guard:...`。

---

## 2. 数值约定与固定指标（8 项）

- **RGB 域**：A/B 输出与目标 PPM 均先通过 core 唯一冻结换算 `isp_eval_frame_to_rgb8` 转为全范围 RGB8（NV12 按帧自带 `range`/`matrix`，目标 PPM 为 full-range sRGB 编码 RGB8），再做像素/区域统计；单位为 `RGB code` 或 `luma code`（0..255 全范围）。
- **luma 定义**：`L = 0.299*R + 0.587*G + 0.114*B`。
- **chroma 幅度定义**：`C = max(R,G,B) - min(R,G,B)`（饱和度/彩度代理）。
- **漂移定义**：对给定 ROI，分别计算冷半段与热半段各通道时间平均 RGB（跨该半段全部计分帧与 ROI 像素），漂移 `drift = (|R_hot - R_cold| + |G_hot - G_cold| + |B_hot - B_cold|) / 3`。
- 所有有效指标值为有限 `double`；`delta` 由 core 统一按 `b - a` 报告；无效指标必填 `invalid_reason`。

| # | 指标 ID | role | direction | unit | 含义 |
|---|---|---|---|---|---|
| 1 | `temperature_target_rgb_error` | `target` | `lower_is_better` | `RGB code` | `scene_target` ROI 全部计分帧与全部像素相对稳定目标的平均逐通道 RGB 绝对误差：`mean(|ΔR|,|ΔG|,|ΔB|)` |
| 2 | `temperature_cold_hot_drift` | `target` | `lower_is_better` | `RGB code` | `scene_target` ROI 冷半段均值与热半段均值之间的 RGB 平均通道漂移；A/B 各自值 |
| 3 | `color_guard_color_cast` | `side_effect` | `lower_is_better` | `RGB code` | `color_guard` 中相对目标色偏：`mean( (|Δ(R-G)| + |Δ(B-G)|) / 2 )` |
| 4 | `color_guard_chroma_error` | `side_effect` | `lower_is_better` | `RGB code` | `color_guard` 中彩度幅度相对目标的误差 `mean(|C_out - C_target|)`（同时检测降饱和与过饱和） |
| 5 | `color_guard_luma_error` | `side_effect` | `lower_is_better` | `luma code` | `color_guard` 中亮度/黑位相对目标的误差 `mean(|L_out - L_target|)` |
| 6 | `color_guard_clip_pct` | `side_effect` | `lower_is_better` | `% pixels` | `color_guard` 中输出 luma 裁切（`<= 1.0` 或 `>= 254.0`）而目标未裁切（`1.0 < L_target < 254.0`）的像素百分比 |
| 7 | `color_guard_detail_gradient` | `side_effect` | `higher_is_better` | `luma code` | `color_guard` 上 A/B 各自 RMSE 邻域亮度梯度（水平+垂直平方差均值开方；无边 ROI 为 0.0 且有效） |
| 8 | `color_guard_cold_hot_drift` | `side_effect` | `lower_is_better` | `RGB code` | `color_guard` ROI 冷半段均值与热半段均值之间的 RGB 平均通道漂移 |

约束：指标 ID、role、direction、unit 与顺序固定；成功路径上全部 8 项指标有效，失败路径全部无效并给出一致原因。

---

## 3. 冻结的流式算法

### 3.1 帧处理与冷热分段

设 `N = manifest->frame_count >= 2`，`C = N / 2`（整数下取整），热帧数 `H = N - C`。计分帧序号 `s = 0..N-1`：`s < C` 归入冷半段，`s >= C` 归入热半段。预热帧序号不计入 `s`。

对每个计分帧：
1. 校验 frame view 仍为 NV12、宽高/range/matrix 与 `arm_a` 源信息一致，否则 `frame_view_mismatch:...`。
2. 分别将 A/B 的 `scene_target` ROI 经 `isp_eval_frame_to_rgb8` 转为 RGB8：
   - 与预载稳定目标 `scene_target` RGB（参考在流式循环前 reset/next 读取一帧并转换两个必需 ROI 各一次）逐像素比较，累加平均逐通道 RGB 绝对误差；
   - 将输出 RGB 累加到对应臂/对应半段的 `scene_target` 通道和（用于目标误差、场景冷热均值与漂移）。
3. 分别将 A/B 的 `color_guard` ROI 转为 RGB8，与预载目标 `color_guard` RGB 逐像素比较，累加色偏、彩度误差、亮度误差、裁切计数、输出 RGB 半段通道和；并在同一 ROI 内计算水平+垂直邻接 luma 平方差与边数，用于 RMSE 邻域梯度。
4. 预热门控：`is_warmup` 帧任何累加器都不更新。

### 3.2 漂移与目标误差计算

- `temperature_target_rgb_error(arm) = Σ_frames Σ_{p∈scene_target} (|R-R_t|+|G-G_t|+|B-B_t|)/3 / (N · |scene_target|)`。
- 冷/热半段均值按 `scene_sum[arm][state][channel] / (对应半段帧数 · |scene_target|)` 计算，其中 `scene_sum` 只累加可见像素输出 RGB；`temperature_cold_hot_drift` 为两半段均值的三通道绝对差平均。
- 边界：`N=2` 时冷/热半段各 1 帧；`N` 为奇数时严格使用 `floor(N/2)` 冷帧（例如 `N=5` 为 2 冷 + 3 热）。
- 场景漂移证据：若 `drift(A) < 2.0 RGB code`，返回 `no_measurable_drift:cold_hot_drift=<x><2.00` 且全部指标无效；B 再大的改动也不能把“A 无可测漂移”变为通过。
- `color_guard_detail_gradient`：对每个计分帧与每个 guard 像素，累加右/下邻接 luma 差平方；`sqrt(Σ平方差 / 总边数)`；当 guard ROI 为 1x1 或 1×N 等无边情形时边数为 0，指标有效且取 `0.0`。
- 目标参考与 A/B 均只使用可见 ROI 像素，不读取 ROI 外的填充/边角字节（已用哨兵字节测试）。

---

## 4. 阈值清单（项目经验值，不是标准）

常量冻结于 `src/temperature_compensation/temperature_compensation.c` 顶部并在本文档登记；调整须同步修改文档与测试。

| 常量 | 值 | 单位 | 用途 |
|---|---|---|---|
| `TC_TARGET_DEGENERATE_RANGE` | `2.0` | RGB code | 目标在 `scene_target` 内最大单通道范围下限 |
| `TC_TARGET_CLIP_MEAN_LOW` / `HIGH` | `2.0` / `253.0` | luma code | 目标均值裁切边界（严格开区间有效） |
| `TC_MIN_DRIFT_EVIDENCE` | `2.0` | RGB code | A 臂冷→热漂移可测的最小证据门限 |
| `TC_ERROR_ZERO_BASELINE` | `0.25` | RGB code | A 目标误差视为零基线的上限 |
| `TC_ERROR_MIN_ABS_DELTA` | `0.5` | RGB code | 目标误差显著变化的最小绝对差 |
| `TC_ERROR_MIN_REL_DELTA` | `0.10` | ratio | 非零基线目标误差显著变化的最小相对差（10%） |
| `TC_DRIFT_ZERO_BASELINE` | `0.25` | RGB code | 漂移视为零基线的上限（仅用于分类器） |
| `TC_DRIFT_MIN_ABS_DELTA` | `0.75` | RGB code | 冷热漂移显著变化的最小绝对差 |
| `TC_DRIFT_MIN_REL_DELTA` | `0.15` | ratio | 非零漂移显著变化的最小相对差（15%） |
| `TC_CAST_COST_ABS` / `REL` | `1.5` / `0.25` | RGB code / ratio | 色偏代价最小绝对增量与相对增量（相对 `max(A,1.0)`） |
| `TC_CHROMA_COST_ABS` / `REL` | `2.0` / `0.20` | RGB code / ratio | 彩度（降饱和/过饱和）代价最小绝对增量与相对增量（相对 `max(A,1.0)`） |
| `TC_LUMA_COST_ABS` / `REL` | `2.0` / `0.20` | luma code / ratio | 亮度/黑位代价最小绝对增量与相对增量（相对 `max(A,1.0)`） |
| `TC_DETAIL_MIN_BASE` | `1.0` | luma code | 细节损失判定所需 A 的最低 guard 梯度基线 |
| `TC_DETAIL_COST_ABS` / `REL` | `0.5` / `0.20` | luma code / ratio | 细节损失最小绝对下降与相对下降（20%） |
| `TC_CLIP_LOW` / `TC_CLIP_HIGH` | `1.0` / `254.0` | luma code | 输出裁切判定边界（目标在开区间内视为未裁切） |
| `TC_CLIP_COST_PP` | `2.0` | pp | guard 新增裁切代价的最小百分点增量 |
| `TC_GUARD_DRIFT_COST_ABS` / `REL` | `1.5` / `0.25` | RGB code / ratio | `color_guard` 冷热漂移代价最小绝对增量与相对增量（相对 `max(A,1.0)`） |
| `TC_LUMA_R/G/B` | `0.299/0.587/0.114` | ratio | 全范围 RGB8 luma 固定权重 |

---

## 5. 判定与防误判规则

### 5.1 两个目标指标的显著性分类

对任意 `(a,b)`：
- 目标误差使用 `zero=0.25, min_abs=0.5, min_rel=0.10`；
- 冷热漂移使用 `zero=0.25, min_abs=0.75, min_rel=0.15`。

```
if a <= zero:
    b - a >= min_abs ? WORSE : NO_SIGNIFICANT_CHANGE
else:
    a - b >= min_abs && (a-b)/a >= min_rel ? IMPROVED
    : b - a >= min_abs && (b-a)/a >= min_rel ? WORSE
    : NO_SIGNIFICANT_CHANGE
```

分别得到 `err_status`（`temperature_target_rgb_error`）与 `drift_status`（`temperature_cold_hot_drift`）。

### 5.2 目标结论（要求目标误差与冷热漂移同时缩小）

| `err_status` | `drift_status` | 目标结论 |
|---|---|---|
| `IMPROVED` | `IMPROVED` | `IMPROVED` |
| 任一 `WORSE` 且另一 `IMPROVED` | 混合 | `INCONCLUSIVE` 并 `set_unverified`，原因 `conflicting_target_metrics:target_rgb_error=<s1>,cold_hot_drift=<s2>` |
| 任一 `WORSE`（无另一项 `IMPROVED`） | — | `WORSE` |
| 其他组合（如一项改善另一项无变化、两项均无变化） | — | `NO_SIGNIFICANT_CHANGE` |

- 这是保守设计：仅靠静态色偏修正降低平均目标误差但未减少冷→热漂移、或仅减少漂移却使目标误差不降/变差，均不判 `improved`；两项目标指标方向冲突时如实 `unverified`，不宣称温补有效。
- 零基线：A 目标误差已 `<= 0.25 RGB code` 时，B 增加 `>= 0.5` 判 `WORSE`，否则 `NO_SIGNIFICANT_CHANGE`。
- A 与自身对照（A=B）两项指标完全相等 → `NO_SIGNIFICANT_CHANGE` / `no_significant_change`，不判改善。

### 5.3 副作用代价（`color_guard` 防色漂/偏色/黑位/细节/降饱和）

令 `delta = B - A`（细节损失取 `detail_loss = A - B`）：

| 检查 | 触发条件 | 说明 |
|---|---|---|
| 色偏代价 `cast_cost` | `cast Δ >= 1.5` 且 `Δ >= 0.25*max(A,1.0)` | guard 相对目标的通道不平衡（偏色）加重 |
| 彩度代价 `chroma_cost` | `chroma_err Δ >= 2.0` 且 `Δ >= 0.20*max(A,1.0)` | guard 相对目标的彩度误差加重（降饱和或过饱和） |
| 亮度/黑位代价 `luma_cost` | `luma_err Δ >= 2.0` 且 `Δ >= 0.20*max(A,1.0)` | guard 亮度/黑位偏离目标加重 |
| 细节代价 `detail_cost` | `detail(A) >= 1.0` 且 `A-B >= 0.5` 且 `(A-B)/A >= 20%` | guard 清晰度/细节退化 |
| 裁切代价 `clip_cost` | `clip_pct(B) - clip_pct(A) >= 2.0 pp` | guard 新增黑/白裁切（目标未裁切处） |
| guard 漂移代价 `guard_drift_cost` | `guard_drift Δ >= 1.5` 且 `Δ >= 0.25*max(A,1.0)` | guard 冷→热色漂相对于 A 加重 |

`any_cost` 为上述任一触发。副作用状态与 note：
1. `any_cost` → `COST`，note 以 `side_effect_cost:` 开头列出全部触发项及 A/B 数值；
2. 否则 → `CLEAN`，note 以 `color_guard_clean:` 开头列出 A/B 色偏、彩度误差、亮度误差、细节损失、裁切与 guard 漂移。

最终结论由 core `isp_eval_module_result_finalize` 生成：目标 `improved` + `CLEAN` → `improved`；+ `COST` → `improved_with_cost`（温和补偿但有代价）；目标 `no_significant_change` + `COST` → `worse`；目标 `worse` → `worse`；混合目标指标强制 `unverified` 保留原因。

---

## 6. 已知局限与边界

- **冷→热顺序是清单声明**：模块按计分帧顺序前 `floor(N/2)` 冷、其余热，不推断真实温度数值或升温速率；`source_frames`/`exposure_group`/`arm_*_config` 仅作追溯文本，不解析任何“温度码”，像素值也绝不换算为 °C。
- **漂移采用 ROI 均值**：`scene_target` 与 `color_guard` 的冷热漂移按 ROI 的空间平均 RGB 计算。若同一 ROI 内不同区域向相反方向漂移，均值可能相互抵消；此时逐像素 `temperature_target_rgb_error` 与 guard 误差/细节/偏色指标仍会捕捉残余问题。该取舍使内存为常数级且与序列长度无关。
- `N=2` 为冻结的最低时序输入（冷 1 帧 + 热 1 帧），无状态内重复帧；此时目标误差、漂移与 guard 指标仍由两帧与稳定目标计算，但无法区分单帧噪声与真实漂移，需结合 `TC_MIN_DRIFT_EVIDENCE` 与真机数据复核。`N=1` 及更短一律 `UNVERIFIED`。
- `color_guard` 的副作用判定以 B 相对 A 的恶化为准：若 A 自身已存在较大偏色/裁切/细节损失而 B 未加重，不算 B 的代价；但报告仍如实给出 A/B 绝对误差值供解读。
- 稳定目标 PPM 必须包含空间变化（至少 `scene_target` 内单通道范围 `>= 2.0` 且均值不裁切）；常数/退化目标被拒绝。
- 目标误差与漂移阈值、guard 代价阈值均为项目经验值，不是行业温补规格；本模块不测量真实温度传感器闭环、温漂模型拟合、RAW 通道增益/寄存器变化，也不得把离线 `improved` 解读为实机温补闭环收敛或真实测温收益。

---

## 7. 测试覆盖与联调复现

### 7.1 自动测试（`tests/temperature_compensation/test_temperature_compensation.c`）

纯 C11、内存 NV12/RGB24 源（测试内将 RGB 场景编码为 full-range BT.601 NV12，4:2:0 色度按 2×2 块平均），不依赖 `src/io` 与文件源，不写项目外文件。CTest 名：`temperature_compensation.analysis`（执行文件输出 `temperature_compensation test: 404 checks passed`）。覆盖：

- **正例与指标核对**：稳定目标 PPM；A 冷半段贴合目标、热半段带 `(+15,+2,-12)` RGB 漂移，B 冷/热均补偿回目标 → `improved` / `clean`；核对 `temperature_target_rgb_error`（A≈9.6667/2、B≈0）、`temperature_cold_hot_drift`（A≈9.6667、B=0）、guard 色偏/彩度/亮度误差 B<A、裁切 0、细节梯度 >10、guard 冷热漂移、全部指标 role/direction/unit。
- **无变化**：A=B（两臂同样冷→热漂移）→ `no_significant_change`、侧效应 `clean`。
- **反向退化**：B 热半段双倍漂移 `(+30,+4,-24)` → `worse`。
- **guard 代价矩阵**：场景目标误差与漂移均改善，但 B 在 `color_guard` 上分别制造：(a) 热半段强蓝偏色 → `color_guard_color_cast` + `guard_cold_hot_drift` 代价；(b) 全帧去饱和/灰度化 → `color_guard_chroma_error` 代价；(c) 2×2 白块裁切 → `guard_clip` 代价；(d) 3×3 盒式模糊 → `guard_detail_loss` 代价且细节梯度下降 >15%；(e) 整体 +30 灰度抬升（黑位/亮度）→ `color_guard_luma_error` 代价。全部为 `improved_with_cost`、`COST`。
- **冲突目标指标反例**：B 静态偏移更小使目标误差改善，但冷热漂移加倍 → `unverified` + `conflicting_target_metrics:target_rgb_error=improved,cold_hot_drift=worse`。
- **无可测漂移**：A 冷热无漂移（以及 B 任意改动）→ `unverified` + `no_measurable_drift`，指标无效。
- **帧数**：`frame_count=1` → `unverified`（`insufficient_frames:frame_count=1<2`）；`frame_count=2` 最小输入在漂移证据充分且 B 改善时诚实 `improved`/`clean`。
- **冷热分割下取整**：`N=5`（2 冷 + 3 热），A 热漂移仅出现在第 3、4 帧（index 2,3），验证 `temperature_cold_hot_drift ≈ (2/3)*9.6667`、目标误差 ≈ `(2/5)*9.6667`、B 漂移 0、`improved`/`clean`。
- **预热不计分**：加 1 帧全白极端预热后所有 8 项指标 A/B 值与无预热运行一致到 `1e-9`。
- **追溯元数据不参与计算**：把 `source_frames`/`exposure_group`/`arm_a_config`/`arm_b_config` 改为类似 `temp_code=999C` 的文本，所有指标与结论完全不变（到 `1e-12`）。
- **参考证据**：缺/无效/未打开 `ref.full_color`、参考非 PPM（NV12）、多帧、尺寸不符、reset/next 失败、常数平坦目标、近白裁切目标 → 明确 `unverified` + 原因，指标无效。
- **ROI/坏帧/流错误**：缺 `scene_target`、缺 `color_guard`、角色错误；计分帧 view 尺寸或 range 异常（`frame_view_mismatch`）；源中途读失败；源声明 4 帧但截断在 2 帧（`source_eof_before_expected_frame`）；A/B 帧数不匹配；`switch_confirmed=no`；非 NV12；API 空指针与缺 manifest。
- **边界/步幅**：紧凑 stride 与 A/B 不同填充 stride（20/24、18/20）指标一致到 `1e-9`，行/UV 填充哨兵字节不被改动或读取；右下角 `scene_target`/`color_guard` ROI（`y=4` 贴底、`x=8` 贴右）；`color_guard` 为 1x1 右下角边界时细节指标有效为 0 且正例 `improved`/`clean`；额外未命名 ROI 被忽略且结果不变。

### 7.2 构建与运行

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build.ps1 -Clean
# 或指定内部构建目录：powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build.ps1 -BuildDir build/temperature_compensation
```

`src/temperature_compensation/CMakeLists.txt` 构建静态库 `isp_eval_temperature_compensation` 链接 `isp_eval_core`（非 Windows 平台为 `sqrt` 追加 `m`）；`tests/temperature_compensation/CMakeLists.txt` 挂载 `isp_eval_test_temperature_compensation` 并注册 CTest `temperature_compensation.analysis`；全部启用 `-Wall -Wextra -Wpedantic`，要求零告警。顶层通过既有 `ISP_EVAL_MODULE_STREAMS` 自动发现目录；全量干净构建零告警、CTest 168/168 通过、0 skipped。

---

## 8. 合成样本与 QA 覆盖约定

1. **正常正例** `synthetic_temperature_compensation`：`ref.full_color` 为带灰阶/色彩块的稳定目标 PPM（禁止常数图）；A 冷半段目标、热半段叠加温漂 RGB 偏移（如 R+15/B-12），B 冷/热均补偿回目标；N=4/6 冷前热后，`color_guard` 放彩色 2×2 块；期望 `improved` / `clean`。
2. **代价反例**：在正例基础上让 B 在 `color_guard` 分别出现偏色（蓝移）、去饱和、白/黑裁切、模糊细节损失、整体黑位抬升或附加 guard 冷热漂移；目标误差与场景漂移仍改善，期望 `improved_with_cost` 且报告 `side_effect_note` 含对应指标项。
3. **无变化/反例**：A=B（相同温漂）期望 `no_significant_change`；B 温漂加倍期望 `worse`；B 只改静态偏移使目标误差降但漂移升期望 `unverified` + `conflicting_target_metrics`。
4. **证据负例**：A 冷热无漂移期望 `unverified` + `no_measurable_drift`；缺少/无效/尺寸不符/常数/裁切 `ref.full_color`；`frame_count=1`；缺 `scene_target`/`color_guard`；坏帧 view；非 NV12；`switch_confirmed=no`。
5. **分割/预热/元数据**：N=5（2 冷 + 3 热）核对整数下取整漂移与误差；`warmup_frames>=1` 且预热帧内容与计分帧显著不同，验证指标与无预热一致；清单 `source_frames`/`exposure_group`/`arm_*_config` 写入伪温度码文本验证不被解析。
6. 所有样本保持 `provenance = synthetic_selfcheck` 与冻结 `data_note`；报告不得出现摄氏度、真实测温、设备闭环收敛或实机温补收益等未授权声明。
