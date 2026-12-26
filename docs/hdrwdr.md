# W4：HDR / WDR 轻量单帧 A/B 评估（`isp_eval_hdrwdr`）

本文件说明 `src/hdrwdr/` 中 `isp_eval_eval_hdr` 与 `isp_eval_eval_wdr` 的输入约定、指标定义、
项目启发式阈值、判定规则、测试覆盖与已知限制。公共契约见 [`docs/contract.md`](contract.md)。

## 1. 定位与声明边界

- 本模块是**评估器，不是 ISP**：它只读取调用方通过 `isp_eval_pair_reader` 提供的单帧 NV12 A/B
  输出，逐 ROI 统计 8-bit 亮度（Y）码值，不打开文件、不读 RAW、不模拟 ISP、不联网、不调用
  设备 SDK。
- **HDR**：比较同一曝光组的单曝光基线（A 臂，OFF）与融合输出（B 臂，ON）。目标指标同时覆盖
  暗部与亮部两端的**有效层次（gradation span）**与**局部对比（local contrast）**，并检查两端的
  剪切风险（暗部死黑 `shadow_crush`、亮部过曝 `highlight_clip`）。
- **WDR**：比较同一帧的 A/B 输出，目标指标看**暗部局部对比与有效层次**是否改善；亮部细节保持
  （`bright_local_contrast`）、亮部过曝（`highlight_clip`）和保护区/光晕（`guard_local_contrast`）
  作为副作用代价检查。
- **不宣称测得传感器动态范围**：所有指标都只是输出 8-bit NV12 Y 平面在指定 ROI 内的像素统计，
  与传感器满阱/信噪比/真实动态范围无关；模块文档、标签和 `side_effect_note` 均不输出“测得动态
  范围”之类表述。
- **不宣称排除动态鬼影**：单帧 A/B 没有运动/时间证据，无法排除融合动态鬼影、拖尾等风险。即使
  清单声明了 `ref.motion`，本实现也不做鬼影排除结论；成功评估的 `side_effect_note` 明确写
  `ghosting not assessed`，测试也断言不出现“已排除”类表述。
- **不把以下现象说成有效改善**：
  - 均匀提亮：给 ROI 内所有像素加同一常数不改变 4x4 块均值间的局部对比与层次跨度，目标变化为 0；
    若提亮把高光夹到上限，层次/局部对比反而退化并触发 `highlight_clip` 代价。
  - 噪声增加：局部对比与层次在 4x4 块均值上计算，块内零均值高频噪声不抬升块均值对比；同时
    `dark_noise`/`bright_noise` 会显著上升并计入副作用代价。
  - 截掉高光：亮部被钳到白上限会使亮部有效层次/局部对比塌缩，并抬高 `highlight_clip` 比例；
    HDR 中亮部目标指标退化会阻止 `improved`，WDR 中记为亮部代价。
- 阈值全部是**项目启发式**（见 §4），不是行业标准、不是传感器标定；真实数据上需要按数据集/
  ISP 复核或重标定。

## 2. 输入约定与 `UNVERIFIED`

### 2.1 最低支持输入

| 项 | 要求 |
|---|---|
| 格式 | 仅 NV12（8-bit，`limited` 或 `full` 均可）；PPM/RGB24 返回 `UNVERIFIED`（`unsupported_format:ppm`） |
| 序列 | 单帧：`frame_count = 1` 且 `warmup_frames = 0`；其他返回 `UNVERIFIED`（`unsupported_sequence: ...`） |
| 曝光来源 | `manifest->exposure_group` 必须非空；A/B 源必须非空且可比（由 `pair_reader_open` 校验） |
| 必需 ROI | 名为 `dark` 与 `bright` 的 **primary** ROI（大小写敏感、精确匹配）；缺失 → `UNVERIFIED` |
| 可选 ROI | 任一 `guard` ROI（优先选名为 `halo` 的 guard，否则取第一个 guard）；缺失不阻止评估 |
| 可选参考 | `ref.dark`、`ref.bright`、`ref.motion` 等均非必需；声明但未打开/无效的参考不阻止本模块评估 |

### 2.2 失败如何转成结果

