# 结果解读指南：图像 `run` 与日志 `trace`（v0.5.0）

本文说明 `isp_eval run`（图像）与 `isp_eval trace`（日志）的报告怎么读、相同/有代价/未验证/变差怎么处理、方向与增量的含义、退出码与“失败无报告”和“未验证有报告”的区别、CSV 与 PPM 局部图怎么用，以及图像 `verdict` 与日志三轴结论不要混用。如何准备输入与复用 manifest 见 [`image-input.md`](image-input.md)（图像）与 [`trace-input.md`](trace-input.md)（日志）；字段契约见 [`contract.md`](contract.md) 与 [`report.md`](report.md) / [`trace_io.md`](trace_io.md)。

> **边界**：两条路径都只做本地文件级评估。图像 `run` 比较外部 ISP/处理链已导出的同源 OFF/ON 输出（NV12/PPM）与独立目标参考，**不读 RAW、不把 RAW 直接跑进厂商 ISP、不驱动设备、不认证 RAW 内部/寄存器/标定或真机画质**；日志 `trace` 只做本地日志/逐帧 CSV 证据评估，不验证设备身份、来源、传感器或真实硬件执行。`provenance` 是声明而非验证；`synthetic_selfcheck` 报告明确不代表真机或硬件验收。

> **路径说明**：本文命令均按源码树布局给出，`.\build\dev\...` 是执行 `scripts\build.ps1` 后的构建产物路径；仓库不随附预编译 Windows 便携包或厂商 SDK，也不假设存在 GitHub Release 资产。若你自行打包成便携目录，请按包内实际布局替换路径。

## 1. 先看退出码：报告有没有写出

两条子命令共用退出码；**退出码 0 只表示报告已写出，不表示结论是 improved/通过**。

| 退出码 | 含义 | 是否写报告 |
|---|---|---|
| `0` | 输入可解析、评估完成并写出 `summary.txt` 与 `metrics.csv`（图像还写 `crops/`，除 `crop_error` 外）；图像结论可以是 `improved`/`no_significant_change`/`improved_with_cost`/`worse`/`unverified` | 是 |
| `2` | 命令行用法错误（未知命令/参数、缺 `--manifest`/`--out`、重复选项、非法 `--crop-frame` 等） | 否 |
| `3` | 清单/文件源/参考打开/报告写入/缺少可选模块库等输入侧硬错误 | 否 |
| `4` | 求值器硬错误（API 误用或内部错误） | 否 |

- 图像 `run`：清单语法错误、媒体缺失/截断/PPM 头非法、必需参考文件打不开、`--out` 父目录不存在、`--crop-frame >= frame_count`、模块库缺失 → 退出 3、**不写报告**。实际磁盘上的 A/B 规格不一致（`ab_mismatch`）、ROI 越界、缺必需 ROI/参考、`switch_confirmed=no` 等 → 退出 0 并写报告，结论为 `unverified`（原因写在摘要里）。
- 日志 `trace`：清单字段/枚举/行号错误、CSV 结构/表头/行格式/非法数值、IO 错误、模块库缺失 → 退出 3、不写报告；求值器硬错误 → 退出 4、不写报告；**可解析的语义问题**（如日志字段矛盾、缺时间戳、缺执行字段）→ 退出 0 写报告，`log_format` 为 `invalid` 或 `unverified`，`controlled_ab`/`hardware_evidence` 相应降级。
- “未验证（`unverified`）”是**有效报告里的结论/原因**，不是命令行失败；“失败无报告”是退出 3/4 且输出目录里没有成功报告。不要把两者都处理成“重跑就行”：有报告时先看原因是否可通过补参考/补 ROI/改来源/确认开关修复，无报告时按 stderr 的行号/文件/大小信息修输入。

## 2. 图像 `run`：文件与摘要结构

每次成功运行写出：

