# S02 旁路 trace 评估（`trace_bypass`）

## 范围与边界

- 族：S02；token：`bypass`；公共函数：`isp_eval_trace_eval_bypass`；目标库：`isp_eval_trace_bypass`。
- 独占路径：`src/trace_bypass/**`、`tests/trace_bypass/**`、本文件。
- 纯 C11 纯内存日志评估，不读 RAW、不驱动设备、不调用 SDK、不联网；解析 runner/报告属于 `trace_io`。
- **旁路成功本身不是画质提升**：`bypass_readback_confirm_flag` 只作执行/状态证据，不参与改善计分；`controlled_ab` 只在独立 `restore_reference`、恢复误差/恢复延迟观测、事件对齐、执行证据、副作用已测均满足时，按恢复误差/延迟相对基线臂的变化判定。
- **合成日志不得作为硬件生效证据（模块直调与 CLI 最终输出区分）**：模块直调 `isp_eval_trace_eval_bypass` 时，`provenance` 门禁先于执行证据：仅 `provenance=device_record` 进入硬件执行证据判定；`synthetic_selfcheck` 在一切情况下均为 `hardware_evidence=unverified`（模块直调原因 `synthetic_selfcheck_not_hardware_evidence`），其他非设备声明为 `unverified`（模块直调原因 `non_device_provenance:<value>`），即使执行字段矛盾或未生效也不由模块直调升级为 `contradicted`/`not_confirmed`。经 `isp_eval trace` CLI 运行时，`log_format=valid` 的 `synthetic_selfcheck` 由 runner 无条件强制 `hardware_evidence=unverified`（普通非 DUMMY CLI 原因 `synthetic_selfcheck_hardware_evidence_unverified`），`log_format != valid` 时统一为 `unverified`（原因 `log_format_not_valid:<reason>`）；`device_record` 的审计结果按执行证据保留/覆盖；其他自定义非设备来源（如 `vendor_custom`）可被 runner 审计升级为 `contradicted`/`not_confirmed`，一致时仍为 `unverified`（模块原因 `non_device_provenance:<value>`）。任何来源的 `confirmed` 都只表示声明与日志内执行字段一致，不确认真实硬件、传感器、寄存器/标定或来源真实性。

## 输入、观测列与独立参考

- 必需独立参考：`reference.restore_reference`（接受 `restore_reference` 或 `reference.restore_reference`），要求 `present=yes && valid=yes && independent=yes`、`missing_reason` 空、`source` 非空；否则对应结论 `unverified` 并给出 `missing_reference` / `invalid_reference` / `non_independent_reference` / `reference_missing_reason` / `missing_reference_source` 原因。
- 必需观测列（`[values]`，名称=指标 id、单位必须匹配）：

| 指标 id | 角色 | 方向 | 单位 | 值域 |
|---|---|---|---|---|
| `bypass_readback_confirm_flag` | target | higher_is_better | `flag` | 仅 `0`/`1` |
| `restore_error` | target | lower_is_better | `code8` | 有限且 0..255 |
| `restore_latency_ms` | target | lower_is_better | `ms` | 有限且 ≥0 |
| `bypass_artifact_count` | side_effect | lower_is_better | `count` | 有限非负整数 |

缺列/单位错/空值/越界分别使对应指标无效（`missing_value_column` / `unit_mismatch` / `missing_value` / `invalid_value_domain`），不得用 0 或默认值补齐。

## 对齐与日志格式

- 事件优先级：`restore`、`settle`、`perturbation`、`stimulus`、`query`、`capability`、`reference`；同优先级按清单顺序；仅 `arm != none`。按场景相对时间 `|frame.time_ms - event.time_ms| <= sync_tolerance_ms` 对齐（边界包含），选最近帧；帧非空 `event_id/event_kind` 必须匹配事件。优先选择两臂对齐且所有必需观测列有效的首事件。
- `log_format` 与 S 组公共规则一致：`trace_schema=1`、`module=bypass`、元数据非空、`time_basis=relative_ms`、至少一个合法事件、参考/观测列声明合法、逐帧 arm/time/单调性/唯一性/source/device/scene/三态/事件引用/与清单配置兼容/非有限观测检查；不合法则 `log_format=invalid`、其余两类结论 `unverified`（模块直调原因 `log_format_invalid`；CLI 最终报告原因为 `log_format_not_valid:<reason>`）、指标无效、副作用 `unmeasured`。
- 选中帧 `missing_fields` 非空：受控结论检查全部帧，硬件证据检查选中帧，均不得通过；帧显式参考否定或 `reference_missing` 非空同样阻断。

## 执行证据（两臂）

