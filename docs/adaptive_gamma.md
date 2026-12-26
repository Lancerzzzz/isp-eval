# Adaptive Gamma 评估器（v0.4 / `isp_eval_eval_adaptive_gamma`）冻结分析定义

本文档冻结 `src/adaptive_gamma` 中 `isp_eval_eval_adaptive_gamma` 的输入约束、目标匹配、流式算法、指标定义、阈值、副作用检查、防误判规则与已知局限。实现位于 `src/adaptive_gamma/adaptive_gamma.c`，测试位于 `tests/adaptive_gamma/test_adaptive_gamma.c`。公共头、顶层 CMake、清单 schema、契约与其它模块目录均未改动；接口遵循 `docs/contract.md` §12、`docs/next.md` §7 与 `include/isp_eval/*.h`。本文档中的全部阈值均为**项目内部经验值，不是行业标准或真实 ISP 验收规范**。

> 定位声明：本模块是**离线、输出域、文件级**时序评估器，只比较同源 NV12 A/B 输出序列与外部 PPM 目标参考的差异。它**不**读取 RAW、**不**控制 ISP/EVE、**不**验证实时自适应 Gamma 闭环收敛或设备自治收益，也不能认证 AE/Gamma 寄存器、增益或固件行为。结论仅描述本清单中的离线样本对比。

---

## 1. 输入范围与前置条件

| 项 | 约定 |
|---|---|
| 模块/函数 | `isp_eval_eval_adaptive_gamma`，结果 `module = ISP_EVAL_MODULE_ADAPTIVE_GAMMA`（枚举 22）；库目标 `isp_eval_adaptive_gamma` |
| 输入格式 | 仅 NV12 8-bit（`ISP_EVAL_PIX_NV12`）。A/B 的格式/宽高/帧数/range/matrix 由 `isp_eval_pair_reader_open` 统一校验一致；非 NV12 → `UNVERIFIED`，原因 `unsupported_format:expected_nv12:got=<format>` |
| 帧数 | `manifest->frame_count >= 2`（`warmup_frames` 允许）。`frame_count < 2` → `UNVERIFIED`，原因 `insufficient_frames:frame_count=<n><2` |
| 场景分段 | 计分帧按顺序切分：前 `floor(N/2)` 帧为**暗场状态**（`ref.dark`），其余 `N - floor(N/2)` 帧为**亮场状态**（`ref.bright`）。`N=2` 为 1 暗 + 1 亮；`N=5` 为 2 暗 + 3 亮 |
| 必需 ROI | 必须存在名为 `scene_target` 且 `role = primary` 的主区，以及名为 `flicker_guard` 且 `role = guard` 的保护区。缺失/角色不符 → `UNVERIFIED`（`missing_roi:<name>` / `roi_role_invalid:<name>:expected_<role>`） |
| 必需参考 | **同时必需** `ref.dark` 与 `ref.bright`（`valid = yes` 且已打开）。两者均必须为 PPM/RGB24 单帧目标输出参考，且宽高与臂帧完全一致；`isp_eval_ref_available` 的失败原因（`missing_reference:<kind>` / `invalid_reference:<kind>:<reason>` / `reference_not_opened:<kind>`）原样写入结果 |
| 参考退化检查 | 每个目标在 `scene_target` ROI 内的 luma 范围必须 `>= 2.0`，均值必须严格在 `(2.0, 253.0)` 内，否则 `degenerate_reference:<kind>:flat_target` 或 `degenerate_reference:<kind>:clipped_target` |
| 参考可区分性 | 两个目标在 `scene_target` ROI 内必须满足 `mean_luma(bright) - mean_luma(dark) >= 12.0` 且逐像素 `mean|L_bright - L_dark| >= 8.0`，否则 `references_not_distinguishable:...`（包含相近或明暗反置情形） |
| 必需副作用检查 | `flicker_guard` 内同状态相邻计分帧的时域闪烁；另外在 `scene_target` 检查目标过冲与新增裁切 |
| 流式约束 | 仅通过 `isp_eval_pair_reader_next` 逐帧读取 A/B；不保留帧视图、不囤积整段序列、不修改/释放/关闭源。峰值仅保留两个目标的 `scene_target` ROI RGB 缓冲、单帧输出 ROI RGB 缓冲和 `flicker_guard` 上一计分帧 Y（每臂各 1 字节/像素）；与序列长度 `N` 无关 |
| 预热帧 | `is_warmup == true` 的帧对只做顺序校验后跳过：不进入任何目标/场景/过冲/裁切累加器，不初始化也不更新 `flicker_guard` 上一帧缓冲；预热与计分绝对帧序必须连续且符合 `start_frame`/`warmup_frames`，否则 `sequence_order_invalid:...`；读到 EOF 时必须恰好消费 `warmup_frames` 个预热帧与 `frame_count` 个计分帧，否则 `insufficient_scoring_frames:...` |
| 失败语义 | 缺参考/ROI、参考退化、场景未触发、序列不足或坏帧 → 返回 `ISP_EVAL_OK` + `UNVERIFIED` + 明确原因，全部指标无效；仅 API 误用（`input/out == NULL`）与内存分配失败返回非 OK 错误码 |

