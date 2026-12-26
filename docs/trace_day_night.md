# S05 日夜检测 trace 评估（`trace_day_night`）

## 范围与边界

- 族：S05；token：`day_night`；公共函数：`isp_eval_trace_eval_day_night`；目标库：`isp_eval_trace_day_night`。
- 独占路径：`src/trace_day_night/**`、`tests/trace_day_night/**`、本文件。
- 纯 C11 纯内存日志评估，不读 RAW、不驱动设备、不调用 SDK、不联网；解析 runner/报告属于 `trace_io`。
- **区分单次切换与来回跳变**：切换延迟与目标状态匹配相对独立 `day_night_scene` 场景参考评估，来回抖动单独由副作用指标 `day_night_chatter_count` 记录。模式切换日志或 `stable=yes` 本身不能自证执行或画质成功。
- **控制/模式状态不是画质提升**：本模块的 `controlled_ab` 只表示日夜状态响应/切换行为相对基线的受控变化，不表示图像质量改善；报告/文档不得将其表述为画质收益。
- **合成日志不得作为硬件生效证据（模块直调与 CLI 最终输出区分）**：模块直调 `isp_eval_trace_eval_day_night` 时，`provenance` 门禁先于执行证据：仅 `provenance=device_record` 进入硬件执行证据判定；`synthetic_selfcheck` 在一切情况下均为 `hardware_evidence=unverified`（模块直调原因 `synthetic_selfcheck_not_hardware_evidence`），其他非设备声明为 `unverified`（模块直调原因 `non_device_provenance:<value>`）。经 `isp_eval trace` CLI 运行时，`log_format=valid` 的 `synthetic_selfcheck` 由 runner 无条件强制 `hardware_evidence=unverified`（普通非 DUMMY CLI 原因 `synthetic_selfcheck_hardware_evidence_unverified`），`log_format != valid` 时统一为 `unverified`（原因 `log_format_not_valid:<reason>`）；`device_record` 的审计结果按执行证据保留/覆盖；其他自定义非设备来源可被 runner 审计升级为 `contradicted`/`not_confirmed`，一致时仍为 `unverified`（模块原因 `non_device_provenance:<value>`）。任何来源的 `confirmed` 都只表示声明与日志内执行字段一致，不确认真实硬件或来源。

## 输入、观测列与独立参考

- 必需独立参考：`reference.day_night_scene`（接受 `day_night_scene` 或 `reference.day_night_scene`），要求 `present=yes && valid=yes && independent=yes`、`missing_reason` 空、`source` 非空；否则对应结论 `unverified` 并保留 `missing_reference` / `invalid_reference` / `non_independent_reference` / `reference_missing_reason` / `missing_reference_source` 原因。
- 必需观测列：

| 指标 id | 角色 | 方向 | 单位 | 值域 |
|---|---|---|---|---|
| `day_night_switch_latency_ms` | target | lower_is_better | `ms` | 有限且 ≥0 |
| `day_night_state_match_flag` | target | higher_is_better | `flag` | 仅 `0`/`1` |
| `day_night_chatter_count` | side_effect | lower_is_better | `count` | 有限非负整数 |

缺列/单位错/空值/越界分别使对应指标无效，不得补默认；非有限观测值使日志格式无效。

## 对齐与日志格式

- 事件优先级：`perturbation`、`stimulus`、`restore`、`settle`、`query`、`capability`、`reference`；仅 `arm != none`；同优先级按清单顺序。按场景相对时间 `|frame.time_ms - event.time_ms| <= sync_tolerance_ms` 对齐（边界包含），选最近帧；帧非空 `event_id/event_kind` 必须匹配事件。优先选择两臂对齐且所有必需观测有效的首事件。
- `log_format` 执行与其他 trace 模块相同的 schema/元数据/time_basis/事件/参考/观测列/逐帧 arm/time 单调与唯一/来源设备场景一致/三态/事件引用/与清单配置兼容/有限观测值检查；不合法时 `log_format=invalid`、`controlled_ab` 与 `hardware_evidence` 均 `unverified`（模块直调原因 `log_format_invalid`；CLI 最终报告原因为 `log_format_not_valid:<reason>`）、指标无效、副作用 `unmeasured`。选中帧缺失字段、帧显式参考否定或 `reference_missing` 非空均阻断通过。

## 执行证据（两臂）

