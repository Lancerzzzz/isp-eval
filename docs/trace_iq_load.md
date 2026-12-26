# S03 IQ/标定加载 trace 评估（`trace_iq_load`）

## 范围与边界

- 族：S03；token：`iq_load`；公共函数：`isp_eval_trace_eval_iq_load`；目标库：`isp_eval_trace_iq_load`。
- 独占路径：`src/trace_iq_load/**`、`tests/trace_iq_load/**`、本文件。
- 纯 C11 纯内存日志评估，不读 RAW、不驱动设备、不调用 SDK、不联网；解析 runner/报告属于 `trace_io`。
- **加载结果不等于应用/画质提升**：区分加载确认（`iq_load_confirm_flag`）、版本/校验和匹配（`calibration_match_flag`）、敏感靶实际误差（`sensitive_target_error`）与副作用（`calibration_artifact_count`）。加载成功与校验匹配本身不会让 `controlled_ab` 变成 `improved`，只有敏感靶误差相对基线显著下降且副作用已测才可判改善。
- **合成日志不得作为硬件生效证据**：仅 `provenance=device_record` 可确认硬件证据；`synthetic_selfcheck` 在一切情况下均为 `unverified`（`synthetic_selfcheck_not_hardware_evidence`，即使执行字段矛盾或未生效也不升级为 `contradicted`/`not_confirmed`）。

## 输入、观测列与独立参考

- 必需独立参考：`reference.calibration_expected`（接受 `calibration_expected` 或 `reference.calibration_expected`），需 `present=yes && valid=yes && independent=yes`、`missing_reason` 空、`source` 非空；否则对应结论 `unverified` 并保留 `missing_reference` / `invalid_reference` / `non_independent_reference` / `reference_missing_reason` / `missing_reference_source` 原因。
- 必需观测列：

| 指标 id | 角色 | 方向 | 单位 | 值域 |
|---|---|---|---|---|
| `iq_load_confirm_flag` | target | higher_is_better | `flag` | 仅 `0`/`1` |
| `calibration_match_flag` | target | higher_is_better | `flag` | 仅 `0`/`1` |
| `sensitive_target_error` | target | lower_is_better | `code8` | 有限且 0..255 |
| `calibration_artifact_count` | side_effect | lower_is_better | `count` | 有限非负整数 |

缺列/单位错/空值/越界分别使对应指标无效，不得补默认；非有限观测值使日志格式无效。

## 对齐与日志格式

- 事件优先级：`stimulus`、`settle`、`query`、`perturbation`、`restore`、`capability`、`reference`；同优先级按清单顺序；仅 `arm != none`。按场景相对时间 `|frame.time_ms - event.time_ms| <= sync_tolerance_ms` 对齐（边界包含），选最近帧；非空 `event_id/event_kind` 必须与事件一致。优先选择两臂对齐且所有必需观测有效的首个事件。
- `log_format` 执行与 S 组相同的 schema/元数据/time_basis/事件/参考/观测列/逐帧时间单调与唯一/来源设备场景一致/三态/事件引用/配置兼容/有限值检查；不合法时 `log_format=invalid`、`controlled_ab` 与 `hardware_evidence` 均 `unverified`（`log_format_invalid`）、指标无效、副作用 `unmeasured`。选中帧缺失字段或帧显式否定参考阻断通过。

## 执行证据（两臂）

每臂 `config_requested/config_readback/config_applied` 非空、`effective/readback_ok` 非 unknown（帧优先，空/unknown 回退清单元数据）。缺字段 `unverified`（`missing_execution_evidence`）；`effective=yes && readback_ok=no`、readback 与 applied 不兼容、requested 与 applied 不兼容为 `contradicted`；`effective=no` 为 `not_confirmed`（回读正常时为 `readback_ok_but_not_effective`）；`readback_ok=no` 为 `not_confirmed`。**回读正确但未生效不得通过**：受控结论 `unverified`，硬件结论 `not_confirmed`。

## 判定规则与冻结阈值

- 显著性阈值：`sensitive_target_error` 变化绝对值 ≥ **0.5 code8** 为显著改善/变差；`<0.5` 为无显著变化。本模块没有延迟指标，因此不设超时预算。
- `controlled_ab`：日志有效、两臂对齐、目标指标有效、副作用指标有效（否则 `side_effect_not_measured:...`）、独立参考可用、帧参考无否定、两臂执行证据 `ok` 后：
  - B `iq_load_confirm_flag != 1` → `unverified`（`iq_load_not_confirmed:arm_b`）。
  - B `calibration_match_flag != 1` → `unverified`（`calibration_mismatch:arm_b`）。
  - 否则按 `sensitive_target_error` 差值判定：`Δ ≤ -0.5` → `improved`（`sensitive_target_error_improved`）；`Δ ≥ +0.5` → `worse`（`sensitive_target_error_worse`）；否则 `no_significant_change`（`sensitive_target_no_significant_change:load_success_is_not_quality_gain`）。加载确认/校验匹配从 0 变 1 而敏感靶误差不变时不判改善。
- `hardware_evidence`：日志有效、全部必需指标有效、选中帧无缺失字段、独立参考可用、帧参考无否定、`provenance=device_record`、两臂执行证据 `ok` 后：B 加载确认 ≠1 → `not_confirmed`（`iq_load_not_confirmed:arm_b`）；B 校验匹配 ≠1 → `contradicted`（`calibration_mismatch:arm_b`）；否则 `confirmed`（`iq_load_execution_confirmed`）。执行证据矛盾 → `contradicted`；缺字段/未对齐/缺参考/合成来源 → `unverified`。
- 副作用：`calibration_artifact_count` 有效时 B=0 → `clean`，B>0 → `cost`（note `calibration_artifact_count=<b>`）；无效 → `unmeasured`。加载成功但存在伪影时硬件证据可成立但副作用独立标 `cost`，不得表述为无代价改善。
- 改善但有保护量代价：trace 固定 schema 无 `improved_with_cost` 枚举，本模块以 `controlled_ab=improved` 且 `side_effect_status=cost` 表示（如敏感靶误差显著下降但 `calibration_artifact_count>0`）；报告两轴分开显示，不得表述为无代价/全面改善；仅凭加载成功/校验匹配（无敏感靶收益）只能是 `no_significant_change` 或 `unverified`。

## 测试与未测项

- 测试：`tests/trace_iq_load/test_trace_iq_load.c`，CTest `trace_iq_load.analysis`；纯内存覆盖正反例、加载成功但无敏感靶收益、加载/校验标志失败、显著性 0.5 边界、code8 0/255 边界与越界、事件容差/错位、回读正确但未生效、effective/readback 矛盾、缺参考/缺字段/缺观测值、单位与值域错误、合成来源、日志格式错误。
- 未测/边界：无真实 IQ 二进制加载、校验和计算或设备闭环；不验证外部参考文件内容与声明的物理一致性；解析与报告输出由 `trace_io` 负责。
