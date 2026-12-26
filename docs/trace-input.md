# trace 输入与真实设备日志接入指南（trace schema 1）

本文是 `isp_eval trace` 的**中文用户接入指南**：从仓库里的可运行示例出发，说明如何把真实设备日志整理成 `trace_schema = 1` 清单与 22 核心列 + 扩展观测列逐帧 CSV，并解释事件对齐、独立参考、三类结论、15 族字段与实用排错顺序。

相关文档分工（避免重复完整定义）：

- 项目总览与构建/命令：[../README.md](../README.md)
- 交付结果与复验汇总：[results.md](results.md)
- 完整公共契约（trace 见 §13）：[contract.md](contract.md)
- 固定清单/CSV/报告实现说明：[trace_io.md](trace_io.md)
- 仓库短示例（A02/A06/A09/S05/I07）：[trace_example.md](trace_example.md)、[trace_example.ini](trace_example.ini)、[trace_example_frames.csv](trace_example_frames.csv)
- 45 例合成日志生成器：[synth_trace.md](synth_trace.md)
- 独立 QA 记录：[qa_trace.md](qa_trace.md)
- v0.6 离线 HTML 报告与 QA：[html_report.md](html_report.md)、[qa_html.md](qa_html.md)
- 40 族覆盖与能力边界：[next.md](next.md)

> 边界声明：本工具只做**本地日志/CSV 格式、证据一致性和受控参考评估**。它不实现 ISP、不读 RAW、不驱动或控制设备、不依赖 SDK 或真实硬件，也不包含真实设备数据集、设备支持型号列表或外部下载地址。仓库内置示例全部是 `synthetic_selfcheck` 合成自检；合成/占位记录不得当作真机记录，任何结果都不构成硬件验收或真机画质结论。