- `summary.txt`：固定 18 行键值（`case_id`、`module`、`scene`、`provenance`、`data_note`、`source_id`、`source_frames`、`exposure_group`、`arm_a_config`、`arm_b_config`、`switch_confirmed`、`evaluator_version`、`contract_version`、`verdict`、`verdict_reason`、`side_effect`、`side_effect_note`、`crop_frame_offset`），随后是 `metrics:` 指标行和 `crops:` 局部图/错误行。
- `metrics.csv`：固定 11 列表头 + 每指标一行。
- `crops/<roi>_{off,on,ab,diff}.ppm`：每个 ROI 最多四个 P6 PPM（见 §4）；无法生成时摘要写 `crop_error:`，`summary.txt`/`metrics.csv` 仍写出并退出 0。

`data_note` 按 `provenance` 冻结：
- `real_device` → `real device ISP output comparison`（仅声明来源，工具不验证）；
- `synthetic_selfcheck` → `synthetic self-check only; does not validate a real ISP or real-device image quality`。

### 2.1 实测摘录（均来自合成自检；摘录略去部分固定行与 `evaluator_version` 构建提交后缀）

**正例** `synthetic_color_transform`（`run` 退出 0）：

```text
case_id: synthetic_color_transform
module: color_transform
scene: color_bars_wrong_matrix_swapped_to_target
provenance: synthetic_selfcheck
data_note: synthetic self-check only; does not validate a real ISP or real-device image quality
...
verdict: improved
verdict_reason: target_improved
side_effect: clean
side_effect_note: range_guard_measured: gray_error=0.000; luma_error=0.000; dark_error=0.000; bright_error=0.000; black_clip=0.00%; white_clip=0.00%; neutral_cast=0.000; uv_margin=49.667; all within thresholds
crop_frame_offset: 0
metrics:
metric: target_rgb_error | Primary color_bars RGB MAE vs RGB8 target | role=target | direction=lower_is_better | unit=code8 | a=51.2083 | b=0 | delta=-51.2083 | valid=true | reason=-
metric: guard_gray_error | Guard range_guard RGB MAE vs target | role=side_effect | direction=lower_is_better | unit=code8 | a=0 | b=0 | delta=0 | valid=true | reason=-
```

**有代价例** `synthetic_color_transform_sidefx`（退出 0）：目标指标与正例相同（`target_rgb_error` 51.2083→0），但 guard 变差，摘要与关键行：

```text
verdict: improved_with_cost
verdict_reason: target_improved_with_side_effect_cost
side_effect: cost
side_effect_note: side_effect_cost: guard_gray_error_increase=37.222; guard_luma_error_increase=24.598; guard_dark_endpoint_error_increase=47.000; guard_bright_endpoint_error_increase=39.333; guard_neutral_cast_increase=86.000;
metric: guard_gray_error | Guard range_guard RGB MAE vs target | role=side_effect | direction=lower_is_better | unit=code8 | a=0 | b=37.2222 | delta=37.2222 | valid=true | reason=-
metric: guard_neutral_cast | Guard range_guard neutral-pixel output chroma cast (mean RGB spread) | role=side_effect | direction=lower_is_better | unit=code8 | a=0 | b=86 | delta=86 | valid=true | reason=-
```

**无变化例** `synthetic_color_transform_nochange`（退出 0）：A/B 逐像素相同，但两者都偏离目标；`no_significant_change` 只说明“没有显著变化”，不说明达标：

```text
verdict: no_significant_change
verdict_reason: target_no_significant_change
side_effect: clean
metric: target_rgb_error | ... | role=target | direction=lower_is_better | unit=code8 | a=51.2083 | b=51.2083 | delta=0 | valid=true | reason=-
```

**证据不足例（缺 guard）**：把正例复制后删去 `[roi.range_guard]`，仍退出 0 并写出报告：

```text
verdict: unverified
verdict_reason: missing_roi:range_guard
side_effect: unmeasured
side_effect_note: not_measured: missing_roi:range_guard
metric: target_rgb_error | ... | a=n/a | b=n/a | delta=n/a | valid=false | reason=missing_roi:range_guard
crops:
crop: color_bars off=crops/color_bars_off.ppm on=crops/color_bars_on.ppm ab=crops/color_bars_ab.ppm diff=crops/color_bars_diff.ppm
```

