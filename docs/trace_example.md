# trace 固定 v1 示例：按真实原始观测列生成（不是输出指标）

`docs/trace_example.ini` 与 `docs/trace_example_frames.csv` 是 `trace_schema = 1` 的短格式示例，示范**设备日志应提供的原始逐帧观测**：A02 `ae_control` 的 `[values] columns = ae_control_luma`（code8），而不是把分析器输出指标 `ae_settle_time_ms`、`ae_luma_error`、`ae_oscillation_count` 填进输入。后三者由 `isp_eval_trace_eval_ae_control` 从逐帧 `ae_control_luma` 计算并写入 `metrics.csv`。逐帧 CSV 表头严格为固定 22 个核心列（`ISP_EVAL_TRACE_CSV_HEADER`）加清单 `[values]` 声明的扩展观测列；本示例为 22 + 1 = 23 列，核心字段、单位、三态、参考缺失和 `missing_fields` 编码见 `docs/contract.md` §13.3。

- 示例显式 `provenance = synthetic_selfcheck`，**只是字段/观测列格式示例，不是实际设备/日志记录，不是硬件执行认证，不证明真实效果**。按 §13.5.2 它含扰动事件 `light_step@1000ms`、晚段帧引用 `settle_check@1160ms`（均在各自事件 ±100ms 容差内，满足 `trace_io` 事件引用检查）、`reference.target_luma=128 code8`、每臂 8 帧（2 帧前 + 6 对 post）、双臂在 post 内连续 2 对进入目标带 `abs(luma-128)<=8`。真实 CLI `isp_eval trace --manifest docs/trace_example.ini --out <dir>` 已验证：`log_format=valid`、`controlled_ab=improved`（settle 120→40 ms、luma error 11.833→6.667）、`side_effect=clean`、`hardware_evidence=unverified`（合成来源），`metrics.csv` 3 项指标全部有效。
- 事件与帧都用场景相对时间 `time_ms`；不能仅凭 A/B 帧号相同证明同步。`stable=unknown` 只作输入，绝不作为对齐、收敛或硬件证明。

## A06 `awb_control`：必须给逐帧独立误差序列

输入只声明 `[values] columns = awb_chroma_error`、`units = code8`（每帧外部灰卡/中性参考测得的色度误差，有限≥0）。**不要写** `awb_settle_time_ms` 或 `awb_oscillation_count` 列，也不要填每臂平均值；分析器自行做 settle 与抖动判定：

```ini
[event.light_change]
kind = perturbation
time_ms = 1000
arm = both
[event.settle_check]
kind = settle
time_ms = 1600
arm = both
[reference.neutral_target]
kind = neutral_target
present = yes
valid = yes
independent = yes
source = device_logs/neutral_gray_reference
missing_reason =
[values]
columns = awb_chroma_error
units = code8
```

```text
# 仅列名/样例片段，省略 22 核心列；每行必须给真实逐帧 awb_chroma_error
time_ms,arm,awb_chroma_error
920,A,38
960,A,34
1000,A,28
1040,A,20
1080,A,12
1120,A,6
1160,A,2
1200,A,2
1040,B,18
1080,B,10
1120,B,4
1160,B,2
1200,B,2
```

- 每臂换光事件前锚窗 `[E-T,E]` 与后锚窗 `[E,E+T]` 各至少 1 帧；事后测量窗 `[E,E+5000]`（被下一个严格晚于 E 的 `perturbation|stimulus|restore` 事件截断）内每臂至少 3 个有效样本（settle 至少 2 个总样本；oscillation 至少 3 个）。
- settle：取最后一次 `>3.0 code8` 之后首个 `<=3.0 code8` 样本的时间（此后至窗末不得再超限；始终无候选则 `settle_not_reached:arm=<A|B>`）；oscillation：相邻样本 `|Δ|>=0.5 code8` 的方向反转次数，由独立序列推导，不采信自报振荡列或 `stable`。

## A09 `af_search`：必须有两个独立 near/far 相位事件

清单必须有独立 `near_target` 与 `far_target` 事件（都 `kind=perturbation|stimulus`、`arm=both`、时间不同），不能只用一个 `near_far_target_switch` 事件或把两相位写在同一个事件 id 里；输入只声明 `[values] columns = af_motor_position_steps`、`units = steps`，不要写 `af_focus_time_ms`/`af_focus_error`/`af_hunting_count` 输出指标：

```ini
[event.near_target]
kind = perturbation
time_ms = 1000
arm = both
[event.far_target]
kind = perturbation
time_ms = 3000
arm = both
[reference.af_target]
kind = af_target
present = yes
valid = yes
independent = yes
source = device_logs/near_far_target_reference
expected = near_steps=100;far_steps=400
value = 650
unit = steps
missing_reason =
[values]
columns = af_motor_position_steps
units = steps
```