参考读取校验失败原因：`reference_info_failed:<kind>:...`、`reference_format_invalid:<kind>:expected_ppm_rgb24:got=...`、`reference_format_invalid:<kind>:expected_full_rgb`、`reference_sequence_invalid:<kind>:expected_1_frame:got=...`、`reference_dimension_mismatch:<kind>:expected=WxH:got=WxH`、`reference_reset_failed:<kind>:...`、`reference_read_failed:<kind>:...`、`invalid_reference_frame:<kind>:...`、`reference_frame_mismatch:<kind>:...`、`reference_convert_failed:<kind>:...`。

---

## 2. 数值约定与固定指标（8 项）

- **luma 定义**：A/B 输出与目标 PPM 均先通过 core 唯一冻结换算 `isp_eval_frame_to_rgb8` 转为全范围 RGB8（NV12 按帧自带 `range`/`matrix`，目标 PPM 为 full-range sRGB 编码 RGB8），再计算 `L = 0.299*R + 0.587*G + 0.114*B`（单位 `luma code`，0..255 全范围）。两臂用同一公式，保证目标对比口径一致。
- **目标误差**：对每个计分帧，按其所在状态选用 `ref.dark` 或 `ref.bright`；在 `scene_target` ROI 内逐像素计算
  `e_rel = |L_out - L_target| / max(L_target, 16.0)`（`16.0` 为防除零下限，经验值）。
- **闪烁统计单位**：`flicker_guard` 使用原始 NV12 Y 码值（A/B 的 range/matrix 已由 pair reader 强制一致，码值差可直接比较）；单位 `Y code`。
- 所有有效指标值为有限 `double`；`delta` 由 core 统一按 `b - a` 报告；无效指标必填 `invalid_reason`。

| # | 指标 ID | role | direction | unit | 含义 |
|---|---|---|---|---|---|
| 1 | `adaptive_gamma_target_rel_error` | `target` | `lower_is_better` | `ratio` | `scene_target` ROI 全部计分帧、全部像素的平均相对目标 luma 误差（按匹配状态选择暗/亮目标） |
| 2 | `adaptive_gamma_dark_target_rel_error` | `side_effect`（诊断） | `lower_is_better` | `ratio` | 暗场计分帧的平均相对目标误差（用于状态级别防误判） |
| 3 | `adaptive_gamma_bright_target_rel_error` | `side_effect`（诊断） | `lower_is_better` | `ratio` | 亮场计分帧的平均相对目标误差（用于状态级别防误判） |
| 4 | `adaptive_gamma_target_luma_mae` | `side_effect`（诊断） | `none` | `luma code` | 全部计分帧、`scene_target` 像素的绝对 luma 误差均值 |
| 5 | `adaptive_gamma_scene_step_luma` | `side_effect`（诊断） | `none` | `luma code` | 亮场半段 `scene_target` 平均 luma 减去暗场半段平均 luma（A/B 各自值；场景触发证据） |
| 6 | `adaptive_gamma_flicker_guard_temporal_delta` | `side_effect` | `lower_is_better` | `Y code` | `flicker_guard` ROI 内**同一状态**相邻计分帧 `|Y_t - Y_{t-1}|` 的像素-转移平均值；跨暗→亮预设阶跃不计入 |
| 7 | `adaptive_gamma_target_overshoot_pct` | `side_effect` | `lower_is_better` | `% pixels` | `scene_target` 中输出 luma `> L_target + 8.0` 的像素占全部计分帧-像素的百分比 |
| 8 | `adaptive_gamma_target_clip_excess_pct` | `side_effect` | `lower_is_better` | `% pixels` | `scene_target` 中输出 luma 裁切（`<= 2.0` 或 `>= 253.0`）而匹配目标未裁切（`2.0 < L_target < 253.0`）的像素百分比 |