**证据不足例（饱和守卫）** 内置 `synthetic_alsc_overcorr_saturated`（退出 0）：

```text
verdict: unverified
verdict_reason: saturated_roi:corner_tl:arm_b
side_effect: unmeasured
side_effect_note: not measured: saturated_roi:corner_tl:arm_b
metric: alsc_worst_corner_dev_pct | ... | a=n/a | b=n/a | delta=n/a | valid=false | reason=saturated_roi:corner_tl:arm_b
```

**变差例** `synthetic_obc_crushed`（退出 0，目标黑位偏置从 24→2 改善，但 guard 截黑 100% 且细节归零）：

```text
verdict: worse
verdict_reason: target_outcome_worse
side_effect: cost
side_effect_note: shadow_clip(0.0%->100.0%, +100.0 pp); shadow_detail_loss(100.0% A=0.88 B=0.00)
metric: obc_black_bias_code | ... | role=target | direction=lower_is_better | unit=Y code | a=24 | b=2 | delta=-22 | valid=true | reason=-
metric: obc_shadow_clip_pct | ... | role=side_effect | direction=lower_is_better | unit=% pixels | a=0 | b=100 | delta=100 | valid=true | reason=-
metric: obc_shadow_detail_gradient | ... | role=side_effect | direction=higher_is_better | unit=Y code | a=0.877527 | b=0 | delta=-0.877527 | valid=true | reason=-
```

### 2.2 五类 `verdict` 与相同 / 有代价 / 未验证 / 变差怎么处理

`finalize` 的冻结规则（目标结论 × 副作用状态 → 最终 `verdict`）：

| 目标变化（`target_outcome`） | `side_effect` | `verdict` | 处理建议 |
|---|---|---|---|
| `improved` | `clean` | `improved` | 目标按方向改善且已测副作用无代价；仍需确认同源、参考独立、阈值适用范围，不能越过 `data_note`/边界宣称真机收益 |
| `improved` | `cost` | `improved_with_cost` | 目标改善但有可测代价；看 `side_effect_note` 与 guard 指标决定是否接受这种取舍，不能只引用 `verdict` 忽略代价 |
| `improved` | `unmeasured` | `unverified`（`side_effect_not_measured`） | 目标改善但副作用没测到，**不能当全面改善**；补齐 guard/证据或缩小结论 |
| `no_significant_change` | `clean` / `unmeasured` | `no_significant_change` | A/B 没有显著目标变化；不是“达标”，也不等于参考匹配（例如无变化例仍偏离目标 51.2083） |
| `no_significant_change` | `cost` | `worse`（`side_effect_cost_without_target_improvement`） | 目标无改善却有代价，按变差处理 |
| `worse` | 任意 | `worse` | 目标变差或触发严重反伪改善守卫；查目标指标与守卫原因 |
| 目标指标无效 / 无目标指标 / 场景未触发等 | 任意 | `unverified`（保留显式原因） | 不能判通过或失败，按原因补齐证据或如实标注未验证 |

“证据不足/未验证”的常见原因族：