- `isp_eval_pair_reader_open` / `next` 的失败（未确认开关 `switch_not_confirmed`、缺少 arm 源
  `missing_source:arm_a|arm_b`、`ab_mismatch: ...`、`sequence_out_of_range: ...`、
  `invalid_roi: ...`、`missing_roi` 等）原样把 `err.message` 写入 `verdict_reason`，结果为
  `UNVERIFIED`，`target_outcome = inconclusive`，`side_effect_status = unmeasured`，返回 `ISP_EVAL_OK`。
- 模块自身检查失败也返回 `ISP_EVAL_OK` + `UNVERIFIED`，原因：
  - `missing_exposure_source`：`exposure_group` 为空；
  - `unsupported_sequence: ...`：多帧或 `warmup_frames != 0`；
  - `unsupported_format:ppm`：非 NV12；
  - `missing_roi:dark` / `missing_roi:bright`：缺对应 primary ROI；
  - `roi_not_primary:dark` / `roi_not_primary:bright`：同名 ROI 存在但不是 primary；
  - `invalid_roi:dark|bright|guard`：ROI 在帧视图上越界或不可统计。
- 上述提前 `UNVERIFIED` 的结果不添加指标（`metric_count = 0`），由 core `finalize` 保留显式原因
  （而非改写成 `no_target_metric`），并带 `side_effect_status = unmeasured` 与非空说明。
- 仅 API 误用（`input == NULL`、`out == NULL`、内部容量故障）返回硬错误 `INVALID_ARG` /
  `INTERNAL`；参数合法但输入信息不足绝不返回硬错误或通过。
- 最终 `verdict` 与 `verdict_reason` 只由 `isp_eval_module_result_finalize` 按契约第 4.2 节推导，
  模块只设置 `target_outcome`、`side_effect_status/note` 与指标，不自行写“全面改善”。

## 3. 指标定义（全部在 Y 码值域，零 libm、零堆分配）

### 3.1 ROI 统计基元

对每个 ROI 的 Y 平面（按帧声明的 `range` 决定剪切阈值）：

- 黑白阈值：`limited` 时黑底 `16`、白顶 `235`；`full` 时黑底 `0`、白顶 `255`。
- 块划分：目标 4x4 像素一块；`nx = clamp(width/4, 2..min(width,1024))`（宽度 1 时 1 块，宽度 2..7
  时 2 块），`ny` 同理（无上限）；按整数比例把整个 ROI 完整划分成 `nx × ny` 块，不丢边缘像素。
  仅保留一行块均值（流式逐行统计）。宽 ROI 超过 1024 列时自动增大块宽；对常见 ≤4096 宽的帧
  即 4x4 块。
- `block mean`：块内全部 Y 的算术平均。
- `local_contrast`（单位 `code`）：所有水平相邻块均值差绝对值 + 垂直相邻块均值差绝对值的平均。
  单块 ROI 无相邻对时为 0。
- `gradation_span`（单位 `code`）：块均值四舍五入到 0..255 直方图后的 `P90 - P10`，表示 ROI 内
  有效层次跨度。均匀平移不改变该值。
- `noise`（单位 `code`）：ROI 内部列（`x` 属于 `[roi.x+1, roi.x+width-1)`）水平二阶差分幅值
  `|2*Y(x,y) - Y(x-1,y) - Y(x+1,y)|` 扣掉 1 code 量化死区后的 **P25**（0..509 直方图分位数）。
  线性渐变/均匀块的二阶差分经死区后为 0，因此该鲁棒高沟通量主要对像素级噪声/交替纹理敏感，
  较少把平滑斜率当成噪声；宽 `< 3` 时记 0。
- `crush_fraction`（单位 `ratio`，0..1）：ROI 内 `Y <= 黑底` 的像素占比。
- `clip_fraction`（单位 `ratio`，0..1）：ROI 内 `Y >= 白顶` 的像素占比。
- `guard_local_contrast`（单位 `code`）：guard ROI 的 `local_contrast`；方向 `none`（信息性），
  其**双向偏离**都可能是代价（升高=光晕/过冲/额外假对比，降低=细节丢失/过度平滑）。

### 3.2 HDR 指标（9 项）