> **路径说明**：本文命令均按源码树布局给出，`.\build\dev\...` 是执行 `scripts\build.ps1` 后的构建产物路径；仓库不随附预编译 Windows 便携包或厂商 SDK，也不假设存在 GitHub Release 资产。若你自行打包成便携目录，请按包内实际可执行文件与 `docs\` 的相对布局替换路径。

## 0. 文档范围与实测基线

本文与现有文档（[contract.md](contract.md) §13、[trace_io.md](trace_io.md)、[trace_example.md](trace_example.md)、[synth_trace.md](synth_trace.md)、[qa_trace.md](qa_trace.md)、[next.md](next.md) 及 15 份 `trace_<token>.md`）、公共头 `include/isp_eval/trace.h`、模块表与解析/审核实现（`src/core/trace.c`、`src/trace_io/**`）、生成器 `tools/synth_trace` 对齐，避免重复完整定义，重点补充下面这些使用路径信息：

1. 从真实设备日志落到 22 核心列与 `[values]` 原始观测列的具体填法，以及哪些列是**原始逐帧测量**、哪些是 `metrics.csv` 的**输出指标**；
2. 一份可直接复制的 A02 `ae_control` 示例，覆盖事件锚点、独立参考、缺失字段和证据来源；
3. 15 族输入/参考/输出/不能证明什么的速查表；
4. 实际排错顺序，尤其是事件超容差、缺观测、派生指标误作输入、配置未生效与合成来源边界；
5. 区分“语法有效”“受控 A/B 效果”“硬件证据”与“副作用代价”，避免把 `log_format=valid`、`stable=yes`、设备名或 `device_record` 字样当成真机证明。

以下基线均来自干净构建与本地合成自检（命令见后续章节，全部写入项目内被忽略的 `build/` 目录），仅用于说明本地格式、解析与规则链路，不替代真实设备日志或硬件验证：

- 干净构建配置/编译/链接成功，CTest **273/273 通过、0 failed、0 skipped**，15 个 trace 族测试全部实际执行。
- `docs/trace_example.ini` 真实 CLI 退出 `0`：`log_format=valid`、`controlled_ab=improved`、`side_effect=clean`、`hardware_evidence=unverified`（合成来源），3 项指标有效。
- `report` 可从 `trace` 报告目录生成单文件离线 HTML（不读取逐帧 CSV/清单、不重算指标；trace 无局部图，三轴/代价/缺失证据分列展示；分享前自行审查 HTML 内嵌文本），详见 [`results.md`](results.md) §6 与 [`html_report.md`](html_report.md)。
- `isp_eval_synth_trace --out build\verify-trace-input\generated_trace45` 退出 `0`，生成 **45 个用例目录、90 个文件**；`isp_eval_test_synth_trace --verify ...` 输出 `26157 checks passed`。
- 本文 A02 设备日志接入模板实际运行退出 `0`：`log_format=valid`、`controlled_ab=improved`、`side_effect=clean`；模板元数据是占位值，见 §2.4 的重要说明。
- 在临时副本上复验异常：事件显式引用超出容差、观测列空值、B 臂 `effective=no`、把派生指标当输入列、坏 CSV 表头与输出父目录不存在，结果见 §5.3。

## 1. 五分钟跑通：示例与生成器

### 1.1 构建（只在项目内写 `build/`）

要求 CMake ≥ 3.16、CTest、C11 编译器（Ninja/MinGW Makefiles）；脚本不安装依赖、不改全局配置。仓库根目录执行：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -Clean
```

产物在 `build\dev`（已忽略）：CLI 为 `build\dev\src\cli\isp_eval.exe`，trace 生成器为 `build\dev\tools\synth_trace\isp_eval_synth_trace.exe`，自检可执行文件为 `build\dev\tests\synth_trace\isp_eval_test_synth_trace.exe`。

### 1.2 运行仓库固定 trace 示例

```powershell
.\build\dev\src\cli\isp_eval.exe trace --manifest docs\trace_example.ini --out build\trace_example_out
Get-Content build\trace_example_out\summary.txt
Get-Content build\trace_example_out\metrics.csv
```

实际结果（退出码 `0`，写出 `summary.txt` 与 `metrics.csv`，不生成 `crops/`）：

```text
log_format: valid
controlled_ab: improved
controlled_ab_reason: target_improved:ae_settle_time_ms=120.000->40.000;ae_luma_error=11.833->6.667
hardware_evidence: unverified
hardware_evidence_reason: synthetic_selfcheck_hardware_evidence_unverified
side_effect: clean
```

```csv
module,metric_id,label,role,direction,unit,a_value,b_value,delta,valid,invalid_reason
ae_control,ae_settle_time_ms,AE perturbation settle time,target,lower_is_better,ms,120,40,-80,true,
ae_control,ae_luma_error,AE independent observed luma error vs target,target,lower_is_better,code8,11.8333,6.66667,-5.16667,true,
ae_control,ae_oscillation_count,AE post-perturbation oscillation count,side_effect,lower_is_better,count,0,0,0,true,
```

解释：

- `docs\trace_example.ini` 的 `module = ae_control`；输入观测列只有原始逐帧 `ae_control_luma`（code8），不是 `ae_settle_time_ms` 等派生指标。
- 示例显式 `provenance = synthetic_selfcheck`，所以 `log_format=valid` 且 `controlled_ab=improved` 只是格式与规则自检；`hardware_evidence` 被强制为 `unverified`，不能当作真机执行或画质证据。
- 输出目录只创建**一层**，父目录必须已存在。上面的 `build\` 在构建时已存在；若写 `--out build\new_parent\child` 而 `build\new_parent` 不存在，会退出 `3` 且不写报告（见 §5.3）。

### 1.3 生成并核对 45 个合成日志夹具

```powershell
.\build\dev\tools\synth_trace\isp_eval_synth_trace.exe --out build\verify-trace-input\generated_trace45
Get-ChildItem build\verify-trace-input\generated_trace45 -Directory | Measure-Object
Get-ChildItem build\verify-trace-input\generated_trace45 -Recurse -File | Measure-Object
.\build\dev\tests\synth_trace\isp_eval_test_synth_trace.exe --verify build\verify-trace-input\generated_trace45
```

实际结果：生成器退出 `0`，打印写入 45 个 `synthetic_selfcheck` 夹具；统计为 **45 个目录、90 个文件**（每例 `manifest.ini` + `frames.csv`）；`--verify` 退出 `0` 并输出 `synth_trace verify build\verify-trace-input\generated_trace45: 26157 checks passed`。

可再挑一例走真实 CLI：

```powershell
New-Item -ItemType Directory -Force build\verify-trace-input\reports | Out-Null
.\build\dev\src\cli\isp_eval.exe trace --manifest build\verify-trace-input\generated_trace45\synthetic_ae_control\manifest.ini --out build\verify-trace-input\reports\synthetic_ae_control
```

实际结果（退出码 `0`）：`provenance=synthetic_selfcheck`、`log_format=valid`、`controlled_ab=improved`、`hardware_evidence=unverified`、`side_effect=clean`；三项指标 `ae_settle_time_ms` 540→40、`ae_luma_error` 45→5、`ae_oscillation_count` 0→0。

注意生成器的两条边界：

- 45 例全部是合成自检夹具（`provenance = synthetic_selfcheck`），不是实际设备日志，也不代表任何真实传感器/ISP/真机画质；不能把生成目录的数值抄成“真机记录”。
- 生成器只扩展 `--out` 指定目录；遇到已有外部清单、非空非自身目录或同名文件会整体拒绝，避免覆盖用户数据。生成器命令和期望矩阵详见 [synth_trace.md](synth_trace.md)。

## 2. 从真实设备日志到清单与逐帧 CSV

### 2.1 文件布局、相对路径与输入限制

`trace` 每次接一个用例：一个 `manifest.ini` + 它引用的逐帧 CSV。建议把两者放在同一个目录，或把 CSV 放在清单目录下的安全子目录：

```text
my_trace_case/
  manifest.ini
  frames.csv
```

要点：

- 清单内 `frames_csv` 必须是**相对清单所在目录的安全相对路径**：不接受绝对路径、盘符/UNC、`..`/`.`、反斜杠、空分量/重复斜杠、结尾斜杠、`:` 等字符；可写 `frames.csv` 或 `data/frames.csv`。运行时的进程当前目录不必等于清单目录，相对路径始终相对清单目录解析。
- 清单与 CSV 为 UTF-8/ASCII；按契约产出时使用无 BOM、LF 换行；不要在 CSV 写空行、注释行、引号或字段内逗号/CR/LF。清单只支持整行 `#` 注释，`key = value` 在首个 `=` 切分，不做行内注释；单行上限 2048 字节，CSV 单行上限 16384 字节。
- 清单必需结构：`[trace]`、`[arm_a]`、`[arm_b]`、至少一个 `[event.<id>]`、按族需要的 `[reference.<name>]`；`[values]` 可选，但 15 族要给出各自的真实观测列，不声明只会缺证据落入 `unverified`。未知键/重复键/缺必需键/非法枚举/空必需值/格式错误退出 `3` 且不写报告；可解析的语义违规（来源不一致、时间回退、重复帧、事件引用不一致、配置冲突等）写报告但 `log_format=invalid|unverified`，并强制另外两类结论 `unverified`。
- 输出目录 `--out` 只创建最后一层，父目录需已存在；输出目录/报告文件不能指向清单或 CSV 本身；允许重复输出到同一目录覆盖旧报告。
- 解析后结构上限：事件最多 16 个、参考最多 8 个、扩展观测列最多 16 个；`source/device/scene` 等自由文本字段有长度上限（详见 [trace_io.md](trace_io.md) §3–§4）。

### 2.2 固定 22 核心列

逐帧 CSV 表头必须**逐字节**等于固定 22 列顺序，再按清单 `[values] columns` 顺序追加观测列；数据行字段数必须等于 `22 + 观测列数`。列名、顺序、拼写固定，不能增删核心列或调整顺序：

```text
trace_schema,frame_index,time_ms,arm,source,device,scene,config_requested,config_readback,config_applied,effective,readback_ok,stable,event_id,event_kind,event_time_ms,perturbation,reference_present,reference_valid,reference_independent,reference_missing,missing_fields
```

| # | 核心列 | 真实日志填法 / 约束 |
|---|---|---|
| 1 | `trace_schema` | 固定 `1`，每行都要写 |
| 2 | `frame_index` | 非负十进制 uint64；同臂内唯一；只是标识，**不能证明 A/B 同步** |
| 3 | `time_ms` | 有限十进制毫秒，相对场景原点；同一臂按文件行序非递减；空值会记 `log_format=unverified` 且对齐失败；禁止用帧号/行号代替时间 |
| 4 | `arm` | 只能是 `A` 或 `B` |
| 5 | `source` | 非空，必须与清单 `source` 完全一致 |
| 6 | `device` | 非空，必须与清单 `device` 完全一致 |
| 7 | `scene` | 非空，必须与清单 `scene` 完全一致 |
| 8 | `config_requested` | 请求配置；空单元格记入 `missing_fields`；非空须与清单对应臂配置相等或安全细化兼容，否则 `log_format=invalid` |
| 9 | `config_readback` | 读回配置；空值记缺失；与 `config_applied` 冲突或与 `requested` 不相容会进执行证据矛盾 |
| 10 | `config_applied` | 实际生效配置；空值记缺失；与请求/读回冲突会被判矛盾或未生效 |
| 11 | `effective` | `yes` / `no` / `unknown`；空单元格按 `unknown` 并记缺失；`no` 表示未生效 |
| 12 | `readback_ok` | `yes` / `no` / `unknown`；空单元格按 `unknown` 并记缺失 |
| 13 | `stable` | `yes` / `no` / `unknown`；只是输入字段，**从不**作为对齐、参考、生效、效果或硬件证据证明 |
| 14 | `event_id` | 清单事件 id 或空；非空必须存在于清单；只给 kind/time 不给 id 是格式违规 |
| 15 | `event_kind` | 事件 kind 或空；非空必须与清单事件一致；有 `event_id` 时可留空由清单补全，建议显式填写 |
| 16 | `event_time_ms` | 有限十进制或空；非空必须与清单事件 `time_ms` 一致；有 `event_id` 时可留空由清单补全 |
| 17 | `perturbation` | `yes` / `no` / `unknown`；标记该帧是否位于扰动/事件影响段（具体用法见各族文档） |
| 18 | `reference_present` | 该帧独立参考是否提供；正常证据写 `yes`；空值按 `unknown` 并记缺失 |
| 19 | `reference_valid` | 该帧独立参考是否有效；正常写 `yes`；空值记缺失 |
| 20 | `reference_independent` | 该帧独立参考是否独立；正常写 `yes`；空值记缺失 |
| 21 | `reference_missing` | 空或缺失/无效原因文本；非空会阻止 `controlled_ab` 并保留在报告中；不能含逗号/CR/LF |
| 22 | `missing_fields` | 空或 `;` 分隔的缺失字段名；非空即关键证据缺失，阻止 `controlled_ab`；解析器会自动追加空/非法观测列、空 `config_*`、空 `effective`/`readback_ok`、空参考三态字段，不要手工补 0/默认值掩盖 |

补充：

- 配置兼容允许清单写基础配置、行内写以 `; , space tab / | :` 分隔的细化前缀（例如清单 `ae_control=on`、行 `ae_control=on;exposure=auto` 兼容）；不是这种关系就按冲突处理。
- 清单或行内参考声明自相矛盾（如 `present=no` 却 `valid=yes`/`independent=yes`）会写报告并 `log_format=invalid`；`present!=yes` 或 `valid!=yes` 时 `missing_reason` 必须非空，否则属于清单输入错误（退出 `3`、不写报告）。
- 行顺序推荐按时间升序，A/B 相邻成对；解析器逐臂检查 `time_ms` 非递减并检查 `(arm, frame_index)` 唯一。

### 2.3 扩展观测列：原始逐帧测量 ≠ 输出指标

清单在 `[values]` 声明逐帧 CSV 核心 22 列之后追加的观测列：

```ini
[values]
columns = ae_control_luma
units = code8
```

规则：

- `columns` 与 `units` 都必填、逗号分隔、等长、非空；列名匹配 `[A-Za-z_][A-Za-z0-9_]*`，不区分大小写不得重复，不得覆盖 22 个核心列；最多 16 列。
- 单位必须按各族要求**精确拼写、区分大小写**（如 `code8`、`ms`、`%`、`steps`、`ratio`、`flag`、`count`、`Hz`）。单位不符通常使指标无效并使 `controlled_ab=unverified`。
- 观测单元格只填**原始逐帧测量值**：有限十进制（不要千分位、引号、逗号、`NaN`/`Inf`/十六进制等非法文本）；flag 列只写 `0`/`1`，count 非负整数，code8 通常在 `[0,255]`，`%` 在 `[0,100]`，各模块值域见族文档。
- 空单元格或非法观测值会被解析器判为缺失（`value_valid=false`，不补 0/不插值），并把列名追加进该行 `missing_fields`；合法有限但越过模块值域的值由模块判无效/拒绝。两者都不会产生假通过。
- 可以在 `[values]` 中附加设备原始列用于保留追溯字段，但**不能替代必需观测列**；不被模块使用的附加列不参与判据。

**最重要区分**：不要把分析器算出的输出指标填进输入列，即使名字相同也要看它是否是“每帧原始观测”：

| 族 | 必须输入的逐帧原始观测（`[values]`） | `metrics.csv` 输出指标（分析器计算，禁止当输入） |
|---|---|---|
| A01 `ae_stats` | `ae_stats_reported_luma`、`ae_stats_observed_luma`、`ae_stats_latency_ms`、`ae_stats_clip_pct`（后两者虽是逐帧原始值，输出中同名但按 post 窗口汇总） | `ae_luma_error`、`ae_stats_latency_ms`、`ae_clip_pct` |
| A02 `ae_control` | `ae_control_luma`（逐帧独立主体/区域平均亮度） | `ae_settle_time_ms`、`ae_luma_error`、`ae_oscillation_count` |
| A03 `ae_flicker` | `ae_flicker_band_luma`、`ae_flicker_stripe_delta`、`ae_flicker_update_latency_ms`、`ae_flicker_underexposure_pct` | `flicker_band_amplitude`、`flicker_update_latency_ms`、`underexposure_pct` |
| A04 `ae_policy` | `ae_policy_subject_luma`、`ae_policy_highlight_luma`、`ae_policy_highlight_clip_pct` | `backlight_subject_error`、`strategy_settle_time_ms`、`highlight_clip_pct` |
| A05 `awb_stats` | `awb_chroma_error`、`awb_stats_latency_ms`、`neutral_cast_error`（逐帧独立测量；输出同名但取 post 窗口均值） | `awb_chroma_error`、`awb_stats_latency_ms`、`neutral_cast_error` |
| A06 `awb_control` | **仅** `awb_chroma_error`（逐帧独立误差序列） | `awb_settle_time_ms`、`awb_chroma_error`、`awb_oscillation_count` |
| A07 `af_query` | `af_query_request_ms`、`af_query_response_ms`、`af_position_reported_steps`、`af_motor_position_steps` | `af_query_latency_ms`、`af_position_report_error`、`af_unexpected_move_count` |
| A08 `af_window` | `af_window_start_steps`、`af_window_end_steps`、`af_window_in_peak`、`af_window_total_peak`、`af_window_out_energy`、`af_window_total_energy` | `af_window_peak_ratio`、`af_window_latency_ms`、`af_window_leak_ratio` |
| A09 `af_search` | `af_motor_position_steps`（逐帧马达位置） | `af_focus_time_ms`、`af_focus_error`、`af_hunting_count` |
| I07 / S01–S05 | 各族列名与输出指标多数同名，但输入必须仍是**每帧原始值**（不是每臂均值、最终状态或判定结果） | 见 §4 速查表的输出指标列 |

实际复验（临时副本，见 §5.3）：把 A02 的 `[values]` 从 `ae_control_luma` 换成 `ae_settle_time_ms`（单位 `ms`），解析器会接受列声明，但求值器返回 `controlled_ab=unverified`、原因 `missing_observation_column:ae_control_luma`，三项指标全部 `valid=false`。

### 2.4 AE 案例：A02 `ae_control` 从设备日志到清单与 `frames.csv`

下面用 A02 `ae_control` 演示一次完整转换。**示例中的 `source`/`device` 是显式占位符，逐帧亮度是用于手算核对的示例数值，不是仓库内置真机记录，也不证明任何真实设备。** 换成你自己的日志时，必须保留同样的字段映射与证据来源，不要保留占位元数据。

#### 2.4.1 从设备日志提取什么

外部采集/日志侧需要准备：

1. **场景相对时间轴**：以同一场景起点为 `t = 0`，记录每帧 `time_ms`、扰动事件时刻和每臂帧时间；A/B 共享同一场景时间原点。
2. **两臂执行证据**：每帧/每臂的 `config_requested`、`config_readback`、`config_applied`（来自请求/驱动读回/生效记录）、`effective`、`readback_ok`（三态，缺证据写 `unknown` 或留空，不要猜 `yes`）。
3. **独立逐帧观测 `ae_control_luma`**：由外部测量得到的每帧主体/目标区域平均亮度（code8），不是设备 AE 自报的统计量、曝光参数或算法输出。记录其测量区域/方法并与目标亮度参考对应。
4. **独立参考 `reference.target_luma`**：来自实验设计/外部目标亮度参考（本示例 `value = 128 code8`，独立来源字段写你的参考记录 ID/路径）；`present/valid/independent=yes` 必须真实填写。
5. **场景事件**：扰动/换光事件 `light_step` 在 `1000 ms`（`kind=perturbation`、`arm=both`）。本示例另加一个晚段 `settle_check@1160 ms`（`kind=settle`、`arm=both`）作为晚段帧显式事件引用的锚点；A02 的触发事件仍取清单中第一个 `perturbation|stimulus arm=both` 事件，即 `light_step`。
6. **证据来源元数据**：`provenance`、`source`、`device`、`scene`；真实设备日志接入时才声明 `provenance=device_record`（见 §2.4.5 的重要限制）。

示例采集表（16 帧：每臂 8 帧，40 ms 间隔；场景相对时间）：

| `time_ms` | 事件锚点 | A 臂 `ae_control_luma` | B 臂 `ae_control_luma` | 说明 |
|---:|---|---:|---:|---|
| 920 | `light_step` 前 | 186 | 186 | pre；`perturbation=no` |
| 960 | `light_step` 前 | 181 | 181 | pre；`perturbation=no` |
| 1000 | `light_step` 发生 | 166 | 160 | post 起点 |
| 1040 | post | 151 | 136 | B 误差 8，仍在 ±8 带内 |
| 1080 | post | 139 | 128 | |
| 1120 | post | 131 | 128 | A 误差 3 |
| 1160 | `settle_check` | 129 | 128 | A 连续第 2 个 ≤8 的配对 |
| 1200 | post | 128 | 128 | |

目标亮度参考 `128 code8`。手算规则（与 [trace_ae_control.md](trace_ae_control.md) 一致）：

- post 配对为 `t_pair >= 1000 ms` 的 6 对；A/B 最近时间配对（时间差 0 ≤ `sync_tolerance_ms=100`）。
- A post 误差序列：`38, 23, 11, 3, 1, 0`；首次连续 2 对 `|luma-128| <= 8` 从 `1120 ms` 开始 → `ae_settle_time_ms = 120`；`ae_luma_error = (38+23+11+3+1+0)/6 = 12.6667`。
- B post 误差序列：`32, 8, 0, 0, 0, 0`；首次连续 2 对从 `1040 ms` 开始 → `ae_settle_time_ms = 40`；`ae_luma_error = (32+8)/6 = 6.66667`。
- 振荡 deadband 为 `|误差| >= 4` 的样本间符号翻转；两臂都在目标同一侧 → `ae_oscillation_count = 0`，`side_effect = clean`。
- 两项目标指标均达到显著性阈值（settle 降低 80 ms、luma error 降低 6 code8）→ `controlled_ab = improved`。

#### 2.4.2 清单 `manifest.ini`（可复制）

```ini
# Input-guide A02 mapping template (placeholder metadata and illustrative values).
# NOT a real device record and NOT measured hardware evidence.
# Replace source/device and per-frame observations with your own captured logs.
[trace]
trace_schema = 1
module = ae_control
trace_id = guide_ae_control_light_step
source = REPLACE_WITH_YOUR_LOG_SOURCE
device = REPLACE_WITH_YOUR_DEVICE_BOARD_FW
scene = ae_light_step_target_128_code8
provenance = device_record
time_basis = relative_ms
sync_tolerance_ms = 100
frames_csv = frames.csv
description = input guide AE control mapping example placeholder metadata not measured

[arm_a]
config_requested = ae_control=off
config_readback = ae_control=off
config_applied = ae_control=off
effective = yes
readback_ok = yes

[arm_b]
config_requested = ae_control=on
config_readback = ae_control=on
config_applied = ae_control=on
effective = yes
readback_ok = yes

[event.light_step]
kind = perturbation
time_ms = 1000
arm = both
description = scene light step anchor

[event.settle_check]
kind = settle
time_ms = 1160
arm = both
description = late window event reference for frames after 1100 ms

[reference.target_luma]
kind = target_luma
present = yes
valid = yes
independent = yes
source = REPLACE_WITH_INDEPENDENT_TARGET_LUMA_REFERENCE
expected = target_luma_code8_128
value = 128
unit = code8
time_ms = 1000
missing_reason =

[values]
columns = ae_control_luma
units = code8
```

字段说明：

- `frames_csv = frames.csv` 是相对清单目录的安全路径；`trace_schema`/`time_basis`/`sync_tolerance_ms` 固定按 trace schema 1 填写。
- `[arm_a]`/`[arm_b]` 的三项配置必须与 CSV 每行对应臂配置相容；`effective`/`readback_ok` 必须是三态之一。`stable` 不在这里声明，而在 CSV 逐帧填写。
- `[reference.target_luma]` 的节名只剥一次 `reference.` 前缀，模块和报告使用裸名 `target_luma`；不要写成 `[reference.reference.target_luma]` 或 `[reference.]`。
- `[values]` 的列名/单位必须与 CSV 表头最后追加的列及逐行单元格对应。

#### 2.4.3 逐帧 `frames.csv`（22 核心列 + 1 扩展列）

```csv
trace_schema,frame_index,time_ms,arm,source,device,scene,config_requested,config_readback,config_applied,effective,readback_ok,stable,event_id,event_kind,event_time_ms,perturbation,reference_present,reference_valid,reference_independent,reference_missing,missing_fields,ae_control_luma
1,0,920,A,REPLACE_WITH_YOUR_LOG_SOURCE,REPLACE_WITH_YOUR_DEVICE_BOARD_FW,ae_light_step_target_128_code8,ae_control=off,ae_control=off,ae_control=off,yes,yes,unknown,light_step,perturbation,1000,no,yes,yes,yes,,,186
1,0,920,B,REPLACE_WITH_YOUR_LOG_SOURCE,REPLACE_WITH_YOUR_DEVICE_BOARD_FW,ae_light_step_target_128_code8,ae_control=on,ae_control=on,ae_control=on,yes,yes,unknown,light_step,perturbation,1000,no,yes,yes,yes,,,186
1,1,960,A,REPLACE_WITH_YOUR_LOG_SOURCE,REPLACE_WITH_YOUR_DEVICE_BOARD_FW,ae_light_step_target_128_code8,ae_control=off,ae_control=off,ae_control=off,yes,yes,unknown,light_step,perturbation,1000,no,yes,yes,yes,,,181
1,1,960,B,REPLACE_WITH_YOUR_LOG_SOURCE,REPLACE_WITH_YOUR_DEVICE_BOARD_FW,ae_light_step_target_128_code8,ae_control=on,ae_control=on,ae_control=on,yes,yes,unknown,light_step,perturbation,1000,no,yes,yes,yes,,,181
1,2,1000,A,REPLACE_WITH_YOUR_LOG_SOURCE,REPLACE_WITH_YOUR_DEVICE_BOARD_FW,ae_light_step_target_128_code8,ae_control=off,ae_control=off,ae_control=off,yes,yes,unknown,light_step,perturbation,1000,yes,yes,yes,yes,,,166
1,2,1000,B,REPLACE_WITH_YOUR_LOG_SOURCE,REPLACE_WITH_YOUR_DEVICE_BOARD_FW,ae_light_step_target_128_code8,ae_control=on,ae_control=on,ae_control=on,yes,yes,unknown,light_step,perturbation,1000,yes,yes,yes,yes,,,160
1,3,1040,A,REPLACE_WITH_YOUR_LOG_SOURCE,REPLACE_WITH_YOUR_DEVICE_BOARD_FW,ae_light_step_target_128_code8,ae_control=off,ae_control=off,ae_control=off,yes,yes,unknown,light_step,perturbation,1000,yes,yes,yes,yes,,,151
1,3,1040,B,REPLACE_WITH_YOUR_LOG_SOURCE,REPLACE_WITH_YOUR_DEVICE_BOARD_FW,ae_light_step_target_128_code8,ae_control=on,ae_control=on,ae_control=on,yes,yes,unknown,light_step,perturbation,1000,yes,yes,yes,yes,,,136
1,4,1080,A,REPLACE_WITH_YOUR_LOG_SOURCE,REPLACE_WITH_YOUR_DEVICE_BOARD_FW,ae_light_step_target_128_code8,ae_control=off,ae_control=off,ae_control=off,yes,yes,unknown,light_step,perturbation,1000,yes,yes,yes,yes,,,139
1,4,1080,B,REPLACE_WITH_YOUR_LOG_SOURCE,REPLACE_WITH_YOUR_DEVICE_BOARD_FW,ae_light_step_target_128_code8,ae_control=on,ae_control=on,ae_control=on,yes,yes,unknown,light_step,perturbation,1000,yes,yes,yes,yes,,,128
1,5,1120,A,REPLACE_WITH_YOUR_LOG_SOURCE,REPLACE_WITH_YOUR_DEVICE_BOARD_FW,ae_light_step_target_128_code8,ae_control=off,ae_control=off,ae_control=off,yes,yes,unknown,settle_check,settle,1160,yes,yes,yes,yes,,,131
1,5,1120,B,REPLACE_WITH_YOUR_LOG_SOURCE,REPLACE_WITH_YOUR_DEVICE_BOARD_FW,ae_light_step_target_128_code8,ae_control=on,ae_control=on,ae_control=on,yes,yes,unknown,settle_check,settle,1160,yes,yes,yes,yes,,,128
1,6,1160,A,REPLACE_WITH_YOUR_LOG_SOURCE,REPLACE_WITH_YOUR_DEVICE_BOARD_FW,ae_light_step_target_128_code8,ae_control=off,ae_control=off,ae_control=off,yes,yes,unknown,settle_check,settle,1160,yes,yes,yes,yes,,,129
1,6,1160,B,REPLACE_WITH_YOUR_LOG_SOURCE,REPLACE_WITH_YOUR_DEVICE_BOARD_FW,ae_light_step_target_128_code8,ae_control=on,ae_control=on,ae_control=on,yes,yes,unknown,settle_check,settle,1160,yes,yes,yes,yes,,,128
1,7,1200,A,REPLACE_WITH_YOUR_LOG_SOURCE,REPLACE_WITH_YOUR_DEVICE_BOARD_FW,ae_light_step_target_128_code8,ae_control=off,ae_control=off,ae_control=off,yes,yes,unknown,settle_check,settle,1160,yes,yes,yes,yes,,,128
1,7,1200,B,REPLACE_WITH_YOUR_LOG_SOURCE,REPLACE_WITH_YOUR_DEVICE_BOARD_FW,ae_light_step_target_128_code8,ae_control=on,ae_control=on,ae_control=on,yes,yes,unknown,settle_check,settle,1160,yes,yes,yes,yes,,,128
```

#### 2.4.4 实际运行结果与解释

在项目 `build\verify-trace-input` 下保存上述临时副本后执行：

```powershell
.\build\dev\src\cli\isp_eval.exe trace --manifest build\verify-trace-input\ae_case\manifest.ini --out build\verify-trace-input\ae_report
```

实际退出码 `0`，报告关键行：

```text
provenance: device_record
data_note: user-supplied device/log record; local log consistency check only, not independent hardware acceptance or real-device quality validation
log_format: valid
controlled_ab: improved
controlled_ab_reason: target_improved:ae_settle_time_ms=120.000->40.000;ae_luma_error=12.667->6.667
hardware_evidence: confirmed
hardware_evidence_reason: hardware_execution_confirmed:readback_applied_effective_ok
side_effect: clean
side_effect_note: guard_clean:ae_oscillation_count=0->0:delta=0
```

`metrics.csv` 实际内容：

```csv
module,metric_id,label,role,direction,unit,a_value,b_value,delta,valid,invalid_reason
ae_control,ae_settle_time_ms,AE perturbation settle time,target,lower_is_better,ms,120,40,-80,true,
ae_control,ae_luma_error,AE independent observed luma error vs target,target,lower_is_better,code8,12.6667,6.66667,-6,true,
ae_control,ae_oscillation_count,AE post-perturbation oscillation count,side_effect,lower_is_better,count,0,0,0,true,
```

解释：

- `controlled_ab=improved` 来自独立观测 `ae_control_luma` 的 post 逐帧序列与独立 `target_luma=128 code8`，不是来自 `stable`、配置字符串或设备名。
- 示例加 `[event.settle_check]` 的原因：解析器的显式事件引用检查要求带 `event_id` 的帧满足 `frame.time_ms >= event.time_ms - sync_tolerance_ms`；若存在更晚事件，还要满足 `frame.time_ms < next_event.time_ms`，否则有更晚事件时窗口在下一事件前截止、无更晚事件时才限制在 `event + tolerance` 内。`light_step@1000` 的下一事件是 `settle_check@1160`，而 `settle_check@1160` 自身窗口为 `[1060, 1260]`，因此 `1120/1160/1200` 的晚段帧引用 `settle_check` 合法。若不加晚段事件却让 `1120/1200` 引用 `light_step@1000`，就会触发 §5.3 的事件超容差异常。
- 独立参考节在报告中保留裸名 `target_luma`，逐帧参考三态与 `reference_missing` 全部为正常证据。

#### 2.4.5 证据来源、缺失字段与 `device_record` 的重要限制

- `source`、`device`、`scene`、`provenance`、`[reference].source`、`expected` 都是**未签名自由文本元数据**，不是硬件签名或采集链路认证。`source`/`device`/`scene` 必须在清单与每一行 CSV 完全一致，否则 `log_format=invalid`。
- `provenance=synthetic_selfcheck` 在 CLI 最终报告中由运行器无条件强制 `hardware_evidence=unverified`：普通非 DUMMY 项原因固定 `synthetic_selfcheck_hardware_evidence_unverified`，S04 DUMMY 原因固定 `capability_only_unverified`；当 `log_format != valid` 时 runner 提前门控，所有模块（含 DUMMY）均为 `unverified`、原因 `log_format_not_valid:<log_format_reason>`。模块直调（`isp_eval_trace_eval_<token>()`）的原因码/规则见各族文档，不等于 CLI 报告原因码。把上面同一模板的 `provenance` 改为 `synthetic_selfcheck` 后实际运行：`log_format=valid`、`controlled_ab=improved`、`hardware_evidence=unverified`、原因 `synthetic_selfcheck_hardware_evidence_unverified`。
- 上面的占位模板声明 `provenance=device_record` 且执行字段自洽，真实 CLI 给出 `hardware_evidence=confirmed`；这**只**说明日志内 `config_requested`/`config_readback`/`config_applied` 与 `effective`/`readback_ok` 相互一致，**不**证明存在真实设备、真实传感器、真实寄存器/标定或真实运行，也不能把占位元数据当成设备记录。`device_record` 只是进入本地执行证据判定的声明门槛；其他非设备自定义来源（如 `vendor_custom`）在执行字段一致时保持 `unverified`，在字段矛盾或未生效时可由 runner 审计得出 `contradicted`/`not_confirmed`，但任何来源的 `confirmed` 都不确认真实硬件或采集来源。真实来源核验需要设备签名、采集链路认证或设备桥，超出本工具。
- 缺失字段处理：若真实日志缺少某帧的观测或执行证据，**留空**并让解析器把列名追加到 `missing_fields`（也可在 `missing_fields` 显式列出缺失字段，但不能填 0/均值/猜测值）；若缺少独立参考，清单写 `present=no`/`valid=no`/`independent=no` 和非空 `missing_reason`，并让帧级参考状态如实写 `no`/`unknown` 与 `reference_missing`（整体缺失通常写 `no,no,no,<missing_reason>`；S04 DUMMY 无必需参考可写 `no,unknown,unknown,`），不得伪装成 `yes,yes,yes,`。
- 缺少观测列/空单元格/非法观测列会被解析器或模块记录为缺失；实测空白 B 帧 `ae_control_luma` 时报告 `missing_fields: ae_control_luma`、`controlled_ab=unverified`，但执行证据仍可独立评估（详见 §5.3）。这说明“缺观测阻断受控对比”不等于“硬件执行字段自动失真”，三类结论必须分开看。

## 3. 事件锚点、相对时间对齐与独立参考

### 3.1 事件与时间基准

- 所有事件、帧都用同一个场景原点的相对时间：清单 `time_basis = relative_ms`，`[event.<id>].time_ms` 与 CSV `time_ms` 单位均为毫秒（允许有限负数，但场景采集通常以 `t=0` 为起点）。`sync_tolerance_ms` 是非负 u32 对齐容差 `T`。
- 事件 `kind` 仅限 `perturbation | stimulus | restore | settle | capability | query | reference`，`arm` 仅限 `A | B | both | none`。事件 id 由 `[event.<id>]` 节名给出，只允许 `[A-Za-z0-9_.-]` 且唯一。
- CSV 的 `event_id`/`event_kind`/`event_time_ms` 可全空；非空时必须与清单事件一致。建议显式填写三者以方便人工核对。事件字段设了 kind/time 却没有 `event_id` 属于格式违规。
- 运行器侧的显式引用对齐规则（实际代码行为）：带 `event_id` 的帧必须 `time_ms >= event.time_ms - T`；如果清单中存在严格晚于该事件的事件，还必须 `time_ms < next_event.time_ms`（这样支持 A09 的相位窗 `[event, next_event)`）；如果没有更晚事件，则必须 `time_ms <= event.time_ms + T`。同时至少存在一个事件，其 `±T` 内各有至少一帧 A 与 B。完全不使用 `frame_index` 配对。
- 模块内部窗口可能比运行器更严格/不同：A01–A04 使用 A/B 最近时间配对（`|tA-tB| <= T`，配对时间取均值），其中 A02/A04 要求至少 1 对 post 落在 `[E, E+T]`，A02/A04 还需双臂连续 2 对达标；A03 需 post ≥4 对且覆盖至少 2 个频闪周期；A05/A06 用前后锚窗 `[E-T, E]`/`[E, E+T]` 和 post 测量窗 `[E, E+5000]`（被下一个扰动/激励/恢复事件截断）；A08 要求恰好一个共享扰动事件并取 `[E, E+T]` 最早响应行；A09 要求独立的 near/far 相位事件并定义 `[early, late)` 与 `[late, +∞)` 两个相位窗；S01–S05 按事件优先级取各臂 `±T` 内最近帧。各族具体规则见 §4 与对应族文档。

因此，**帧号相同、行号相邻、`stable=yes` 都不是同步或生效证明**。真实设备日志必须把 A/B 帧和事件落到真实场景相对时间轴后再填 `time_ms`。

### 3.2 独立参考

- 独立参考节写作 `[reference.<name>]`；解析器只剥一次 `reference.` 前缀，内存与报告使用**裸名** `<name>`（如 `[reference.target_luma]` → `target_luma`）。必须 `present=yes && valid=yes && independent=yes`、`source` 非空、`missing_reason` 为空，才可用于 `controlled_ab`。`present!=yes` 或 `valid!=yes` 时 `missing_reason` 必须非空，否则清单解析失败退出 `3`；`present=yes && valid=yes && independent=yes` 但 `missing_reason` 非空时保留原文并使 `controlled_ab=unverified`。
- 可选 `value` 为有限十进制；写了 `value` 就必须有非空 `unit`。不同族对参考值/单位/时间的要求不同：A01/A02/A04/A07/A08 等要求 `target_luma`/`af_target` 带 `value` 和对应单位；A03 要求 `flicker_source` 带 `value`（Hz、>0）和时间且与事件对齐；A05/A06 的 `neutral_target` 只要求三态/来源/缺失原因，`value` 可选；A09 的 near/far 目标值按 `expected` 文本或额外参考 `af_target_near`/`af_target_far` 解析；S 组参考 `value` 可选但带值必须有单位；S04 DUMMY 无必需参考。
- 帧级也有 `reference_present`/`reference_valid`/`reference_independent`/`reference_missing` 四列。正常证据行写 `yes,yes,yes,`；缺参考时不能伪装成正常。受影响的 `controlled_ab` 会变成 `unverified` 并保留原因，但执行证据完整时 `device_record` 的 `hardware_evidence` 仍可独立判断（两轴分开）。
- **独立**指参考来自实验设计/外部测量（目标亮度、频闪光源、中性灰卡、近远焦靶、硬件规格/期望状态、恢复参考、标定期望、日夜场景等），不由被测臂自身输出或自报值推导。工具只能检查声明和一致性，不能验证物理独立性、参考文件真实性或采集来源。
- 保留限制 B4：`isp_eval_trace_frame` 只有一组帧级参考状态字段；A09 可同时使用 `af_target` 与额外 `af_target_near`/`af_target_far`，但额外参考的 present/valid/independent 仅在清单级检查，不能逐帧分别表达每个参考的缺失状态（见 [contract.md](contract.md) §13.8）。

## 4. 15 族速查表

> 下表从 [contract.md](contract.md) §13.5 与各族 `docs/trace_<token>.md` 提炼，供接入和排错快速定位；完整定义、阈值和原因码以原文为准。所有时间区间均为同一场景相对时间，`T = sync_tolerance_ms`；输出指标写入 `metrics.csv`，不能反过来当输入观测列。表中“必需参考”均要求 `present=yes && valid=yes && independent=yes`、`source` 非空、`missing_reason` 为空。

### 4.1 输入、参考、事件与输出

| 族 / token | 必需原始观测列（`[values]`：unit，域/约束） | 必需独立参考（裸名与额外要点） | 事件、窗口与最小有效序列 | 输出指标（`metrics.csv`） | 原文 |
|---|---|---|---|---|---|
| I07 `rgbir` | `ir_capability_flag`、`ir_illumination_readback_flag`、`normal_mode_contamination_flag`（均 `flag`，0/1；同臂全部有效帧各自一致）；可追加 `ir_leakage`/`color_cast`/`visible_loss`/`noise` 等诊断列 | `hardware_spec`（可选 `value` 仅 `unit=flag` 时解释为 0/1 能力规格；`expected`/设备名/来源文本只作元数据） | ≥1 合法事件；A/B 各≥1 帧；硬件确认需 `kind=capability` 事件且有 B 帧按时间对齐；三列 flag 有效且整臂一致（缺列不推导） | `ir_capability_flag`（target,none,flag）、`ir_illumination_readback_flag`（target,none,flag）、`normal_mode_contamination_flag`（side_effect,lower,flag）；附加列可出诊断指标 | [trace_rgbir.md](trace_rgbir.md) |
| A01 `ae_stats` | `ae_stats_reported_luma`、`ae_stats_observed_luma`（code8，0..255；每帧 `abs(reported-observed)<=4.0`）、`ae_stats_latency_ms`（ms，≥0）、`ae_stats_clip_pct`（%，0..100） | `target_luma`：`value` 有限且在 0..255、`unit=code8` | 取首个 `kind∈{perturbation,stimulus,restore,settle,query,reference}` 且 `arm=both` 的事件；A/B 最近时间配对，post 配对≥3 且至少 1 对在 `[E,E+T]` | `ae_luma_error`（target,lower,code8）、`ae_stats_latency_ms`（target,lower,ms）、`ae_clip_pct`（side_effect,lower,%） | [trace_ae_stats.md](trace_ae_stats.md) |
| A02 `ae_control` | `ae_control_luma`（code8，0..255；逐帧独立主体/区域平均亮度）；**不要**填 settle/luma error/oscillation | `target_luma`：`value` 有限 0..255、`unit=code8` | 取首个 `kind∈{perturbation,stimulus}` 且 `arm=both` 的事件；最近时间配对；post 配对≥3、至少 1 对在 `[E,E+T]`；双臂各连续 2 对 `abs(luma-target)<=8.0` | `ae_settle_time_ms`（target,lower,ms）、`ae_luma_error`（target,lower,code8）、`ae_oscillation_count`（side_effect,lower,count） | [trace_ae_control.md](trace_ae_control.md) |
| A03 `ae_flicker` | `ae_flicker_band_luma`（code8，0..255；每臂 post 均值≥4.0）、`ae_flicker_stripe_delta`（code8，0..255）、`ae_flicker_update_latency_ms`（ms，≥0）、`ae_flicker_underexposure_pct`（%，0..100） | `flicker_source`：`value` 有限 `>0`、`unit=Hz`；`time_ms` 必须存在且与事件差 `<=T` | 取首个 `kind∈{perturbation,stimulus,reference}` 且 `arm=both` 的事件；最近时间配对；post 配对≥4、至少 1 对在 `[E,E+T]`；首末 post 配对跨度 `>=2*1000/frequency` ms | `flicker_band_amplitude`（target,lower,%）、`flicker_update_latency_ms`（target,lower,ms）、`underexposure_pct`（side_effect,lower,%） | [trace_ae_flicker.md](trace_ae_flicker.md) |
| A04 `ae_policy` | `ae_policy_subject_luma`、`ae_policy_highlight_luma`（code8，0..255）、`ae_policy_highlight_clip_pct`（%，0..100） | `target_luma`：`value` 有限 0..255、`unit=code8` | 取首个 `kind∈{perturbation,stimulus}` 且 `arm=both` 的事件；最近时间配对；post 配对≥3、至少 1 对在 `[E,E+T]`；双臂各连续 2 对 `abs(subject_luma-target)<=8.0` | `backlight_subject_error`（target,lower,code8）、`strategy_settle_time_ms`（target,lower,ms）、`highlight_clip_pct`（side_effect,lower,%） | [trace_ae_policy.md](trace_ae_policy.md) |
| A05 `awb_stats` | `awb_chroma_error`（code8，有限≥0）、`awb_stats_latency_ms`（ms，有限≥0）、`neutral_cast_error`（code8，有限≥0）；三列均为外部独立逐帧测量 | `neutral_target`：三态/来源/缺失原因齐全；写 `value` 时须有非空/有效 `unit` | 取首个 `kind∈{perturbation,stimulus}` 且 `arm=both` 的事件 E；每臂 pre 锚 `[E-T,E]` 与 post 锚 `[E,E+T]` 各≥1 帧；post 测量窗 `[E,E+5000]`，被下一个严格晚于 E 的 `perturbation`/`stimulus`/`restore` 截断；窗内每项≥1 有效帧 | `awb_chroma_error`（target,lower,code8）、`awb_stats_latency_ms`（target,lower,ms）、`neutral_cast_error`（side_effect,lower,code8） | [trace_awb_stats.md](trace_awb_stats.md) |
| A06 `awb_control` | **仅** `awb_chroma_error`（code8，有限≥0，逐帧独立误差序列）；**不要**填 settle/oscillation 输出列 | `neutral_target`：同 A05 | 同 A05 的 E、pre/post 锚与 post 窗；每臂 post 有效样本≥2 才能算 settle、≥3 才能算 oscillation；settle 取最后一次 `>3.0` 后首个 `<=3.0` 且保持到窗末的样本；oscillation 由相邻 `abs(Δ)>=0.5` 的方向反转次数推导 | `awb_settle_time_ms`（target,lower,ms）、`awb_chroma_error`（target,lower,code8）、`awb_oscillation_count`（side_effect,lower,count） | [trace_awb_control.md](trace_awb_control.md) |
| A07 `af_query` | `af_query_request_ms`、`af_query_response_ms`（ms，≥0；对齐查询帧须 `response>=request`）、`af_position_reported_steps`（steps）、`af_motor_position_steps`（steps；全臂所有帧有效，用于副作用） | `af_target`：`value` 有限、`unit=steps`；查询帧马达到参考 `±2.0 steps` | 至少一个 `kind=query` 事件适用于 A（`both`/`A`），至少一个适用于 B（`both`/`B`）；每臂≥1 帧在对应事件 `±T` 内；查询帧位置锁 | `af_query_latency_ms`（target,lower,ms）、`af_position_report_error`（target,lower,steps）、`af_unexpected_move_count`（side_effect,lower,count） | [trace_af_query.md](trace_af_query.md) |
| A08 `af_window` | `af_window_start_steps`、`af_window_end_steps`（steps；`end-start>0`）、`af_window_in_peak`、`af_window_total_peak`、`af_window_out_energy`、`af_window_total_energy`（ratio；`total_peak>0`、`in_peak<=total_peak`、`out_energy<=total_energy` 等） | `af_target`：`value` 有限、`unit=steps`；目标须在窗内且 A/B 窗口一致 | 清单**恰有 1 个** `kind∈{perturbation,stimulus}` 且 `arm=both` 的共享扰动事件；每臂取 `[E,E+T]` 内最早响应行，该行 6 列有效且窗口/统计合法 | `af_window_peak_ratio`（target,higher,ratio）、`af_window_latency_ms`（target,lower,ms）、`af_window_leak_ratio`（side_effect,lower,ratio） | [trace_af_window.md](trace_af_window.md) |
| A09 `af_search` | `af_motor_position_steps`（steps；该臂全部帧有效；每相位末段连续锁定 `±2.0 steps`） | `af_target`：近/远靶值优先级：① `expected` 文本 `near_steps=<n>;far_steps=<n>`（也接受 `near=`/`far=`、`,`/空格、大小写不敏感）；② 单键+主参考自身 `value`（`unit=steps`）补齐；③ 额外参考 `af_target_near`/`af_target_far`（各自 `value`+`unit=steps`）；两值有限且不同 | 清单必须各恰有 1 个 `kind∈{perturbation,stimulus}`、`arm=both` 且 id 含 `near`/`far` 的事件（不能同时含两者），时间不同；较早事件窗 `[early,late)`、较晚 `[late,+∞)`；每臂每相位≥1 帧、最早相位帧延迟 `<=T`、相位末尾连续锁定 | `af_focus_time_ms`（target,lower,ms）、`af_focus_error`（target,lower,steps）、`af_hunting_count`（side_effect,lower,count） | [trace_af_search.md](trace_af_search.md) |
| S01 `init_gain` | `init_ready_time_ms`（ms，≥0）、`version_match_flag`、`gain_index_match_flag`（flag，0/1）、`unexpected_reset_count`（count，非负整数）；逐帧原始值 | `expected_state`：三态/来源/缺失原因齐全；可选 `expected` 文本；带 `value` 时须有非空/有效 `unit` | 事件优先级 `stimulus>settle>query>capability>perturbation>restore>reference`（仅 `arm!=none`）；每臂取 `±T` 内最近帧，优先双臂对齐且 4 列有效；`controlled_ab` 恒 `unverified` | `init_ready_time_ms`（target,lower,ms）、`version_match_flag`（target,higher,flag）、`gain_index_match_flag`（target,higher,flag）、`unexpected_reset_count`（side_effect,lower,count） | [trace_init_gain.md](trace_init_gain.md) |
| S02 `bypass` | `bypass_readback_confirm_flag`（flag，0/1）、`restore_error`（code8，0..255）、`restore_latency_ms`（ms，≥0）、`bypass_artifact_count`（count，非负整数） | `restore_reference`：三态/来源/缺失原因齐全；带 `value` 时须有非空/有效 `unit` | 事件优先级 `restore>settle>perturbation>stimulus>query>capability>reference`（仅 `arm!=none`）；每臂取 `±T` 内最近帧，优先双臂对齐且 4 列有效；B 确认=1、恢复延迟≤1000ms；恢复误差变化≥0.5 code8/延迟变化≥1.0ms 才计分；旁路成功本身不算改善（可 `no_significant_change`） | `bypass_readback_confirm_flag`（target,higher,flag）、`restore_error`（target,lower,code8）、`restore_latency_ms`（target,lower,ms）、`bypass_artifact_count`（side_effect,lower,count） | [trace_bypass.md](trace_bypass.md) |
| S03 `iq_load` | `iq_load_confirm_flag`、`calibration_match_flag`（flag，0/1）、`sensitive_target_error`（code8，0..255）、`calibration_artifact_count`（count，非负整数） | `calibration_expected`：三态/来源/缺失原因齐全；可选 `expected` 文本；带 `value` 时须有非空/有效 `unit` | 事件优先级 `stimulus>settle>query>perturbation>restore>capability>reference`（仅 `arm!=none`）；每臂取 `±T` 内最近帧，优先双臂对齐且 4 列有效；B 加载确认=1、校验匹配=1；敏感靶误差变化≥0.5 code8 才显著（加载成功本身不算改善） | `iq_load_confirm_flag`（target,higher,flag）、`calibration_match_flag`（target,higher,flag）、`sensitive_target_error`（target,lower,code8）、`calibration_artifact_count`（side_effect,lower,count） | [trace_iq_load.md](trace_iq_load.md) |
| S04 `dummy` | `dummy_interface_flag`（flag，0/1；仅诊断/能力标记） | 无必需参考；若声明参考须满足通用合法规则 | 事件优先级 `capability>query>stimulus>settle>perturbation>restore>reference`（仅 `arm!=none`）；按时间窗取最近帧；`controlled_ab`/`hardware_evidence` 恒 `unverified`、`side_effect` 恒 `unmeasured`（无论格式/证据） | `dummy_interface_flag`（target,none,flag；仅诊断/能力标记） | [trace_dummy.md](trace_dummy.md) |
| S05 `day_night` | `day_night_switch_latency_ms`（ms，≥0）、`day_night_state_match_flag`（flag，0/1）、`day_night_chatter_count`（count，非负整数） | `day_night_scene`：三态/来源/缺失原因齐全；可选 `expected` 文本；带 `value` 时须有非空/有效 `unit` | 事件优先级 `perturbation>stimulus>restore>settle>query>capability>reference`（仅 `arm!=none`）；每臂取 `±T` 内最近帧，优先双臂对齐且 3 列有效；两臂 `state_match=0` 判 `unverified`（不算无变化）；B=0/A=1 判 `worse`；B=1 且延迟>1000ms 判 `unverified`；抖动 B>0 记 `cost` | `day_night_switch_latency_ms`（target,lower,ms）、`day_night_state_match_flag`（target,higher,flag）、`day_night_chatter_count`（side_effect,lower,count） | [trace_day_night.md](trace_day_night.md) |

输出指标方向/角色简写：`target,lower` = role=`target`、direction=`lower_is_better`；`higher` 同理；`none` 表示能力/执行标记。最小输出集见 [contract.md](contract.md) §13.5.1，完整阈值与原因码见各族文档。

### 4.2 各族不能证明什么（红线速查）

| 族 / token | 不能证明什么 / 关键红线 | 原文 |
|---|---|---|
| I07 `rgbir` | 不能证明真实 RGBIR 传感器、真实 IR 照明、硬件来源或画质收益；`controlled_ab` 恒 `unverified`。设备名/来源/场景/配置/`expected` 文本不参与能力判定；缺列不推导/不回退；`stable=yes` 或 `readback_ok=yes` 单独不能确认硬件；三列结构化 flag 必须整臂一致。 | [trace_rgbir.md](trace_rgbir.md) |
| A01 `ae_stats` | 不能证明真实 AE/ISP 硬件执行、RAW 内部处理或真机画质；只评估日志内 reported/observed luma 一致性与独立统计延迟/clip 的 A/B 差异；阈值是项目经验值。 | [trace_ae_stats.md](trace_ae_stats.md) |
| A02 `ae_control` | 不能证明真实 AE 控制闭环、寄存器或图像质量；只依据独立逐帧 `ae_control_luma` 与外部目标亮度；观测区域/参考同源对齐由实验设计保证；`stable=yes` 永不作为对齐/收敛/生效证明。 | [trace_ae_control.md](trace_ae_control.md) |
| A03 `ae_flicker` | 不能证明真实频闪根因、传感器/光源硬件效果或最终抗频闪画质；只评估独立观测列的频闪带/条纹/延迟/欠曝与外部频闪源参考；频闪带均值<4 会被拒绝，防止压暗骗幅度。 | [trace_ae_flicker.md](trace_ae_flicker.md) |
| A04 `ae_policy` | 不能证明 HDR/稳定器策略内部实现、真实高光恢复或画质；只评估独立主体/高光亮度与裁剪日志、目标亮度参考和事件对齐；后台策略真实执行不由日志字段认证。 | [trace_ae_policy.md](trace_ae_policy.md) |
| A05 `awb_stats` | 不能证明真实色准、AWB 算法/增益正确性或传感器标定；只依据外部灰卡/中性参考独立测量的逐帧色度误差、延迟、残留色偏；AWB 自估 CCT/增益/置信度/自报稳定位不参与判据。 | [trace_awb_stats.md](trace_awb_stats.md) |
| A06 `awb_control` | 不能证明 AWB 闭环/硬件实现或图像颜色质量；只依据逐帧独立 `awb_chroma_error` 序列推导 settle/均值/方向反转振荡；不采信自报振荡列或 `stable`；帧级只有一组参考状态。 | [trace_awb_control.md](trace_awb_control.md) |
| A07 `af_query` | 不能证明 AF 马达/VCM 硬件标定、真实对焦硬件或图像清晰度；只评估查询请求/响应时间、上报/马达位置日志及相对声明目标的位置锁 `±2 steps`；`stable=yes` 与真实位置冲突时反而暴露矛盾。 | [trace_af_query.md](trace_af_query.md) |
| A08 `af_window` | 不能证明 AF 窗口/滤波硬件实现或图像清晰度；只评估六个日志统计量、共享扰动事件相对时间与目标/窗口合法性；参考来源和采集真实性不在工具内验证。 | [trace_af_window.md](trace_af_window.md) |
| A09 `af_search` | 不能证明真实 AF 搜索策略、镜头/VCM 行为或图像清晰度；只评估 near/far 两相位事件、逐帧马达位置相对声明目标的末段锁定和 hunting/失锁计数；额外参考只有清单级状态，帧级不能分别表达缺失（B4）。 | [trace_af_search.md](trace_af_search.md) |
| S01 `init_gain` | 不能证明图像质量改善、真实初始化/版本/增益索引状态或设备 flash/寄存器行为；`controlled_ab` 恒 `unverified`，只作状态/执行证据；在 `device_record` 或非合成来源中版本/增益失配可导致硬件证据 `contradicted`（`synthetic_selfcheck` 的 CLI 恒 `unverified`），但不等于画质结论。 | [trace_init_gain.md](trace_init_gain.md) |
| S02 `bypass` | 旁路/恢复成功本身不算画质改善；不能证明真实旁路硬件或像素恢复；只按恢复误差/延迟相对基线计分，配合独立 `restore_reference`、执行证据与副作用。 | [trace_bypass.md](trace_bypass.md) |
| S03 `iq_load` | 加载成功/校验匹配本身不算改善；不能证明真实 IQ 二进制/标定加载、校验和正确、传感器标定或画质；只依据敏感靶误差日志变化与副作用，参考文件和真实设备行为不由工具验证。 | [trace_iq_load.md](trace_iq_load.md) |
| S04 `dummy` | 仅占位能力标记；不能证明任何真实设备接口行为、硬件执行或质量收益；`controlled_ab`/`hardware_evidence` 恒 `unverified`、`side_effect` 恒 `unmeasured`。 | [trace_dummy.md](trace_dummy.md) |
| S05 `day_night` | 模式/状态切换不等同于画质提升；不能证明低光传感器、IR-cut/滤光片硬件或真机成像；两臂都未达到目标状态（0/0）是 `unverified` 而不是无变化；抖动独立记 `cost`。 | [trace_day_night.md](trace_day_night.md) |

## 5. 四类报告字段与实用排错顺序

### 5.1 先分清四轴，不要只看一个词

`summary.txt` 始终分开报告：

- `log_format`：清单/CSV 结构、字段、来源/设备/场景一致性、逐臂时间顺序、事件引用、参考声明等格式与解析后一致性；`valid` / `invalid` / `unverified`。只有 `valid` 才调用族求值器；否则 `controlled_ab` 与 `hardware_evidence` 被强制 `unverified`、指标无效、副作用 `unmeasured`。
- `controlled_ab`：受控参考 A/B 效果（`improved` / `no_significant_change` / `worse` / `unverified`）；必须同时通过格式、事件相对时间对齐、必需独立参考、关键观测值、已测副作用、执行证据审计等门控，才可能输出非 `unverified`。I07/S01 恒 `unverified`，S04 恒 `unverified`。
- `hardware_evidence`：本地执行证据分类（`confirmed` / `not_confirmed` / `contradicted` / `unverified`）。CLI 最终报告中：`log_format != valid` 时所有模块统一 `unverified`（原因 `log_format_not_valid:<log_format_reason>`）；`log_format=valid` 且 `provenance=synthetic_selfcheck` 时，非 DUMMY 项恒 `unverified`（原因 `synthetic_selfcheck_hardware_evidence_unverified`），DUMMY 恒 `unverified`（原因 `capability_only_unverified`）；`device_record` 只是声明门槛，按模块/runner 审计可给 `confirmed`/`not_confirmed`/`contradicted`/`unverified`；其他非设备自定义来源在证据一致时保持 `unverified`，字段矛盾/未生效时可被 runner 审计升级为 `contradicted`/`not_confirmed`，永不 `confirmed`。`confirmed` 只表示声明与日志内 `config_requested/readback/applied` 与 `effective/readback_ok` 等字段相互一致，**不证明真实设备/传感器/寄存器/标定/来源/画质**；模块直调原因码（如 `synthetic_selfcheck_not_hardware_evidence`、`synthetic_selfcheck:cannot_confirm_hardware`、`provenance_not_device_record:...`）与 CLI 报告原因不同，脚本按 CLI 原因码核对；来源核验需要工具外的签名/采集链路/设备桥。
- `side_effect`：`unmeasured` / `clean` / `cost`。`side_effect=unmeasured` 时 `controlled_ab` 不能给出非 `unverified` 效果；目标改善但副作用 `cost` 会分开报告，不能合并成“全面改善”。

另外记住：`metrics.csv` 的某行 `valid=true` 只说明该指标计算有效，**不代表** `controlled_ab=improved`。例如事件超容差时（§5.3）三项指标仍可能 `valid=true`，但 `controlled_ab` 与 `hardware_evidence` 都因对齐门降为 `unverified`。最终结论以 `summary.txt` 的四轴和原因行为准。

### 5.2 排错顺序（从外到内）

1. **看退出码和是否写报告**
   - `2`：CLI 用法错误（检查 `trace --manifest <path> --out <dir>` 拼写/重复/缺值/未知选项/`--crop-frame`）。
   - `3`：输入/清单/CSV/IO/缺模块库/报告写入错误，**不写报告**。先看 stderr 行号：清单行号（坏键/缺键/非法枚举/重复/超长）、CSV 行号与列名（表头不匹配、列数不符、非有限值、非法 UTF-8/空行）、`cannot create output directory ... (parent must exist)`（先创建父目录）、缺模块库。
   - `4`：求值器硬错误/内部错误，不写报告；不是业务 `unverified`。
   - `0`：已写报告（哪怕结论是 `unverified`/`invalid`）；继续读 `summary.txt` 的原因行和 `metrics.csv`。
2. **`log_format != valid`**
   - `invalid`：按原因定位首个语义问题——`source`/`device`/`scene` 与清单不一致或为空；同臂 `time_ms` 回退或 `(arm, frame_index)` 重复；未知事件 id、事件 kind/time 与清单不一致、只有 kind/time 没有 id；行内 `config_*` 与清单臂配置冲突；参考声明自相矛盾；没有任何数据行。空行/表头/列数/非有限时间戳或事件时间等结构或类型错误会按解析错误处理（退出 `3`，不写报告）；空/非法观测单元格则按缺失处理（写报告，`log_format` 仍可能 `valid`，但 `controlled_ab` 会被阻断）。
   - `unverified`：常见于 `time_ms` 缺失导致时间顺序/对齐无法确认。
   - 修正数据后重跑；不要用补 0、复制前帧、改表头或拆行绕过。
3. **`log_format=valid` 但 `controlled_ab=unverified`**，按下列顺序查：
   1. **事件超容差/对齐失败**：原因类似 `alignment_unverified:event_time_out_of_tolerance:event=<id>:arm=<A|B>:line=<N>` 或 `no_event_time_aligned_A_B_pair_within_tolerance`。核对帧 `time_ms` 与事件 `time_ms` 的差是否超过 `sync_tolerance_ms`；有更晚事件时检查显式引用帧是否落在 `[event-T, next_event)`；A09 是否提供独立且不同时刻的 near/far 事件，A08 是否恰好一个共享扰动事件；A05/A06 是否有前后锚窗；A03 频闪源 `time_ms` 是否与事件对齐。帧号相同或 `stable=yes` 不能解决对齐问题；晚段帧若超出事件 `+T`，应补晚段锚点事件（如示例的 `settle_check`）或调整真实场景事件时间。
   2. **独立参考不可用**：查原因 `reference_unavailable:missing_reference:<name>`、`reference_not_present`/`reference_not_valid`/`reference_not_independent`/`reference_missing_reason`、`frame_reference_*`。检查 `[reference.<裸名>]` 是否存在（不要双前缀/空名/重复裸名）、三态是否均为 `yes`、`source` 是否非空、`missing_reason` 是否为空、`value`/`unit` 是否符合该族要求；逐帧四列是否为 `yes,yes,yes,` 且无缺失文本；A09 的 near/far 值是否按优先级正确提供。
   3. **缺观测/字段缺失/派生指标误填**：查 `missing_fields` 汇总、`critical_values_missing:*` 或模块原因 `missing_observation_column:<name>` / `missing_fields:arm=...:frame_index=...:<col>` / `short_sequence` / `insufficient_illumination_coverage`。核对 CSV 表头是否严格等于 22 核心列 + `[values]` 声明顺序、列数是否为 `22+N`、单位是否精确匹配、是否有空单元格/非有限值/负值/越界。**特别检查是否把输出指标名填成了输入列**：A02 要 `ae_control_luma` 而不是 `ae_settle_time_ms`；A06 只要 `awb_chroma_error` 而不是 `awb_settle_time_ms`/`awb_oscillation_count`；A01/A03/A04/A07/A08/A09 按 §4 给原始列。不要用 0、均值、插值或复制前帧补缺。
   4. **配置未生效/读回矛盾/执行证据不全**：原因类似 `execution_evidence_not_effective:effective_no:arm_b`、`effective_readback_evidence_required:*`、`execution_evidence_contradicted:*`、`missing_execution_evidence:*`。逐臂检查清单与**每一行**的 `config_requested`/`config_readback`/`config_applied` 是否为空、是否 `effective=no`、`readback_ok=no`、`unknown`，以及 `readback` 与 `applied`/`requested` 是否冲突。`effective=no` 或 `readback_ok=no` 会阻断 `controlled_ab`：`provenance=device_record`（或其他非合成自定义来源经 runner 审计）在 CLI 中报 `hardware_evidence=not_confirmed`，读回/生效矛盾报 `contradicted`，缺字段/未知报 `unverified`；`synthetic_selfcheck` 的 CLI 最终 `hardware_evidence` 恒 `unverified`（普通项原因 `synthetic_selfcheck_hardware_evidence_unverified`，DUMMY 原因 `capability_only_unverified`），不会因未生效升级为 `not_confirmed`/`contradicted`（模块直调可能先给出负向结论，但 CLI 最终报告会覆盖）。配置字符串兼容仅允许相等或清单配置后按分隔符细化，不能把不同取值写成兼容。
   5. **副作用未测**：`side_effect_not_measured` 或 `side_effect=unmeasured`。按族补齐副作用观测列与必要样本：如 A02/A04 需要 post 配对与振荡/裁剪观测；A06 需每臂 post ≥3 个有效样本才能算振荡；A07/A09 需全帧马达位置有效；A08 需漏能量统计；I07 需 `normal_mode_contamination_flag`；S04 天生 `unmeasured`。
   6. **族专用最小序列/阈值/状态规则**：A01/A02/A04 post 配对≥3 且 A02/A04 双臂各连续 2 对进入 `±8`；A03 post≥4 且覆盖≥2 周期、频闪带均值≥4；A05/A06 有 pre/post 锚且 post 样本数达标（A06 settle≥2、oscillation≥3）；A07 每臂有 query 事件对齐帧且位置锁在目标 `±2 steps`、`response>=request`；A08 唯一扰动事件、每臂 `[E,E+T]` 最早响应行有效且目标在窗内、A/B 窗口一致；A09 两相位帧、起始延迟、末段连续锁定；S05 两臂 `state_match=0` 是 `unverified` 不是无变化；I07 三 flag 整臂一致。阈值均为项目经验值，不是行业标准。
   7. **`controlled_ab=worse`/`no_significant_change`**：先确认没有门控失败；再对 `metrics.csv` 的 A/B/`delta` 与各族的阈值方向核对（例如 A02 需要 A/B 各连续 2 对在 `±8`，只降亮未进目标带会 `unverified`/`not_settled` 而不是改善）。
4. **`hardware_evidence` 与预期不同**
   - `synthetic_selfcheck`：CLI 最终报告恒 `unverified`：普通非 DUMMY 项原因 `synthetic_selfcheck_hardware_evidence_unverified`，S04 DUMMY 原因 `capability_only_unverified`（即使执行字段完整/矛盾也不升级）；`log_format != valid` 时所有模块（含 DUMMY）提前门控为 `unverified`、原因 `log_format_not_valid:<log_format_reason>`。
   - `device_record`：缺执行字段/未知 -> `unverified`；明确 `effective=no`/`readback_ok=no` -> `not_confirmed`；`readback` 与 `applied`/`requested` 冲突、`effective=yes && readback_ok=no` 等 -> `contradicted`；事件未对齐、硬字段缺失 -> `unverified`；I07 还需 `capability` 事件+B 对齐帧+结构化三 flag 有效且整臂一致。
   - 其他非设备来源（如 `vendor_custom`）：执行字段一致时保持 `unverified`（模块原因如 `non_device_provenance:<value>` 或 `provenance_not_device_record:<value>`），字段矛盾/未生效时可被 runner 审计升级为 `contradicted`/`not_confirmed`；永不 `confirmed`。模块直调可能先返回负向结论或模块级 synthetic 原因，CLI 最终报告以 runner 覆盖为准。
   - 即使得到 `confirmed`，也要按 §5.1 理解：它只表示声明和日志内执行字段一致，是**本地日志一致性**，不是真机/来源认证；不要用 `device` 字符串、`stable=yes`、`readback_ok=yes` 或 `provenance=device_record` 单字段自证硬件。
5. **`metrics.csv` 某指标 `valid=false`**
   - 看 `invalid_reason`（如 `missing_observation_column:*`、`missing_fields:*`、`target_metric_invalid:*`、`not_settled_within_log`、`settle_not_reached`、`not_converged`、`side_effect_unmeasured`、`log_format_not_valid`）。先修输入/证据门，不要改阈值或伪造 0 值；无效指标数值列按报告规则为空，不应被当作 0。

### 5.3 异常路径实测记录（均在 `build/verify-trace-input` 下的临时副本上进行）

以下都在 §2.4 A02 模板的临时副本上进行，仓库的 `docs/trace_example.*` 与其他输入未被修改；命令模式为 `.\build\dev\src\cli\isp_eval.exe trace --manifest <临时清单> --out <临时报告目录>`，均在 `build\verify-trace-input`（已忽略）下执行。结果可复现，用于说明常遇断点：

说明：模板声明为 `provenance=device_record`（`source`/`device` 为占位元数据）；未特别改 `provenance` 的负例均沿用该占位声明，因此 `not_confirmed`/`confirmed` 只反映该声明下的本地日志审计结果，不是真实设备记录或硬件验证；`synthetic_selfcheck` 的 CLI 硬件证据总是 `unverified`（普通项原因 `synthetic_selfcheck_hardware_evidence_unverified`），S04 DUMMY 为 `capability_only_unverified`。

| 临时副本改动 | 退出码 | `log_format` | `controlled_ab` / `hardware_evidence` 实际结果 | 解释 |
|---|---:|---|---|---|
| 把 1200 ms 的 B 帧显式事件引用改为 `light_step@1000`（下一事件为 `settle_check@1160`） | 0 | `valid` | `controlled_ab=unverified`（`alignment_unverified:event_time_out_of_tolerance:event=light_step:arm=B:line=17`）；`hardware_evidence=unverified`（同原因）；三项指标仍 `valid=true` | 显式事件引用越过下一事件窗口 `[900,1160)`；指标可算不等于受控结论可通过，对齐门阻断效果与硬件结论 |
| B 帧 `time_ms=1040` 的 `ae_control_luma` 留空 | 0 | `valid` | `controlled_ab=unverified`（`missing_fields:arm=B:frame_index=3:ae_control_luma`）；`hardware_evidence=confirmed`；`side_effect=unmeasured`；`missing_fields: ae_control_luma`；三项指标 `valid=false`，原因为该缺失字段 | 空观测被解析器记入 `missing_fields`，阻断受控对比与副作用；执行证据字段仍完整自洽，因此硬件证据轴独立保持 `confirmed`（仍只是本地一致性） |
| B 臂清单与所有 B 行 `effective` 改为 `no`（`readback_ok` 仍 `yes`，配置读回/生效均 `ae_control=on`；沿用模板 `provenance=device_record` 占位声明） | 0 | `valid` | `controlled_ab=unverified`（`execution_evidence_not_effective:effective_no:arm_b`）；`hardware_evidence=not_confirmed`（`execution_not_confirmed:effective_no:arm_b`）；`side_effect=unmeasured`；指标无效 | 回读正常但配置未生效：格式仍合法，受控对比被阻断；`not_confirmed` 来自模板声明的 `provenance=device_record`（占位元数据）。同一改动另在临时副本复验：`provenance=synthetic_selfcheck` 时 CLI 硬件轴固定 `unverified`（原因 `synthetic_selfcheck_hardware_evidence_unverified`，不升级为 `not_confirmed`）；`provenance=vendor_custom` 时 runner 审计报 `not_confirmed`（原因 `hardware_not_confirmed:arm_B effective=no`）；若 `readback` 与 `applied` 冲突会变为 `contradicted` |
| `[values]` 改为 `columns = ae_settle_time_ms`、`units = ms`，CSV 末列改名并填 120/40 | 0 | `valid` | `controlled_ab=unverified`（`missing_observation_column:ae_control_luma`）；`hardware_evidence=confirmed`；`side_effect=unmeasured`；三项指标 `valid=false` | 输出指标不是原始观测列：解析语法可通过，但模块因缺 `ae_control_luma` 拒绝并阻断受控结论 |
| 把同一模板 `provenance` 改为 `synthetic_selfcheck`（其余不变） | 0 | `valid` | `controlled_ab=improved`；`hardware_evidence=unverified`（`synthetic_selfcheck_hardware_evidence_unverified`）；`side_effect=clean`；指标有效 | 合成自检可验证受控规则，但硬件证据永远强制 `unverified`；不能把合成样本当真实设备记录 |
| 用坏 CSV 表头（`time_ms` 改为 `time_ms_bad`）的临时副本 | 3 | 无报告 | stderr 包含 `line 1: CSV header mismatch: expected the fixed 22 core columns in exact order, followed by the [values] columns declared in the manifest`；未生成 `summary.txt` | 结构与表头错误在解析阶段直接拒绝（退出 `3`，不写报告），不同于可解析语义问题（退出 `0` 写报告但 `log_format` 非 valid） |
| `--out` 指向不存在的嵌套父目录（如 `build\...\missing_parent\child` 而父目录不存在） | 3 | 无报告 | stderr 包含 `cannot create output directory ... (parent must exist)`；未生成报告 | 输出目录只创建一层；先创建父目录，或使用已存在的 `build\` 下路径 |

## 6. 输入自检清单与参考

接入真实设备日志前，建议按下面顺序自查：

- [ ] 清单 `[trace]` 的 `trace_schema=1`、`module` 为需要的 15 个 token 之一、`time_basis=relative_ms`、`sync_tolerance_ms`、`frames_csv` 相对安全路径齐全；`source/device/scene` 与 CSV 每行完全一致；`provenance` 如实填写。
- [ ] `[arm_a]`/`[arm_b]` 三项配置非空且与 CSV 每行兼容；`effective`/`readback_ok` 来自真实读回/生效记录，缺证据写 `unknown`/留空且不猜 `yes`。
- [ ] CSV 表头为固定 22 核心列 + 按 `[values]` 顺序追加的观测列，字段数 `22+N`；无空行/引号/字段内逗号；同臂 `time_ms` 非递减、`(arm, frame_index)` 唯一。
- [ ] `[values]` 是各族要求的**逐帧原始观测列**且单位精确；未把输出指标当输入；无非法值/越界/凭空补 0；缺失处留空并由 `missing_fields` 如实体现。
- [ ] 场景事件 id/kind/time/arm 与帧引用一致；时间轴为同一场景原点相对毫秒；核对 `±sync_tolerance_ms` 窗口、A/B 时间对齐和族专用窗口/最小序列（见 §4）。
- [ ] 必需独立参考使用裸名段名、三态均 `yes`、`source` 非空、`missing_reason` 为空，`value`/`unit`/`time_ms` 满足该族要求；帧级参考字段如实填写。
- [ ] 知道四轴含义：`log_format`（格式/解析一致性）、`controlled_ab`（受控参考效果）、`hardware_evidence`（本地执行证据：CLI 对 `synthetic_selfcheck` 普通项固定 `unverified`/`synthetic_selfcheck_hardware_evidence_unverified`，S04 DUMMY 固定 `unverified`/`capability_only_unverified`，`log_format!=valid` 统一 `log_format_not_valid:<reason>`；`device_record` 仅为声明门槛，`confirmed` 只表示声明和日志一致，不确认真实硬件；其他非合成来源可被 runner 审计给 `contradicted`/`not_confirmed`）、`side_effect`（代价）；不把 `stable`、设备名或单一字段当证明。
- [ ] 所有复验/临时输出放在被忽略的 `build/` 目录；不要修改示例输入或测试来“让结果通过”。

参考入口：

- 总览与快速命令：[../README.md](../README.md)
- 结果与复验汇总：[results.md](results.md)
- 完整 trace 契约：[contract.md](contract.md) §13（重点 §13.2 清单、§13.3 22 列与观测编码、§13.5 15 族、§13.8 保留限制）
- 解析/审核/报告实现：[trace_io.md](trace_io.md)
- 可复制短示例与重点语义：[trace_example.md](trace_example.md)
- 45 例合成生成器与期望矩阵：[synth_trace.md](synth_trace.md)；真实 CLI 负例覆盖：[qa_trace.md](qa_trace.md)
- 15 族原文：[trace_rgbir.md](trace_rgbir.md)、[trace_ae_stats.md](trace_ae_stats.md)、[trace_ae_control.md](trace_ae_control.md)、[trace_ae_flicker.md](trace_ae_flicker.md)、[trace_ae_policy.md](trace_ae_policy.md)、[trace_awb_stats.md](trace_awb_stats.md)、[trace_awb_control.md](trace_awb_control.md)、[trace_af_query.md](trace_af_query.md)、[trace_af_window.md](trace_af_window.md)、[trace_af_search.md](trace_af_search.md)、[trace_init_gain.md](trace_init_gain.md)、[trace_bypass.md](trace_bypass.md)、[trace_iq_load.md](trace_iq_load.md)、[trace_dummy.md](trace_dummy.md)、[trace_day_night.md](trace_day_night.md)

> 最终提醒：15 个日志族与 25 个图像模块合计 40 族覆盖，**不是 40 项实机画质或硬件验收**；仓库不提供真实设备/日志/SDK，本文示例不是真机记录，`provenance=device_record` 只是日志声明，真实硬件/来源核验超出纯文件工具范围。所有复验结果仅说明本地格式、解析与规则链路，不构成真实设备或硬件验收。