- 对比前提不成立：`switch_not_confirmed`、`ab_mismatch:...`、`invalid_roi:...`、`missing_primary_roi`、`sequence_out_of_range:...`、`unsupported_format:...`、`unsupported_sequence:...`/`unsupported_frame_count:...`。
- 必需 ROI/参考或证据缺失：`missing_roi:<name>`、`roi_role_invalid:<name>:...`、`missing_reference:<kind>`、`invalid_reference:<kind>:<reason>`、`degenerate_reference:...`、`reference_equals_input:...`、`scene_not_triggered:...`（如 `dehaze` 的 A 主区与目标逐像素相同或四项误差均 `<=0.25 code8` 时返回 `scene_not_triggered:arm_a_matches_target_reference`）、`no_valid_edges`、`no_motion_evidence`、`no_texture_evidence`、`no_chroma_guard_evidence`、`no_defect_trigger`、`no_impulse_trigger`、`no_measurable_drift`、`insufficient_*` 等。
- 反误判/饱和守卫：`saturated_roi:<name>:<arm>`、`near_black_roi:...`、`black_roi_not_dark:...`、`anti_misjudgment:...`（如压暗、冻结、对比膨胀、UV 互换、状态权衡）、`no_defect_trigger` 等；这类是特意拒绝“看起来变好但不可信”的结果，不要通过改阈值或改样本硬凑改善。
- 副作用未测：`side_effect_not_measured` / `missing_roi:guard` / guard 无有效纹理、色度、彩边等证据。目标改善时若副作用未测，最终必为 `unverified`。

补充读取规则：

- 先看 `verdict`/`verdict_reason` 与 `side_effect`/`side_effect_note`，再看目标指标与 guard 指标的具体数值和原因；摘要中的指标行与 CSV 行一一对应。
- `invalid` 指标的摘要是 `a=n/a | b=n/a | delta=n/a | valid=false | reason=<原因>`；CSV 对应数值列为空、`valid=false`、`invalid_reason` 填原因。不要把 `n/a` 当 0。
- 某模块在整体 `unverified` 时仍可能写出局部图（只要 A/B 源和 ROI/帧可用），例如缺 guard、饱和守卫、开关未确认；不要把“有局部图”误解为“结果已验证”。

### 2.3 方向、增量（`delta`）与指标读法

- `a_value` 永远来自 A 臂（OFF/基线），`b_value` 来自 B 臂（ON/候选），`delta = b_value - a_value`（CSV 与摘要一致；负数就是 B 比 A 小）。
- `direction` 给出“哪个方向算改善”：`lower_is_better`（如误差/噪声/色差/裁切比例）通常希望 `delta < 0`；`higher_is_better`（如细节梯度/对比/锁定/饱和度保留）通常希望 `delta > 0`；`none` 是信息向，不直接决定好坏。
- `role=target` 是目标指标，`role=side_effect` 是副作用/保护/诊断指标；`worse`/`improved` 的判定不只看某个 delta 的符号，还结合模块显著性门槛、guard 代价、反误判守卫与 `finalize` 表。
- 数值格式为 `%.6g`（CSV 与摘要同规则）；`delta` 的单位随指标 `unit`（例如 `% pixels` 的变化可理解为百分点，但 CSV 不另设百分比列，也**不做关侧为 0 时的百分比换算**）。
- `label` 供人读，不稳定时可看 `metric_id`、`role`、`direction`、`unit`；各模块的固定指标清单与阈值见 [`image-input.md`](image-input.md) §4 列出的模块专页，不要跨模块直接比较不同定义的数值。

## 3. `metrics.csv` 与摘要指标行

表头固定为：

```csv
module,metric_id,label,role,direction,unit,a_value,b_value,delta,valid,invalid_reason
```

- UTF-8、无 BOM、`\n` 换行、小数点为 `.`；字段含逗号/双引号/CR/LF 时按 RFC4180 加引号并把内部 `"` 写成 `""`。
- 每指标一行，顺序与摘要 `metric:` 行一致；`module` 为模块 token（与摘要 `module:`、清单 `module` 一致）。
- 有效指标：数值填充、`valid=true`、`invalid_reason` 为空。无效指标：三个数值列为空、`valid=false`、`invalid_reason` 填原因（例如实测缺 guard 行）：

```csv
color_transform,target_rgb_error,Primary color_bars RGB MAE vs RGB8 target,target,lower_is_better,code8,,,,false,missing_roi:range_guard
```

- 摘要行格式：`metric: <id> | <label> | role=<target|side_effect> | direction=<...> | unit=<...> | a=<%.6g 或 n/a> | b=<...> | delta=<...> | valid=<true|false> | reason=<invalid_reason 或 ->`。
- 不要把 CSV 当成只含目标指标：同一模块同时报告 target、side_effect 和诊断指标；排序与数量以模块文档为准（例如 `color_transform` 13 项、`obc` 7 项、`gamma` 11 项）。没有单独的汇总分数/通过阈值列。