每臂 `config_requested/config_readback/config_applied` 非空且 `effective/readback_ok` 非 unknown（帧优先、空/unknown 回退清单元数据）。缺字段 `missing_execution_evidence`；`effective=yes && readback_ok=no`、readback 与 applied 不兼容、requested 与 applied 不兼容 → `contradicted`；`effective=no`（回读正常时 `readback_ok_but_not_effective`）、`readback_ok=no` → `not_confirmed`。**回读正确但未生效不得通过**：受控结论 `unverified`；`device_record` 的硬件结论为 `not_confirmed`，其他非合成自定义来源可由 CLI runner 审计得到 `not_confirmed`，`synthetic_selfcheck` 的 CLI 硬件结论固定 `unverified`（原因见上文来源边界）。配置兼容支持逐行细化（`mode=b` 与 `mode=b;extra=1`），但不允许冲突。

## 判定规则与冻结阈值

- 显著性阈值：`restore_error` 变化绝对值 ≥ **0.5 code8**、`restore_latency_ms` 变化绝对值 ≥ **1.0 ms** 才算显著。恢复延迟验收预算冻结为 **1000 ms**（≤1000 通过，>1000 超时）。
- `controlled_ab`：日志有效且两臂对齐、目标指标（bypass flag/restore_error/restore_latency）有效、副作用指标有效（否则 `side_effect_not_measured:...`）、独立参考可用、帧参考状态无否定、两臂执行证据 `ok` 后：
  - B `bypass_readback_confirm_flag != 1` → `unverified`（`bypass_readback_not_confirmed:arm_b`）。
  - B `restore_latency_ms > 1000` → `unverified`（`restore_latency_timeout:<v>ms>1000ms`）。
  - 否则计分：`restore_error` 降低 ≥0.5 加 1 分、升高 ≥0.5 减 1 分；`restore_latency_ms` 降低 ≥1.0 加 1 分、升高 ≥1.0 减 1 分。总分 >0 → `improved`（`restore_effect_improved`），<0 → `worse`（`restore_effect_worse`），=0 → `no_significant_change`（`restore_no_significant_change:bypass_activation_is_not_quality_gain`）。因此 bypass 确认标志从 0 变 1 本身不会产生 `improved`。
- `hardware_evidence`（模块直调）：日志有效、全部必需指标有效、选中帧无缺失字段、独立参考可用、帧参考无否定、`provenance=device_record`、两臂执行证据 `ok` 后：B bypass 确认标志 ≠1 → `not_confirmed`；B 恢复延迟 >1000 → `not_confirmed`；否则 `confirmed`（`bypass_execution_confirmed`）。执行证据矛盾 → `contradicted`；缺字段/未对齐/缺参考 → `unverified`；`synthetic_selfcheck` → `unverified`（模块直调原因 `synthetic_selfcheck_not_hardware_evidence`），其他非设备声明 → `unverified`（`non_device_provenance:<value>`）。CLI 最终报告在 `log_format=valid` 时对 `synthetic_selfcheck` 强制 `unverified`（`synthetic_selfcheck_hardware_evidence_unverified`），并保留/覆盖 `device_record` 审计结论；对非合成自定义来源可按 runner 审计升级为 `contradicted`/`not_confirmed`。`confirmed` 只表示声明与日志内执行字段一致，不确认真实硬件或来源。
- 读回与实际生效不符：`controlled_ab` 固定 `unverified`（执行证据不通过）；`hardware_evidence` 按来源区分：`device_record`（模块直调与 CLI）按公共契约 §13.1 区分矛盾（`readback_ok=no` 但 `effective=yes`、readback 与 applied 不兼容、requested 与 applied 不兼容 → `contradicted`）与明确未生效（`effective=no` → `not_confirmed`）；其他非合成自定义来源可由 CLI runner 审计升级为 `contradicted`/`not_confirmed`（模块直调先按 `non_device_provenance:<value>` 返回 `unverified`）；`synthetic_selfcheck` 的 CLI 最终报告一律 `unverified`（`synthetic_selfcheck_hardware_evidence_unverified`，格式无效时为 `log_format_not_valid:<reason>`），不会被升级为负向结论。所有来源都绝不把非 `device_record` 判为 `confirmed`；`device_record` 的 `confirmed` 也仅是本地声明/执行字段一致性，不是真实硬件或来源认证。
- 副作用：`bypass_artifact_count` 有效时 B=0 → `clean`，B>0 → `cost`（note `bypass_artifact_count=<b>`）；无效 → `unmeasured`。副作用为 `cost` 不掩盖目标结论，但报告独立显示代价，不构成“全面改善”。

## 测试与未测项

- 测试：`tests/trace_bypass/test_trace_bypass.c`，CTest `trace_bypass.analysis`；纯内存覆盖正反例、旁路成功但无恢复收益、恢复变差、副作用代价、恢复事件优先级、容差边界/错位、1000 ms 边界与超时、回读正确但未生效、回读/应用/请求矛盾、缺执行字段、缺参考、缺副作用列、缺字段、值域/单位错误、合成来源、日志格式错误。
- 未测/边界：无真实旁路硬件/固件日志、无真实画面恢复参考文件或设备闭环；不验证日志声明的物理真实性；解析/报告由 `trace_io` 负责。