约束：指标 ID、role、direction、unit 与顺序固定；全部指标在成功路径上均有效，只有 `flicker_guard` 在无法形成同状态相邻帧对时无效（`insufficient_stable_pairs:dark=<transitions>,bright=<transitions>`）并且该次结果强制 `UNVERIFIED`。

---

## 3. 冻结的流式算法

### 3.1 帧处理与状态匹配

设 `N = manifest->frame_count >= 2`，`D = N / 2`（整数下取整），`B = N - D`。计分帧序号 `s = 0..N-1`：`s < D` 为暗状态（匹配 `ref.dark`），`s >= D` 为亮状态（匹配 `ref.bright`）。预热帧序号不计入 `s`。

对每个计分帧：
1. 校验 frame view 仍为 NV12、宽高/range/matrix 与 `arm_a` 源信息一致，否则 `frame_view_mismatch:...`。
2. 分别将 A/B 的 `scene_target` ROI 经 `isp_eval_frame_to_rgb8` 转为 RGB8，与对应状态的预载目标 ROI RGB（目标参考在流式循环前各自 reset/next 读取一帧并转换一次 `scene_target` ROI）逐像素比较，累加目标误差、暗/亮状态误差、绝对误差、输出 luma（用于场景阶跃）、过冲与裁切计数。
3. `flicker_guard`：仅在`当前状态 == 上一计分帧状态`时，计算 A/B 当前帧与上一计分帧在 ROI 内原始 Y 的绝对差之和，累加像素-转移样本数与该状态的转移次数，并用当前帧覆盖上一帧缓冲；首次进入状态或**跨暗→亮状态边界**时只重置上一帧缓冲，不产生任何差值和转移计数，确保预设场景阶跃不会被误算为闪烁。
4. 预热门控：`is_warmup` 帧任何累加器与上一帧缓冲都不更新。

### 3.2 参考与场景证据

- 在流式循环前完成参考可用性、格式/维度、退化与可区分性检查（见 §1），不满足直接 `UNVERIFIED` 且全部指标无效。
- 场景触发证据取 A 臂（OFF/基线输出）在 `scene_target` 的亮场平均 luma 减暗场平均 luma：必须 `>= 8.0 luma code`，否则 `scene_not_triggered:bright_minus_dark_luma=<x><8.00` → `UNVERIFIED`（全部指标无效）。该证据只使用像素，不读取 `source_frames`/`exposure_group`/`arm_*_config` 文本。

### 3.3 同状态闪烁与预设阶跃

- `flicker_guard_temporal_delta(arm) = sum_{同状态相邻帧对 t} sum_{p∈guard} |Y_t(p) - Y_{t-1}(p)| / (同状态帧对数 × |guard|)`。
- 只有暗场状态与亮场状态都至少形成 1 个同状态相邻帧对（等价于 `D >= 2` 且 `B >= 2`，即 `N >= 4`）时该指标有效。
- 若 `N < 4`：目标/场景指标仍按实际帧计算并报告，但 `flicker_guard_temporal_delta` 无效（`insufficient_stable_pairs:...`），副作用状态为 `UNMEASURED`（除非过冲/裁切已实测触发 `COST`），最终强制 `UNVERIFIED`，原因 `insufficient_frames:scoring_frames=<N>;need>=2_frames_per_scene_state`，绝不以不足段长通过。

---

## 4. 阈值清单（项目经验值，不是标准）

常量冻结于 `src/adaptive_gamma/adaptive_gamma.c` 顶部并在本文档登记；调整须同步修改文档与测试。

