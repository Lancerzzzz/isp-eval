# S04 DUMMY trace 评估（`trace_dummy`）

## 范围与边界

- 族：S04；token：`dummy`；公共函数：`isp_eval_trace_eval_dummy`；目标库：`isp_eval_trace_dummy`。
- 独占路径：`src/trace_dummy/**`、`tests/trace_dummy/**`、本文件。
- 纯 C11 纯内存日志评估，不读 RAW、不驱动设备、不调用 SDK、不联网；解析 runner/报告属于 `trace_io`。
- **DUMMY 仅能力/接口标记且未验证**：只有一个诊断指标 `dummy_interface_flag`，没有必需参考，也没有画质副作用指标；不得产生任何质量收益。
- **`controlled_ab` 与 `hardware_evidence` 恒为 `unverified`**：模块直调 `isp_eval_trace_eval_dummy` 在一切情况下（包括日志格式无效、缺接口日志、合成或设备来源）均为 `unverified`，原因固定 `capability_only_unverified`，`side_effect=unmeasured`、note 为 `not_applicable:capability_only_no_quality_side_effect`。CLI 最终报告（`isp_eval trace`，由 `trace_io` runner 写出）在 `log_format=valid` 时保持同样结论与原因 `capability_only_unverified`（普通非 DUMMY 的合成自检在 CLI 用 `synthetic_selfcheck_hardware_evidence_unverified`，DUMMY 不使用该原因）；当 `log_format!=valid` 时 runner 在调用求值器前提前门控，`controlled_ab` 与 `hardware_evidence` 为 `unverified`、原因 `log_format_not_valid:<log_format_reason>`（覆盖模块直调原因），`side_effect=unmeasured`、note `not_measured`。
- 合成日志与设备记录一样都不能把 DUMMY 提升为执行/质量证据；即使 `device_record` 或 `provenance` 字段存在，`hardware_evidence` 也不 `confirmed`，且 `confirmed` 在任何族都只表示声明与日志内执行字段一致，不确认真实硬件。

## 指标与观测列

| 指标 id | 角色 | 方向 | 单位 | 值域 |
|---|---|---|---|---|
| `dummy_interface_flag` | target（仅诊断/能力标记） | none | `flag` | 仅 `0` 或 `1` |

- 观测列名必须为 `dummy_interface_flag`、单位必须为 `flag`；缺列 `missing_value_column:dummy_interface_flag`、单位错 `unit_mismatch:...`、空值 `missing_value:...`、非 0/1 `invalid_value_domain:...` 均使指标无效，仍不改变两类结论固定为 `capability_only_unverified`。
- 非有限观测值使 `log_format=invalid`，指标无效（`log_format_invalid`），两类结论仍为 `unverified`（模块直调原因 `capability_only_unverified`；CLI 最终报告由 `log_format_not_valid:<reason>` 覆盖原因，结论仍 `unverified`）。

## 对齐与日志格式

- 事件优先级：`capability`、`query`、`stimulus`、`settle`、`perturbation`、`restore`、`reference`；仅 `arm != none`。按场景相对时间 `|frame.time_ms - event.time_ms| <= sync_tolerance_ms` 对齐（边界包含），选最近帧；非空 `event_id/event_kind` 必须匹配事件。优先选择两臂对齐且观测值有效的首事件；没有对齐帧/没有接口日志时指标无效，但两类结论本来就恒 `unverified`。
- `log_format` 执行与其他 trace 模块相同的公共检查：`trace_schema=1`、`module=dummy`、元数据非空、`time_basis=relative_ms`、至少一个合法事件、参考/观测列声明合法、逐帧 arm/time 单调与唯一/来源设备场景一致/三态/事件引用/与清单配置兼容/有限观测值。由于 DUMMY 无必需参考，缺失参考不是错误；但若声明了参考，其合法性仍按统一规则检查。
- 选中帧 `missing_fields` 非空不会产生通过结论（结论恒 `unverified`），但不伪造能力成功。

## 期望与证据示例

- 任意有效或无效日志（模块直调）：`log_format` 按格式校验给出 `valid`/`invalid`，`controlled_ab=unverified`（`capability_only_unverified`），`hardware_evidence=unverified`（`capability_only_unverified`），`side_effect=unmeasured`。CLI 最终报告在 `log_format=valid` 时同上（原因 `capability_only_unverified`）；`log_format!=valid`（含 `invalid`/`unverified`）时 `controlled_ab`/`hardware_evidence` 原因改为 `log_format_not_valid:<log_format_reason>`，`side_effect=unmeasured`（note `not_measured`）。
- 接口日志 `dummy_interface_flag` A=0/B=1 或 A=1/B=1：指标如实记录 A/B 观测值，但绝不输出 `improved` 或 `confirmed`。
- 缺接口观测列/空值：指标无效并写明原因；仍不输出任何通过或质量收益。

## 测试与未测项

- 测试：`tests/trace_dummy/test_trace_dummy.c`，CTest `trace_dummy.analysis`；纯内存覆盖正反例（flag 0/1、同值、设备/合成来源）、指标 schema、缺接口列/空值/错误单位/越界、容差边界与错位、缺字段、空帧、日志格式错误下模块直调仍固定 `capability_only_unverified`（CLI 的 `log_format!=valid` 早退原因见上）。
- 未测/边界：DUMMY 不实现任何真实 ISP 接口或设备行为，不解析真实文本日志，不验证硬件是否实际支持该接口；解析/报告由 `trace_io` 负责。