| id | role | direction | unit | 含义 |
|---|---|---|---|---|
| `dark_local_contrast` | target | higher_is_better | code | 暗部 ROI 局部对比 |
| `dark_gradation` | target | higher_is_better | code | 暗部 ROI 有效层次跨度 |
| `bright_local_contrast` | target | higher_is_better | code | 亮部 ROI 局部对比 |
| `bright_gradation` | target | higher_is_better | code | 亮部 ROI 有效层次跨度 |
| `dark_noise` | side_effect | lower_is_better | code | 暗部 ROI 噪声代理（P25 水平二阶差分） |
| `bright_noise` | side_effect | lower_is_better | code | 亮部 ROI 噪声代理（P25 水平二阶差分） |
| `shadow_crush` | side_effect | lower_is_better | ratio | 暗部 ROI 死黑像素比例 |
| `highlight_clip` | side_effect | lower_is_better | ratio | 亮部 ROI 过曝像素比例 |
| `guard_local_contrast` | side_effect | none | code | 可选 guard ROI 局部对比（无 guard 时无效，原因 `missing_roi:guard`） |

### 3.3 WDR 指标（8 项）

| id | role | direction | unit | 含义 |
|---|---|---|---|---|
| `dark_local_contrast` | target | higher_is_better | code | 暗部 ROI 局部对比 |
| `dark_gradation` | target | higher_is_better | code | 暗部 ROI 有效层次跨度 |
| `dark_noise` | side_effect | lower_is_better | code | 暗部 ROI 噪声代理（P25 水平二阶差分） |
| `bright_noise` | side_effect | lower_is_better | code | 亮部 ROI 噪声代理（P25 水平二阶差分） |
| `shadow_crush` | side_effect | lower_is_better | ratio | 暗部 ROI 死黑像素比例 |
| `bright_local_contrast` | side_effect | higher_is_better | code | 亮部 ROI 细节保持（下降计亮部代价） |
| `highlight_clip` | side_effect | lower_is_better | ratio | 亮部 ROI 过曝像素比例（上升计亮部代价） |
| `guard_local_contrast` | side_effect | none | code | guard/光晕 ROI 局部对比偏离（无 guard 时无效 `missing_roi:guard`） |

`isp_eval_metric_delta` / CSV 输出的 `delta` 统一为 `b - a`，不输出百分比。

## 4. 项目启发式阈值与判定

### 4.1 阈值常量（定义于 `src/hdrwdr/hdrwdr_internal.h`）

| 判定 | 阈值（项目启发式） |
|---|---|
| 局部对比改善/退化 | 变化量 `>= max(0.5 code, 10% × 基线 a)` |
| 有效层次改善/退化 | 变化量 `>= max(2.0 code, 10% × 基线 a)` |
| 暗区噪声代价 | 增量 `>= max(0.3 code, 15% × 基线 a)` |
| 死黑/过曝代价 | 比例增量 `>= 0.005`（0.5 个百分点） |
| 亮部细节损失（WDR 代价） | 下降量 `>= max(0.5 code, 10% × 基线 a)` |
| guard ROI 偏离代价 | `\|b - a\| >= max(0.5 code, 10% × max(\|a\|,\|b\|))` |
| 噪声归因保护（不计改善） | 同 ROI `noise` 上升时：局部对比增量 `<= 0.5 × 噪声增量` 或层次跨度增量 `<= 1.0 × 噪声增量` 时，该 target 改善不计入 `improved`（启发式估计块均值受噪声扰动上界） |

阈值对称上/下取整处理，基线为 0 时只用绝对阈值；所有数值有限。`valid` 指标均来自实际像素统计，
无占位常数。

### 4.2 `target_outcome`

对每个 target 指标按上表分到 `improved` / `degraded` / 中性（差值在阈值内）：

- `degraded > 0` 且 `improved == 0` → `worse`；
- `degraded > 0` 且 `improved > 0`（亮暗两端或两项指标一升一降）→ `no_significant_change`
  （混合响应不算整体改善，HDR 亮暗两端一起检查即体现于此）；
- `improved > 0` 且 `degraded == 0` → `improved`；
- 其余 → `no_significant_change`。