| 常量 | 值 | 单位 | 用途 |
|---|---|---|---|
| `AG_TARGET_DEGENERATE_RANGE` | `2.0` | luma code | 目标在 `scene_target` 内最小 luma 范围，低于则视为常数/退化目标 |
| `AG_TARGET_CLIP_MEAN_LOW` / `HIGH` | `2.0` / `253.0` | luma code | 目标均值裁切边界（严格开区间有效） |
| `AG_TARGET_MIN_SEPARATION_MEAN` | `12.0` | luma code | 亮目标均值减暗目标均值的最小分离度 |
| `AG_TARGET_MIN_SEPARATION_ABS` | `8.0` | luma code | 两目标逐像素平均绝对 luma 差的最小分离度 |
| `AG_TARGET_REL_FLOOR` | `16.0` | luma code | 相对误差分母下限，防止暗像素除零放大 |
| `AG_TARGET_ZERO_BASELINE` | `0.01` | ratio | A 目标相对误差视为零基线的上限 |
| `AG_TARGET_MIN_ABS_DELTA` | `0.02` | ratio | 目标相对误差显著变化的最小绝对差（改善/退化共用） |
| `AG_TARGET_MIN_REL_DELTA` | `0.10` | ratio | 非零基线目标显著变化的最小相对差（10%） |
| `AG_SCENE_MIN_STEP_LUMA` | `8.0` | luma code | A 亮场均值减暗场均值的最小场景阶跃证据 |
| `AG_OVERSHOOT_MARGIN` | `8.0` | luma code | 判定目标过冲的 `L_out - L_target` 正裕量 |
| `AG_OVERSHOOT_COST_PP` / `REL` | `2.0` / `0.25` | pp / ratio | 过冲代价最小绝对增量与相对增量（相对 `max(A,2.0)`） |
| `AG_CLIP_LOW` / `AG_CLIP_HIGH` | `2.0` / `253.0` | luma code | 输出裁切判定边界（目标在开区间内视为未裁切） |
| `AG_CLIP_COST_PP` / `REL` | `2.0` / `0.25` | pp / ratio | 新增裁切代价最小绝对增量与相对增量（相对 `max(A,2.0)`） |
| `AG_FLICKER_COST_ABS` | `0.5` | Y code | `flicker_guard` 时域差值最小绝对增量 |
| `AG_FLICKER_COST_REL` / `FLOOR` | `0.25` / `0.5` | ratio / Y code | 闪烁代价相对增量与分母下限（相对 `max(A,0.5)`） |
| `AG_LUMA_R/G/B` | `0.299/0.587/0.114` | ratio | 全范围 RGB8 luma 固定权重 |

---

## 5. 判定与防误判规则

### 5.1 目标判定（主指标 `adaptive_gamma_target_rel_error`）

对任意 `a,b` 使用统一显著性分类（参数 `zero=0.01, min_abs=0.02, min_rel=0.10`）：

```
if a <= zero:
    b - a >= min_abs ? WORSE : NO_SIGNIFICANT_CHANGE
else:
    a - b >= min_abs && (a-b)/a >= min_rel ? IMPROVED
    : b - a >= min_abs && (b-a)/a >= min_rel ? WORSE
    : NO_SIGNIFICANT_CHANGE
```

- `base_outcome` 由**整体**相对误差分类得到，保证状态加权帧平均意义下目标误差确实缩小/无变化/变差。
- **状态权衡防误判**：若 `base_outcome == IMPROVED`，但暗状态或亮状态单独分类为 `WORSE`（例如只牺牲暗场换取亮场总体误差下降，或全局盲移导致某状态变差），则调用 `set_unverified`，原因 `anti_misjudgment:state_tradeoff:dark=<a>-><b> bright=<a>-><b>`。盲提亮/盲压暗不能靠另一状态收益被判为改善。
- 零基线：A 已贴合目标（相对误差 `<= 0.01`）时绝不判 `IMPROVED`；B 偏离 `>= 0.02` 则 `WORSE`，否则 `NO_SIGNIFICANT_CHANGE`。
- A 与自身对照（A=B）目标误差完全相等 → `NO_SIGNIFICANT_CHANGE` / `no_significant_change`，不判改善。

### 5.2 副作用代价（`flicker_guard` 闪烁 + 目标过冲/裁切）

| 检查 | 触发条件 | 说明 |
|---|---|---|
| 闪烁代价 `flicker_cost` | `flicker_valid` 且 `Δ = B - A >= 0.5 Y code` 且 `Δ >= 0.25 * max(A, 0.5)` | 保护区内状态内时域抖动增加；预设暗→亮阶跃被排除，不触发 |
| 过冲代价 `overshoot_cost` | `Δ = B - A >= 2.0 pp` 且 `Δ >= 0.25 * max(A, 2.0)` | `scene_target` 上新增/加重的目标正向过冲比例 |
| 裁切代价 `clip_cost` | `Δ = B - A >= 2.0 pp` 且 `Δ >= 0.25 * max(A, 2.0)` | `scene_target` 上新增的黑/白裁切比例 |