## 4. 局部图（`crops/` PPM）怎么用

报告对清单中的每个 ROI（包括 primary 与 guard）用 `isp_eval_frame_to_rgb8` 的同一显示换算转成 RGB8，写出四类 PPM P6：

| 文件 | 内容与几何 |
|---|---|
| `crops/<roi>_off.ppm` | A 臂（OFF）该 ROI，宽 `roi.width`、高 `roi.height` |
| `crops/<roi>_on.ppm` | B 臂（ON）同一 ROI、同一显示换算 |
| `crops/<roi>_ab.ppm` | 左右并排：宽 `2*width + 4`、高 `height`；左 OFF、右 ON，中间 4 像素宽灰条 `(128,128,128)` |
| `crops/<roi>_diff.ppm` | 同 ROI 尺寸，每通道 `abs(A - B)`（0..255，不放大、不缩放、不带符号） |

- PPM 头固定 `P6\n<宽> <高>\n255\n` 后紧接二进制 RGB，无注释/无 CRLF。实测正例 `color_transform`（96×64）输出：
  - `color_bars` 48×48：`off`/`on`/`diff` 各 6925 字节，`ab` 100×48 为 14414 字节；
  - `range_guard` 24×48：`off`/`on`/`diff` 各 3469 字节，`ab` 52×48 为 7501 字节。
- 局部图选帧：取绝对帧 `start_frame + crop_frame_offset`（默认 0，A/B 同帧）；`crop_frame_offset < frame_count`，**绝不取预热帧**。时序模块的指标聚合全部计分帧，但局部图只展示你选的那一帧，不能拿单帧局部图代替全部计分帧指标。
- 显示换算遵循各源在清单中声明的 `range`/`matrix`（NV12 limited/full、bt601/bt709，色度最近邻），PPM 原样按 full-range sRGB。如果清单声明的量程/矩阵与实际导出不符，局部图颜色与指标都会偏，先修正清单元数据。局部图只展示 A/B，不叠加目标参考图，也不能单独证明目标参考符合度；判断目标改善请看目标 `metric` 行。
- 如何看：`off`/`on`/`ab` 看同区域 A/B 的可见差异和位置，`diff` 看哪里发生了变化（越亮表示该像素通道差异越大，黑色表示相同）。**diff 只表示 A/B 差异，不表示改善方向，也不表示与目标参考的误差**；例如 `on` 可能整体变亮但离目标更远（目标指标会变差），`diff` 亮度大甚至可能来自严重副作用。应结合 `ab` 并排对照、ROI 语义、目标指标和 guard/副作用指标一起判断。
- 用本地任意支持二进制 PPM（P6）的查看器打开即可；本工具不预设特定看图工具或网站，也不访问网络。若本地没有 PPM 查看器，头部之后就是逐行 RGB8 三字节像素，可按标准 PPM P6 读取；`crops/` 只包含固定头部和像素，无额外依赖。
- `crop_error` 与局部图失败（实测两种形态）：
  - 混合成功/失败：某 ROI 越界时，其余 ROI 仍有 `crop:` 行，越界 ROI 记为
    `crop_error: range_guard: invalid_roi: roi 'range_guard' out of bounds (96x64 frame)`；
  - 整体失败：A/B 不一致时（例如
    `crop_error: ab_mismatch: matrix bt709 != bt601`）或源不可读/帧越界/`crops/` 不可建时，写全局 `crop_error: <reason>`。
  这些情况仍写出 `summary.txt`/`metrics.csv` 并退出 0；缺局部图不等于指标一定无效，但需要根据 `crop_error` 修复帧/ROI/A/B 一致性后再做视觉复核。

## 5. 日志 `trace`：三轴结论加独立 `side_effect`