HDR 的 4 个 target 同时覆盖亮/暗两端的局部对比和层次；WDR 的 target 只含暗部局部对比与层次
（纯均匀提亮、只减少死黑而不增加暗部层次/局部对比都不会触发 `improved`）。

### 4.3 `side_effect_status` 与 `side_effect_note`

成功评估后副作用总是**已测**（`clean` 或 `cost`，不会 `unmeasured`）：

- HDR 代价条件：`dark_noise`/`bright_noise` 上升超阈值，`shadow_crush` 上升超阈值，
  `highlight_clip` 上升超阈值，或存在 guard ROI 且其局部对比双向偏离超阈值
  （`guard_local_contrast`）。
- WDR 代价条件：`dark_noise`/`bright_noise` 上升、`shadow_crush` 上升、`highlight_clip` 上升、
  `bright_local_contrast` 下降（亮部细节损失），或存在 guard ROI 且其局部对比偏离（光晕代价）。
- 没有 guard ROI 时 `guard_local_contrast` 标记无效（`missing_roi:guard`），说明文本注明
  “无 guard ROI，光晕/细节代价未直接测量”，但仍由噪声/剪切/亮部细节等已测项支撑 `clean`/`cost`。
- `side_effect_note` 固定说明：检查了哪些项、是否发现代价（`no obvious cost` / `cost detected`）、
  `ghosting not assessed`、`sensor dynamic range not measured`；不会写“已排除鬼影”。

`finalize` 依据契约生成 `verdict`：目标改善 + clean → `improved`；目标改善 + cost →
`improved_with_cost`；目标无显著变化 + cost → `worse`（`side_effect_cost_without_target_improvement`）；
目标变差 → `worse`。

## 5. 测试（纯 C11、内存源、零 `isp_eval_io` 依赖）

测试目录 `tests/hdrwdr/`：

- `test_support.h`：按公开 `isp_eval_source_ops` 实现的内存 NV12/RGB24 源、手写 `isp_eval_manifest`、
  4x4 块常量合成帧与断言宏；帧缓冲区在结构体内，无文件与临时文件。
- `test_hdr.c` → 可执行 `isp_eval_test_hdrwdr_hdr`，CTest `hdrwdr.hdr`。
- `test_wdr.c` → 可执行 `isp_eval_test_hdrwdr_wdr`，CTest `hdrwdr.wdr`。

两套测试各自覆盖：

1. 真实目标改善（HDR：暗/亮两端都改善；WDR：暗部改善且亮部保持不变）→ `improved` + clean；
   有/无 guard ROI 两种情况（无 guard 时 guard 指标无效 `missing_roi:guard`）。
2. 单纯均匀提亮（+20，不触顶）→ 目标 delta 0 → `no_significant_change`，不得 `improved`。
3. 提亮导致高光截断（+60 钳到 235）：
   - HDR/WDR 均匀提亮截断 → `highlight_clip` 接近 1、亮部层次/对比退化 → 代价 + `worse`/不改善；
   - HDR 暗部改善但亮部全截断 → 混合响应 `no_significant_change` + 副作用 cost → `worse`，不判 `improved`。
4. 噪声增加（暗部或亮部 4x4 块内零均值 ±8 棋盘噪声）→ 目标块均值 delta 0、对应
   `dark_noise`/`bright_noise` 显著上升 → `no_significant_change` + cost → `worse`。
5. 保护区退化（guard 条带加入 ±50 块状光晕/过冲）：
   - 叠加在目标改善上 → `improved_with_cost` + cost；
   - 单独退化（目标不变）→ `worse` + `side_effect_cost_without_target_improvement`。
6. 正反切换：A/B 对调后目标指标变负，`improved` ↔ `worse` 翻转。
7. 相同输入（A 与自身一致）→ 全部 target delta 0 → `no_significant_change` + clean。
8. 缺必需 ROI：缺 `bright`/缺 `dark`/同名 ROI 为 guard/完全无 ROI → `UNVERIFIED` 且原因正确。
9. 缺曝光来源：`exposure_group` 为空 → `missing_exposure_source`；缺 arm 源
   → `missing_source:arm_a|arm_b`；`switch_confirmed = false` → `switch_not_confirmed`；
   A/B 尺寸不一致 → `ab_mismatch`。