`any_cost = flicker_cost || overshoot_cost || clip_cost`。

副作用状态与 note：
1. `any_cost` → `COST`，note 以 `side_effect_cost:` 开头列出触发项数值/阈值；若闪烁因段长不足未测，附加 `flicker_not_assessed:<reason>`。
2. 否则若 `flicker_guard` 未测（`N < 4`）→ `UNMEASURED`，note `flicker_guard_not_measured: <reason>; overshoot/clip checked (not clean)`。
3. 否则 → `CLEAN`，note 以 `flicker_guard_stable:` 开头列出 A/B 闪烁、过冲、裁切值及阈值。

最终结论完全由 core `isp_eval_module_result_finalize` 生成：目标 `improved` + `CLEAN` → `improved`；+ `COST` → `improved_with_cost`；+ `UNMEASURED` → `unverified`（`side_effect_not_measured`）；目标 `no_significant_change` + `COST` → `worse`；目标 `worse` → `worse`；被 `set_unverified` 强制为 `inconclusive` 时保留显式原因（`scene_not_triggered`、`insufficient_frames`、`anti_misjudgment:state_tradeoff` 等）。

---

## 6. 已知局限与边界

- 目标匹配状态由**计分帧序号分段**（前 `floor(N/2)` 暗、其余亮）决定，不按像素在帧内逐像素检测明暗状态；场景内容必须在同一状态半段内保持同一目标语义。
- `scene_target` 目标参考必须是变亮度内容（非恒定图）；纯平坦目标图会被视为退化。目标 PPM 的 luma 由全范围 RGB8 固定权重定义，与 SV（sRGB 编码）显示口径一致，不等同于物理线性光亮度。
- 闪烁只在 `flicker_guard` 原始 Y 码值上统计状态内相邻帧平均绝对差；局部偶发单像素闪烁可能被区域均值稀释，真正稳定保护区的强闪烁则会明显抬高指标。`flicker_guard` 的预设暗→亮阶跃被有意排除，因此保护内容若在状态切换时本来就应改变亮度，不会因此被判代价。
- `N=2/3` 可报告目标误差与场景证据，但同状态闪烁证据不足，强制 `UNVERIFIED`；`N >= 4` 才有可判定的闪烁保护结论。
- 目标过冲/裁切阈值是项目经验值；`target_clip_excess_pct` 只统计目标未裁切而输出裁切的像素，目标自身裁切处不重复计罚。
- 本模块不测量真实 ISP 的自适应 Gamma 收敛速度、场景切换延迟、AE 联动或设备闭环，也不得把离线样本的 `improved` 解读为实机画质或系统闭环收益。

---

## 7. 测试覆盖与联调复现

### 7.1 自动测试（`tests/adaptive_gamma/test_adaptive_gamma.c`）

纯 C11、内存 NV12/RGB24 源，不依赖 `src/io` 与文件源，不写项目外文件。CTest 名：`adaptive_gamma.analysis`（执行文件输出 `adaptive_gamma test: 346 checks passed`）。覆盖：