日志报告没有图像 `run` 的单一 `verdict` 字段。`summary.txt` 把三轴结论与副作用分列，另有参考与缺失字段诊断；`metrics.csv` 与图像使用相同的 11 列表头，但**没有 `crops/`**：

- `log_format`：`valid` / `unverified` / `invalid`，判断清单、22 核心列 CSV、语义一致性（时间戳、事件引用、配置一致性、参考状态、重复/回退行等）是否通过；`log_format != valid` 时 runner 提前门控：`controlled_ab` 与 `hardware_evidence` 强制为 `unverified`，两者原因均为 `log_format_not_valid:<log_format_reason>`（优先于 `synthetic_selfcheck_hardware_evidence_unverified`、`capability_only_unverified` 及模块/审计原因），指标全部无效。
- `controlled_ab`：`improved` / `no_significant_change` / `worse` / `unverified`，判断受控 A/B 效果；只有日志格式有效、事件相对时间对齐、必需独立参考齐全、关键观测列齐全、副作用已测且执行证据审计通过时才允许给出前三类结论；`I07`/`S01` 恒 `unverified`，`S04` 恒 `unverified`。`I07` 的三个必需结构化 flag 观测列按首选精确名称（`ir_capability_flag`、`ir_illumination_readback_flag`、`normal_mode_contamination_flag`）匹配，并兼容同义列名别名；首选名与兼容别名以实际实现及 [`trace_rgbir.md`](trace_rgbir.md) §1.2 为准。
- `hardware_evidence`：`confirmed` / `not_confirmed` / `contradicted` / `unverified`，只表示日志字段/事件/参考/执行证据的**本地一致性分类**，不证明真实设备身份、传感器、寄存器/标定或数据来源；`synthetic_selfcheck` 一律强制 `unverified`；即使 `device_record` 也只是声明门槛。
- `side_effect`：`clean` / `cost` / `unmeasured`，与 `controlled_ab` 分列；`controlled_ab != unverified` 必须以 `side_effect != unmeasured` 为前提，否则会被降级为 `unverified`（`side_effect_not_measured`）。

实测 `docs/trace_example.ini`（合成日志示例，非真机记录；`trace` 退出 0）摘要与指标 CSV：

```text
module: ae_control
trace_id: example_ae_control
provenance: synthetic_selfcheck
log_format: valid
log_format_reason: all_format_checks_passed
controlled_ab: improved
controlled_ab_reason: target_improved:ae_settle_time_ms=120.000->40.000;ae_luma_error=11.833->6.667
hardware_evidence: unverified
hardware_evidence_reason: synthetic_selfcheck_hardware_evidence_unverified
side_effect: clean
side_effect_note: guard_clean:ae_oscillation_count=0->0:delta=0
references:
reference: target_luma | kind=target_luma | present=yes | valid=yes | independent=yes | source=synthetic_reference/ae_control/target_luma | value=128 | unit=code8 | time_ms=1000 | missing_reason=-
```

```csv
module,metric_id,label,role,direction,unit,a_value,b_value,delta,valid,invalid_reason
ae_control,ae_settle_time_ms,AE perturbation settle time,target,lower_is_better,ms,120,40,-80,true,
ae_control,ae_luma_error,AE independent observed luma error vs target,target,lower_is_better,code8,11.8333,6.66667,-5.16667,true,
ae_control,ae_oscillation_count,AE post-perturbation oscillation count,side_effect,lower_is_better,count,0,0,0,true,
```

读日志报告的顺序：