每臂 `config_requested/config_readback/config_applied` 非空且 `effective/readback_ok` 非 unknown（帧优先、空/unknown 回退清单元数据）。缺字段 `missing_execution_evidence`；`effective=yes && readback_ok=no`、readback 与 applied 不兼容、requested 与 applied 不兼容 → `contradicted`；`effective=no`（回读正常时为 `readback_ok_but_not_effective`）、`readback_ok=no` → `not_confirmed`。**回读正确但未生效不得通过**：受控结论 `unverified`；`device_record` 的硬件结论为 `not_confirmed`，其他非合成自定义来源可由 CLI runner 审计得到 `not_confirmed`，`synthetic_selfcheck` 的 CLI 硬件结论固定 `unverified`（原因见来源边界）。

## 判定规则与冻结阈值

- 显著性阈值：切换延迟变化绝对值 ≥ **1.0 ms** 为显著；状态匹配标志仅 0/1 变化计显著。切换延迟验收预算冻结为 **1000 ms**（≤1000 通过，>1000 超时）。
- `controlled_ab`：日志有效、两臂对齐、目标指标有效、副作用指标有效（否则 `side_effect_not_measured:...`）、独立参考可用、帧参考无否定、两臂执行证据 `ok` 后：
  - B 状态匹配=0 且 A=1 → `worse`（`day_night_target_state_lost`）；B=0 且 A=0 → `unverified`（`day_night_target_state_not_matched`，目标状态未达成，不判无变化/改善）。
  - B 状态匹配=1 且 B 延迟 >1000 ms → `unverified`（`day_night_switch_timeout:<v>ms>1000ms`，超时不得通过）。
  - 否则计分：B 状态匹配优于 A 加 1 分、劣于 A 减 1 分；B 延迟降低 ≥1.0 ms 加 1 分、升高 ≥1.0 ms 减 1 分。总分 >0 → `improved`（`day_night_switch_improved`），<0 → `worse`（`day_night_switch_worse`），=0 → `no_significant_change`（`day_night_switch_no_significant_change`）。
- `hardware_evidence`（模块直调）：日志有效、全部必需指标有效、选中帧无缺失字段、独立参考可用、帧参考无否定、`provenance=device_record`、两臂执行证据 `ok` 后：B 状态匹配 ≠1 → `contradicted`（`day_night_state_mismatch:arm_b`）；B 切换延迟 >1000 ms → `not_confirmed`（`day_night_switch_timeout:<v>ms>1000ms`）；否则 `confirmed`（`day_night_execution_confirmed`）。执行证据矛盾 → `contradicted`；缺字段/未对齐/缺参考 → `unverified`；`synthetic_selfcheck` → `unverified`（模块直调原因 `synthetic_selfcheck_not_hardware_evidence`），其他非设备声明 → `unverified`（`non_device_provenance:<value>`）。CLI 最终报告在 `log_format=valid` 时对 `synthetic_selfcheck` 强制 `unverified`（`synthetic_selfcheck_hardware_evidence_unverified`），并保留/覆盖 `device_record` 审计结论；对非合成自定义来源可按 runner 审计升级为 `contradicted`/`not_confirmed`。`confirmed` 只表示声明与日志内执行字段一致，不确认真实硬件或来源。
- 副作用：`day_night_chatter_count` 有效时 B=0 → `clean`，B>0 → `cost`（note `day_night_chatter_count=<b>`）；无效 → `unmeasured`。来回跳变即使切换 latency 更快也以独立 `cost` 报告，不构成“全面改善”。
- 改善但有保护量代价：trace 固定 schema 无 `improved_with_cost` 枚举，本模块以 `controlled_ab=improved` 且 `side_effect_status=cost` 表示（如切换更快/状态匹配但 `day_night_chatter_count>0`）；报告两轴分开显示，不得表述为无代价/全面改善。

## 测试与未测项

- 测试：`tests/trace_day_night/test_trace_day_night.c`，CTest `trace_day_night.analysis`；纯内存覆盖正反例、切换成功/失败/来回跳变代价、状态匹配丢失、1000 ms 边界与超时、0 ms 下界、读回正确但未生效、effective/readback 矛盾、缺参考/缺观测值/缺字段、事件容差/错位、值域/单位错误、合成来源、参考名称前缀别名、日志格式错误。
- 未测/边界：无真实日夜传感器、明暗渐变场景、红外灯/切换硬件或设备闭环；不解析真实文本日志/不写报告（由 `trace_io` 负责）；所有测试均为本地纯内存自检。
