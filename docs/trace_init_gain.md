# S01 初始化/版本/增益索引 trace 评估（`trace_init_gain`）

## 范围与边界

- 族：S01；token：`init_gain`；公共函数：`isp_eval_trace_eval_init_gain`；目标库：`isp_eval_trace_init_gain`。
- 独占路径：`src/trace_init_gain/**`、`tests/trace_init_gain/**`、本文件。
- 只做纯 C11、纯内存的设备状态/行为日志评估；不读 RAW、不驱动设备、不调用 SDK、不联网、不依赖真实硬件。解析 runner、清单/CSV 读取与报告写出属于 `isp_eval_trace_io`，不在本模块内。
- **控制/初始化状态不是画质提升**：`controlled_ab` 恒为 `unverified`（原因 `controlled_ab_not_applicable:init_gain_state_only`）。本模块只把状态量作为独立参考下的设备状态/执行证据，绝不输出画质改善。
- **合成日志不得作为硬件生效证据（模块直调与 CLI 最终输出区分）**：模块直调 `isp_eval_trace_eval_init_gain` 时，只有 `provenance = device_record` 才进入硬件执行证据判定；`synthetic_selfcheck` **在一切情况下**固定 `hardware_evidence=unverified`（模块直调原因 `synthetic_selfcheck_not_hardware_evidence`，包括执行字段缺失/矛盾/未生效时也不由模块升级为 `not_confirmed`/`contradicted`），其他非设备声明为 `unverified`（模块原因 `non_device_provenance:<value>`）。经 `isp_eval trace` CLI 运行时，`log_format=valid` 的 `synthetic_selfcheck` 由 runner 无条件强制 `hardware_evidence=unverified`，原因 `synthetic_selfcheck_hardware_evidence_unverified`；`log_format != valid` 时统一为 `unverified`、原因 `log_format_not_valid:<reason>`；其他自定义非设备来源可由 runner 审计在执行字段矛盾/未生效时升级为 `contradicted`/`not_confirmed`，一致时仍为 `unverified`（模块原因 `non_device_provenance:<value>`）；任何来源的 `confirmed` 都只表示声明与日志内执行字段/状态一致，不确认真实硬件或来源。合成/占位记录只能用于本地自检。
- 区分初始化（`init_ready_time_ms`）与版本/增益档位（`version_match_flag`、`gain_index_match_flag`），并独立记录非预期复位副作用（`unexpected_reset_count`）。

## 输入、观测列与独立参考

- 必需独立参考：`reference.expected_state`（也接受 `name = reference.expected_state` 或 `expected_state`）。必须 `present=yes && valid=yes && independent=yes`、`missing_reason` 为空且 `source` 非空；否则受影响结论为 `unverified`，保留具体原因（`missing_reference:expected_state`、`invalid_reference:...`、`non_independent_reference:...`、`reference_missing_reason:...`、`missing_reference_source:...`）。
- 必需观测列（`[values]`，名称必须与指标 id 一致、单位必须匹配；缺失列/空值/非法值/非有限值均不得补默认）：

| 指标 id | 角色 | 方向 | 单位 | 值域 |
|---|---|---|---|---|
| `init_ready_time_ms` | target | lower_is_better | `ms` | 有限且 ≥0 |
| `version_match_flag` | target | higher_is_better | `flag` | 仅 `0` 或 `1` |
| `gain_index_match_flag` | target | higher_is_better | `flag` | 仅 `0` 或 `1` |
| `unexpected_reset_count` | side_effect | lower_is_better | `count` | 有限非负整数 |

未声明对应观测列时指标无效（`missing_value_column:<id>`）；单位不符为 `unit_mismatch:...`；单元格缺失/非有限为 `missing_value:<id>:arm=A|B`；越界为 `invalid_value_domain:<id>:arm=A|B`；均逻辑格式仍可生效但结论 `unverified`、不通过。

## 事件相对时间对齐与帧选择

- 只用场景事件相对时间 `time_ms` 与 `sync_tolerance_ms` 对齐，不以帧号相同作为同步证明。`time_basis` 必须为 `relative_ms`。
- 事件优先级（同一优先级按清单顺序）：`stimulus`、`settle`、`query`、`capability`、`perturbation`、`restore`、`reference`。仅使用 `arm != none` 的事件。
- 对每个事件为 A/B 各自选择落入 `|frame.time_ms - event.time_ms| <= sync_tolerance_ms` 的最近帧（边界包含；等距优先较晚时间，再按文档顺序）；若帧带非空 `event_id`/`event_kind`，必须与该事件一致。优先选择 A/B 都对齐且所有必需观测列有效的事件；否则回退到第一组对齐帧并报告缺失量；若没有两臂对齐帧则指标无效且受控/硬件结论 `unverified`（`event_time_not_aligned:...`）。
- 选中帧的 `missing_fields` 非空、帧显式 `reference_present/valid/independent=no` 或 `reference_missing` 非空时不得通过：受控结论检查全部帧的 `missing_fields`（`missing_fields:...`），硬件证据检查选中帧。

## 日志格式（`log_format`）

`valid` 需要：`trace_schema=1`、`module=init_gain`、`trace_id/source/device/scene/provenance/frames_csv` 非空、`time_basis=relative_ms`、至少 1 个事件且事件 id 唯一/kind 合法/时间有效有限/arm 合法、参考声明合法（名称唯一、kind/source 语义、`present!=yes` 或 `valid!=yes` 时 `missing_reason` 必填、有 `value` 时单位必填且有限）、观测列声明合法（非空/唯一/不与 22 个核心列重名）、逐帧行完整：arm 为 A/B、`time_valid` 且时间有限、按文档顺序全局 `time_ms` 单调不减、`(arm,frame_index)` 唯一、source/device/scene 与清单一致、三态枚举合法、帧事件引用与清单事件一致、`config_requested/config_readback/config_applied` 与清单 A/B 元数据兼容（允许逐行细化，不允许冲突）、有效观测值必须有限。