1. 先看 `log_format`：`invalid` 表示语义违规（如重复 `(arm, frame_index)`、同一臂时间回退、未知事件引用、配置冲突、参考声明矛盾等）；`unverified` 表示无法确认格式（如缺时间戳/顺序不确定）；两者都会使 `controlled_ab`/`hardware_evidence` 不可确认，先修日志/CSV 而不是解读 `controlled_ab`。
2. 再看 `controlled_ab` 与 `controlled_ab_reason`、`references`、`missing_fields`、`frame_reference_missing`：确认事件相对时间对齐（不用帧号配对，`stable` 不作证明）、独立参考 present/valid/independent 均 yes、关键观测列有效。
3. 单独看 `side_effect` 与 `hardware_evidence`：不要把 `controlled_ab=improved` 解读成硬件已验证，也不要把 `hardware_evidence=unverified` 当作运行失败；它们是不同问题。
4. 指标仍读 `metrics.csv` 的 `metric_id`/`role`/`direction`/`unit`/A/B/delta/valid；例如日志示例中 `ae_luma_error 11.8333→6.66667`（`lower_is_better`，delta 为负）是改善方向，`ae_oscillation_count` 是独立副作用指标。

图像 `run` 与日志 `trace` 字段不要混用：

| 关注点 | 图像 `run` | 日志 `trace` |
|---|---|---|
| 总结论字段 | `verdict`（五类）+ `side_effect` | 三轴 `log_format`/`controlled_ab`/`hardware_evidence` + `side_effect` |
| 数值表 | `summary.txt` 指标行 + `metrics.csv` | `summary.txt` 指标行 + `metrics.csv`（同 11 列表头） |
| 视觉对照 | `crops/` 四类 PPM | 无局部图 |
| 硬件/来源证明 | `provenance` + `data_note` 声明，不验证 | `provenance` + `hardware_evidence` 日志证据分类，不验证真实来源 |
| 未验证与失败 | 退出 0 写报告：`verdict=unverified`；退出 3/4：无报告 | 退出 0 写报告：`log_format`/`controlled_ab`/`hardware_evidence` 可为 `invalid`/`unverified`；退出 3/4：无报告 |

## 6. 常见错误定位（按现象查）

| stderr / 报告现象（本次实测或契约格式） | 退出码 / 报告 | 定位与处理 |
|---|---|---|
| `manifest '<清单路径>': cannot open manifest ...` | 3 / 无报告 | 清单路径错/不存在；相对路径相对当前 cwd 解析清单本身，媒体相对路径则相对清单目录 |
| `manifest '<清单路径>': line 11: [case] invalid module 'color_tranform'` | 3 / 无报告 | 行号 + 段/键定位；修拼写/枚举/重复/缺失/非法整数；无行内注释 |
| `open arm_b '<路径>': nv12 file size mismatch: expected 9216 bytes, got 9215 bytes` | 3 / 无报告 | 媒体文件大小不精确；核对帧数、stride、是否截断/多余头/多余帧；PPM 则查 P6/255/单帧/精确大小 |
| `open reference 'ref.<kind>': ...` | 3 / 无报告 | 必需参考文件缺失/打不开/头或尺寸不符/截断；修正参考或清单 |
| `write report '<out>': cannot create output_dir (parent must exist)` | 3 / 无报告 | 先创建 `--out` 的父目录；报告只创建最后一级目录 |
| `write report '<out>': crop_frame_offset must be less than manifest frame_count` | 3 / 无报告 | `--crop-frame` 必须 `< frame_count`；它是在计分帧内的 0-based 偏移 |
| 缺 `--manifest`/`--out`、未知选项、重复选项、非法 `--crop-frame` | 2 / 无报告 | 按 `isp_eval --help` 修命令行 |
| `module '<token>' is not available in this build (missing <lib> library); no report was written` | 3 / 无报告 | 构建缺少可选模块库；完整构建（当前全 25 模块可用） |
| 报告内 `verdict: unverified` + `verdict_reason: switch_not_confirmed` / `ab_mismatch:...` / `invalid_roi:...` / `missing_roi:...` | 0 / 有报告 | 先按原因修清单/素材：确认开关、统一 A/B 规格、补必需 ROI 且角色正确、坐标在帧内 |
| 报告内 `missing_reference` / `invalid_reference` / `degenerate_reference` / `reference_equals_input` / `scene_not_triggered` | 0 / 有报告 | 必需独立目标参考缺失/无效/退化/与 A 计分帧逐像素相同/场景未触发（`dehaze` 对逐像素相同或极接近目标会报 `scene_not_triggered:arm_a_matches_target_reference`）；补独立且与 A 有可测差异的目标参考 |
| 报告内 `saturated_roi:...` / `near_black_roi:...` / `black_roi_not_dark:...` / `anti_misjudgment:...` / `no_*_trigger` | 0 / 有报告 | 场景/ROI 触发守卫或缺少可测现象，不能强判改善；换合适场景/ROI 或如实保留未验证 |
| 报告内 `side_effect_not_measured` / `missing_roi:guard` / `no_texture_evidence` / `no_chroma_guard_evidence` 等 | 0 / 有报告 | 目标可能改善但副作用未测；补合格 guard 或缩小结论；不得当 `clean improved` |
| 摘要 `crop_error: ...`（全局或 `<roi>: ...`） | 0 / 有报告 | 指标/CSV 仍有效，但局部图未生成；查帧越界、ROI 越界、A/B 不一致或 `crops/` 写入问题（实测如 `ab_mismatch: matrix bt709 != bt601`、`range_guard: invalid_roi: ... out of bounds`） |
| `trace` 报错 `manifest ... line N: ...` 或 `trace '<清单>': line N: ...`，含 CSV 表头/列数/类型/非法数值 | 3 / 无报告 | 修 trace 清单/CSV 结构或值；解析阶段错误不创建输出目录 |
| `trace` 报告 `log_format: invalid` / `unverified`，附 reason 行号 | 0 / 有报告 | 修日志语义：时间戳/顺序、事件引用、配置一致性、参考声明、缺字段等；修正后重跑 |
| `trace` 报告 `hardware_evidence: unverified`（原因是 `synthetic_selfcheck_hardware_evidence_unverified` 或缺执行字段） | 0 / 有报告 | 合成来源按设计恒为 unverified；`device_record` 也需完整执行字段且仍只是日志声明证据，不是真实设备认证 |