- 近/远靶目标也可用两个额外参考 `[reference.af_target_near]`（value=100, unit=steps）与 `[reference.af_target_far]`（value=400, unit=steps）表达；公共 API 与当前 `trace_io` 均支持多参考及保留 `expected` 原文，已修复参考名裸名解析与相位窗口，45 例真实 CLI 已验证 A09 双相位（`near_target`/`far_target`）与参考消费。保留限制：帧级只有一组 `reference_*` 字段，无法逐帧分别标记 `af_target_near`/`af_target_far` 各自缺失状态（见契约 §13.8 保留限制），额外参考状态只在清单级检查。
- 每个相位窗内每臂至少 1 帧，最早相位帧距离相位事件≤`sync_tolerance_ms`；相位末尾必须连续锁定在各自目标 `±2.0 steps` 内（末段首帧为收敛帧），且该臂全部帧都需 `af_motor_position_steps` 有效（用于 hunting/失锁副作用）。

## S05 `day_night`：两臂都未达目标不算无变化

`[values] columns = day_night_switch_latency_ms,day_night_state_match_flag,day_night_chatter_count`，单位 `ms,flag,count`；参考 `[reference.day_night_scene]` 为独立场景参考。规则要点：

- A/B 的 `day_night_state_match_flag` 均为 `0` 时，`controlled_ab` 必须是 `unverified`（`day_night_target_state_not_matched`），**不得判 `no_significant_change`**（没有达到目标状态就不是“可比的无变化”）。
- B 状态匹配=1、A=0 且延迟不超 1000ms 可 `improved`；B=0、A=1 判 `worse`；B 匹配=1 但延迟>1000ms 判 `unverified`（`day_night_switch_timeout`）；状态均匹配时按状态变化与延迟变化（阈值 1.0ms）计分；抖动/来回跳变由 `day_night_chatter_count` 独立报 `cost`，不能用 `stable=yes` 掩盖。

## I07 `rgbir`：整臂 flag 必须一致

`[values] columns = ir_capability_flag,ir_illumination_readback_flag,normal_mode_contamination_flag`，单位全为 `flag`；每列取值仅 0/1，且**同一臂的所有有效帧必须一致**。不要在同一 run 里让 B 臂 `normal_mode_contamination_flag` 前段 0、后段 1（会被判 `inconsistent_flag_values:<col>:arm=<A|B>` 并使对应指标无效/副作用 `unmeasured`）；需要表达不同阶段时拆分为独立用例。已移除自由文本推断与缺列回退：设备名、来源、场景、`config_*`、`description`、`reference.expected` 文本只作追溯元数据，不参与 RGBIR/Bayer/IR 能力判定；硬件确认必须同时具备三列结构化观测有效且整臂一致、独立 `reference.hardware_spec`（present/valid/independent=yes、source 非空、missing_reason 空；可选结构化 `value` 仅 `unit=flag` 时解释）、`capability` 事件且 B 帧按相对时间对齐、执行证据齐全及 `provenance=device_record`。`controlled_ab` 恒 `unverified`，合成来源 `hardware_evidence` 恒 `unverified`；即使 `device_record` 也仅为日志声明证据，不验证硬件来源或实际执行。

## 当前状态与限制

- **当前状态（v0.7.0）**：15 族分析器、`tools/synth_trace`、`trace_io` 与独立 QA `qa_trace` 已全部合入；参考裸名解析与相位窗口、结构化 RGBIR、独立 QA 原始观测列适配均已完成。真实 CLI 45 日志场景全部符合冻结矩阵（45/45）、QA 340 负例全部通过、旧 77 图像场景与 161 旧负例无回归；干净 CTest 273/273、0 skipped、零告警；所有 synthetic_selfcheck 报告 `hardware_evidence=unverified`，`controlled_ab` 与 `side_effect` 分列。
- **实际使用命令**：`powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -Clean` 后，`.\\build\\dev\\src\\cli\\isp_eval.exe --version` 应显示 `isp-eval 0.7.0+git.<commit> (contract 1)`；`.\\build\\dev\\src\\cli\\isp_eval.exe trace --manifest docs\\trace_example.ini --out build\\trace_example_out` 可运行本示例；图像示例用 `.\\build\\dev\\src\\cli\\isp_eval.exe run --manifest <manifest.ini> --out <dir>`（可先用 5 个生成器生成 77 图像 + 45 日志夹具）。
- **接入真实数据与能力边界**：图像端用 `run` 接入用户自行准备的同源同场景同帧范围 OFF/ON 输出（NV12/PPM，v0.4 模块附独立目标参考；`provenance=real_device`/`synthetic_selfcheck` 按 schema 1 声明），仓库不内置真实数据；日志端用 `trace` 接入设备日志/逐帧 CSV（`provenance=device_record`）与独立参考/事件，仅验证日志一致性与证据门。25 个图像模块是输出域文件级评估，15 个日志族是本地日志证据评估，**不是 40 项实机画质/硬件验收**；`provenance=device_record` 只是日志声明，不能验证真实硬件来源、寄存器/标定或设备闭环；`S04 dummy` 仅占位能力标记（`controlled_ab`/`hardware_evidence` 恒 `unverified`、`side_effect=unmeasured`）；帧级多参考限制见契约 §13.8；全部示例/后续日志只作本地格式说明或合成/日志自检，不代表真实 ISP、RAW 内部或真机画质；v0.6.0 已通过集成与独立 QA 验收（273/273），验收范围仅限本仓库文件/日志证据自检。