10. 不支持输入：PPM/RGB24 → `unsupported_format:ppm`；多帧或 `warmup_frames != 0`
    → `unsupported_sequence: ...`；越界 ROI → `invalid_roi: ...`。
11. 可选参考（声明但未打开/无效）不阻塞改善结论，且说明不声称排除鬼影；API 误用返回
    `INVALID_ARG`。

构建与运行（项目根目录，工具链只在进程内设置 PATH，产物都在 `build/`）：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -Clean
```

本次实现验证结果（MinGW GCC 8.1.0，C11 无扩展，`-Wall -Wextra -Wpedantic` 零告警）：
`contract_core`、`hdrwdr.hdr`（155 项断言）、`hdrwdr.wdr`（133 项断言）全部通过。

## 6. 样本建议（合成自检与真机采集）

- **HDR 合成自检样本**：单帧 NV12（`limited`，建议 64x48 起），ROI：`dark` primary（如
  `0,0,32,32`）、`bright` primary（如 `32,0,32,32`）、可选 `halo` guard（如 `0,32,64,16`）。
  A 臂暗/亮块状低对比压缩层次；B 臂在 16..235 内同时扩大暗/亮块均值局部对比与层次跨度；预期
  `dark_local_contrast`、`dark_gradation`、`bright_local_contrast`、`bright_gradation` 上升，
  `dark_noise`/`bright_noise`/`shadow_crush`/`highlight_clip` 不升，无 guard 代价 → `improved`。另备反例：
  均匀 +20（预期 `no_significant_change`）、亮部钳白（预期 `worse`）、暗部 + 棋盘噪声（预期
  `worse`）、guard 加入块状光晕（预期 `improved_with_cost`）。
- **WDR 合成自检样本**：同布局 NV12 单帧；A 臂暗部低对比、亮部有细节；B 臂暗部局部对比与层次
  提升、亮部保持；预期 `dark_local_contrast`、`dark_gradation` 上升，`bright_local_contrast` 不降、
  `highlight_clip` 不升、无 guard 代价 → `improved`。反例：均匀提亮（`no_significant_change`）、
  亮部压平/截断（`improved_with_cost` 或 `worse`）、guard 光晕（`improved_with_cost`）。
- **真机样本建议**：同一曝光组、同一场景的 OFF（单曝光/关闭融合基线）与 ON（融合/WDR 候选）同帧
  配对，`provenance = real_device`；暗部 ROI 覆盖有层次的暗部纹理而非纯黑块，亮部 ROI 覆盖接近
  饱和但仍有细节的高光区域，另配 `halo` guard 覆盖亮暗高对比边缘附近以观察光晕；在清单中写清
  `exposure_group`、`arm_a_config`、`arm_b_config`、`source_frames`。不要把合成自检样本当作真机
  效果证据；如需评估动态鬼影，需另行提供运动序列与专门结论，本单帧模块不据此宣称排除。
- 仓库不提交任何大样本/媒体文件（生成物在 `build/` 内忽略）。

## 7. 已知限制与集成状态

- 仅支持单帧 NV12；多帧/烧录预热帧与 PPM 输入按契约返回 `UNVERIFIED`。
- 仅统计 Y 亮度，不评估色度/偏色类 HDR/WDR 伪影；4x4 块均值对小于块尺度的细节不敏感，阈值需
  按真实输出分辨率/ISP 特性复核。
- `ref.dark`/`ref.bright`/`ref.motion` 作为可选辅助未参与数值指标；本模块不据此声称传感器动态
  范围或排除动态鬼影。
- 阈值是项目启发式，未经真实数据集标定；后续真机验收若调整阈值，需同步更新本文件。
- W1 CLI、W2 io 与 W8 报告已按契约联调完成：CLI 打开 A/B 与可选参考源、调用
  `isp_eval_eval_hdr/wdr`，报告与 `metrics.csv` 输出指标 ID/单位（`code`/`ratio`）；合成样本与
  W10 独立 QA/全量回归已覆盖跨模块与端到端链路（当前 v0.6.0 全量干净构建零告警、CTest 273/273 通过）。
  模块单测仍使用内存源，不依赖 `isp_eval_io`。