排错顺序建议：**退出码 → 是否有报告 → 报告里 `verdict`/日志三轴 → 原因与 `side_effect` → `metrics.csv` → `crops/` 或 trace 参考行列**。不要先打开局部图猜结论，也不要忽略 `verdict_reason`/`side_effect_note`/`log_format_reason`。

## 7. 实测复验摘要（干净临时目录）

- 干净构建与 CTest：零告警，**242/242 通过、0 skipped**。
- 在已忽略临时目录生成 77 个合成图像案例并逐例运行：77/77 退出 0、无 `crop_error`；结论计数与文档冻结预期一致（`improved` 25、`no_significant_change` 25、`improved_with_cost` 24、`worse` 2、`unverified` 1）。其中正例 `synthetic_color_transform`、有代价例 `synthetic_color_transform_sidefx`、无变化例 `synthetic_color_transform_nochange`、饱和守卫 `synthetic_alsc_overcorr_saturated`、变差例 `synthetic_obc_crushed` 的摘录均来自上述实跑输出（仅省略构建提交号）。
- 负向路径实测：缺 guard / `switch_confirmed=no` / `ref.full_color valid=no` 均退出 0、写出 `unverified` 报告并保留剩余 ROI 局部图；ROI 越界时退出 0、写出混合 `crop` 与 `crop_error`；A/B `matrix` 不一致时退出 0、`unverified` 且全局 `crop_error`；截断媒体、缺清单、父目录不存在、`--crop-frame` 越界均退出 3 且不创建报告；缺 `--out`/未知选项退出 2。
- `trace` 示例 `docs/trace_example.ini` 实跑退出 0：`log_format=valid`、`controlled_ab=improved`、`side_effect=clean`、`hardware_evidence=unverified`（`synthetic_selfcheck_hardware_evidence_unverified`），3 项指标有效。
- 以上都是仓库合成自检与本地链路复验，不代表真实 ISP、RAW 内部处理、真机画质或设备闭环验收；真实数据结论必须结合 `provenance` 声明、独立参考与场景证据一起解读。