任何不满足：`log_format=invalid`（原因带具体前缀），`controlled_ab=unverified`、`hardware_evidence=unverified`（模块直调原因 `log_format_invalid`；CLI 最终报告原因为 `log_format_not_valid:<reason>`），所有指标无效（`log_format_invalid`），副作用 `unmeasured`。逐行 `effective/readback_ok` 非 unknown 时优先于清单元数据；为空/unknown 时回退清单元数据。配置字符串兼容定义为相等或按 `; , | 空格 tab` 边界互为包含（例如 `mode=b` 与 `mode=b;extra=1` 兼容）。

## `hardware_evidence` 判定

仅当 `log_format=valid` 且依次满足：选中帧两臂对齐 → 全部 4 个必需指标有效 → 选中帧 `missing_fields` 为空 → 独立参考 `expected_state` 可用 → 选中帧未显式否定参考 → `provenance=device_record` → 两臂执行证据齐全一致，才进入状态验收；否则为 `unverified` 并写明原因。

执行证据（每臂，帧字段优先、空/unknown 回退清单元数据）：`config_requested/config_readback/config_applied` 非空且 `effective/readback_ok` 非 unknown；缺字段 `unverified`（`missing_execution_evidence:...`）；`effective=yes && readback_ok=no` 或 readback 与 applied 不兼容为 `contradicted`；applied 与 requested 不兼容为 `contradicted`；`effective=no` 为 `not_confirmed`（读出正常但未生效为 `readback_ok_but_not_effective:...`）；`readback_ok=no` 为 `not_confirmed`。两臂聚合优先级：`contradicted` > `not_confirmed` > `unverified`。

**直接 API 与 CLI 最终输出**：以上为模块直调 `isp_eval_trace_eval_init_gain` 的规则；CLI 最终报告（`isp_eval trace`，由 `trace_io` runner 写出）在 `log_format=valid` 且 `provenance=synthetic_selfcheck` 时无条件强制 `hardware_evidence=unverified`（原因 `synthetic_selfcheck_hardware_evidence_unverified`，不保留模块直调原因 `synthetic_selfcheck_not_hardware_evidence`）；`log_format!=valid` 时为 `unverified`、原因 `log_format_not_valid:<log_format_reason>`；`device_record` 按上述执行证据/状态验收与 runner 审计给 `confirmed`/`not_confirmed`/`contradicted`/`unverified`；其他非设备来源可由 runner 审计升级为 `contradicted`/`not_confirmed`，一致字段下保持 `unverified`（模块原因 `non_device_provenance:<value>`），永不 `confirmed`。即使 `device_record` 得到 `confirmed`，也只表示声明与日志内执行字段/状态一致，不确认真实硬件、寄存器/标定、采集来源或画质。

状态验收（只看 B 臂状态值，A 为基线对照；`init_ready_time_ms` 验收预算冻结为 **1000 ms**，≤1000 通过、>1000 超时）：

- B `version_match_flag != 1` → `hardware_evidence=contradicted`（`version_mismatch:arm_b`）。
- B `gain_index_match_flag != 1` → `contradicted`（`gain_index_mismatch:arm_b`）。
- B `unexpected_reset_count > 0` → `not_confirmed`（`unexpected_reset_count:...`）。
- B `init_ready_time_ms > 1000` → `not_confirmed`（`init_ready_timeout:<v>ms>1000ms`）。
- 否则 `confirmed`（`init_gain_execution_confirmed`）。

副作用：`unexpected_reset_count` 有效时，B=0 为 `clean`、B>0 为 `cost`；指标无效为 `unmeasured`（`not_measured:<reason>`）。

## 期望与证据示例

- 正例：`device_record`、独立期望状态、事件 1000 ms / 帧 1000 ms（容差 100 ms）、A/B 观测齐全、B 版本/增益索引=1、无复位、初始化 100 ms → `log_format=valid`、`controlled_ab=unverified`、`hardware_evidence=confirmed`、副作用 `clean`。
- 反例：B 读出/回读均为 `mode=b`、`readback_ok=yes` 但 `effective=no` → 日志格式仍有效，`hardware_evidence=not_confirmed`（`readback_ok_but_not_effective:arm_b`），不通过。
- 反例：B 增益索引=0 或版本=0 → `contradicted`；初始化 1000.001 ms → 超时 `not_confirmed`；`synthetic_selfcheck` → `hardware_evidence=unverified`（模块直调原因 `synthetic_selfcheck_not_hardware_evidence`；CLI 最终报告原因 `synthetic_selfcheck_hardware_evidence_unverified`）。

## 测试与未测项

- 测试：`tests/trace_init_gain/test_trace_init_gain.c`，CTest `trace_init_gain.analysis`；纯内存夹具覆盖正反例、初始化/档位/复位区分、1000 ms 边界与超时、读回正确但未生效、回读/生效/请求/应用矛盾、合成来源、缺/无效/非独立/有缺失原因/无来源参考、事件容差与错位、缺字段、缺观测列/空值/值域/单位错误、日志格式各类非法行。
- 未测/边界：本模块不解析真实文本清单/CSV，不验证日志来源声明真实性，不执行真实设备或 SDK，不生成 `summary.txt`/`metrics.csv`（由 `trace_io` 负责）；无真实板卡/固件样本，所有测试均为本地纯内存自检。