- **正例与指标核对**：A 暗场偏亮 +20、亮场偏暗 -40，B 精确匹配暗/亮目标 → `improved`、副作用 `clean`；精确核对总相对误差 `0.2954545`、暗/亮状态误差、绝对 MAE、场景阶跃、闪烁 0、过冲/裁切百分比及全部指标 role/direction/unit。
- **无变化**：A=B（非零基线）→ `no_significant_change`；A=B=目标（零基线）→ `no_significant_change`，绝不 `improved`。
- **反向退化**：B 同时远离两个目标 → `worse`。
- **代价**：`flicker_guard` 状态内 100/110 交替 → `improved_with_cost`；目标过冲代价；输出裁切代价；且验证 **guard 跨暗→亮 100→140 预设阶跃不计闪烁**（侧效应保持 `clean`、`improved`）。
- **状态权衡防误判**：整体相对误差下降但亮场状态变差（暗场修正、亮场过冲）→ `unverified` + `anti_misjudgment:state_tradeoff`，不判改善。
- **场景切换/分割**：`N=5`（2 暗 + 3 亮，整数下取整）B 仅在下取整匹配下精度误差为 0；全序列同一场景 → `scene_not_triggered`。
- **帧数不足**：`frame_count=1` → `insufficient_frames:frame_count=1<2`；`N=2`、`N=3` 目标指标有效但闪烁无效 `insufficient_stable_pairs`、侧效应 `unmeasured`、强制 `unverified`（`insufficient_frames:scoring_frames=2|3`）。
- **预热不计分**：加 1 帧极端预热后所有 8 项指标 A/B 值与无预热运行一致到 `1e-9`，且预热未污染闪烁上一帧。
- **参考证据**：缺/无效/未打开 `ref.dark`/`ref.bright`、参考非 PPM（NV12）、多帧、尺寸不符、reset/next 失败、常数退化目标、近白裁切退化目标、暗/亮目标过近、暗/亮反置 → 全部明确 `unverified` + 原因，指标无效。
- **ROI/坏帧/流错误**：缺 `scene_target`、缺 `flicker_guard`、角色错误；计分帧 view 尺寸或 range 异常（`frame_view_mismatch`）；源中途读失败；源声明 4 帧但截断在 2 帧（`source_eof_before_expected_frame`）；A/B 帧数不匹配；`switch_confirmed=no`；非 NV12；API 空指针与缺 manifest。
- **边界/步幅**：紧凑 stride 与 A/B 不同填充 stride（20/24、18/20）指标一致到 `1e-9`，行/UV 填充哨兵字节不被改动或读取；右下角 `scene_target` ROI + 1x1 `flicker_guard`；额外未命名 ROI 被忽略且结果不变。

### 7.2 构建与运行

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build.ps1 -Clean
# 或指定内部构建目录：powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build.ps1 -BuildDir build/adaptive_gamma
```

`src/adaptive_gamma/CMakeLists.txt` 构建静态库 `isp_eval_adaptive_gamma` 链接 `isp_eval_core`；`tests/adaptive_gamma/CMakeLists.txt` 挂载 `isp_eval_test_adaptive_gamma` 并注册 CTest `adaptive_gamma.analysis`；全部启用 `-Wall -Wextra -Wpedantic`，要求零告警。顶层通过既有 `ISP_EVAL_MODULE_STREAMS` 自动发现目录；全量干净构建零告警、CTest 168/168 通过、0 skipped。

---

## 8. 合成样本与 QA 覆盖约定

1. **正常正例** `synthetic_adaptive_gamma`：`ref.dark` 与 `ref.bright` 均为带灰阶/纹理变化的 PPM 目标（禁止常数图），A 臂暗/亮半段分别偏离目标（如暗 +20、亮 -40），B 臂分段匹配目标；N=4 或 6，前半暗后半亮；`flicker_guard` 放置静态中性图案且 B 无状态内抖动；期望 `improved` / `clean`。
2. **预设阶跃不计闪烁**：同上正例，但 B 的 `flicker_guard` 在暗半与亮半保持不同稳定电平（半段边界发生一次阶跃），状态内无抖动；期望仍 `improved` / `clean`。
3. **闪烁代价反例**：B 在 `flicker_guard` 状态内交替 ±6~±10 Y 码值；目标误差仍改善但期望 `improved_with_cost`，报告含 `flicker_guard_temporal_delta`。
4. **过冲/裁切反例**：B 在 `scene_target` 部分像素超出目标 +12 或亮部打到 255 而目标未裁切；期望 `improved_with_cost` 并含过冲/裁切代价。
5. **无变化/反例**：A=B（同目标误差与漂移）期望 `no_significant_change`；B 远离目标期望 `worse`。
6. **场景未触发/分割**：全部计分帧同一亮度的 A 臂 → `unverified` + `scene_not_triggered`；N=5（暗 2/亮 3）验证整数下取整分割；N=2/3 期望 `unverified`（段长不足）。
7. **预热与证据负例**：`warmup_frames=1` 且预热帧内容极端，期望指标与无预热一致；依次构造缺少 `ref.dark`、缺少 `ref.bright`、`valid=no`、参考尺寸不符、常数或近白裁切目标、暗/亮目标不可区分、缺 `scene_target`/`flicker_guard`、坏帧 view、非 NV12、`switch_confirmed=no`，全部期望 `unverified` + 明确原因。
8. 所有样本标注 `provenance = synthetic_selfcheck` 与冻结 `data_note`，仅验证工具链与判定规则，不得表述为真实 ISP 自适应 Gamma 或设备闭环收益。
