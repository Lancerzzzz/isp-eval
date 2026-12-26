# A07 `af_query` AF 查询日志评估器冻结约定

本文档冻结 `src/trace_af_query` 中 `isp_eval_trace_eval_af_query` 的输入列、独立参考、事件对齐、指标定义、经验阈值、失败/缺证据语义与限制。实现位于 `src/trace_af_query/trace_af_query.c`，内存自测位于 `tests/trace_af_query/test_trace_af_query.c`，构建目标 `isp_eval_trace_af_query` / `isp_eval_test_trace_af_query`，CTest 名 `trace_af_query.analysis`。本模块只写入独占路径 `src/trace_af_query/**`、`tests/trace_af_query/**`、`docs/trace_af_query.md`。

> 所有阈值均为**项目内部经验值，不是行业标准或真机验收门限**。本模块是**纯 C11 日志评估器，不是 ISP/AF 驱动**：只读取 `isp_eval_trace_document`（trace schema 1）中的日志字段与观测列，不依赖 SDK/硬件、不读 RAW、不做 IO；`synthetic_selfcheck` 合成记录永远不能把 `hardware_evidence` 判为 `confirmed`。`stable=yes` 只是设备上报字段，绝不是实际合焦、对齐或执行证据。

---

## 1. 输入范围与前置条件

| 项 | 约定 |
|---|---|
| 入口 | `isp_eval_status isp_eval_trace_eval_af_query(const isp_eval_trace_document *document, isp_eval_trace_result *out, isp_eval_error *err)`，`result.module = ISP_EVAL_TRACE_MODULE_AF_QUERY`（token `af_query`） |
| API 误用 | `out == NULL` 或 `document == NULL` → `ISP_EVAL_ERR_INVALID_ARG`；内部指标追加失败 → `ISP_EVAL_ERR_INTERNAL`。其余可解析语义问题写报告并返回 `ISP_EVAL_OK`，结论必须保守（缺省 `unverified`/`unmeasured`） |
| 日志格式 | 复用 §13 公共层语义：`trace_schema=1`、`time_basis=relative_ms`、`trace_id/source/device/scene/provenance/frames_csv` 非空、A/B 臂必需配置非空、至少一个事件、事件/参考/观测列定义合法、帧 `source/device/scene` 与清单一致、`(arm, frame_index)` 唯一、每臂 `time_ms` 非降、事件引用与清单一致、帧配置与清单臂元数据不冲突；可解析违规 → `log_format=invalid`，此时 `controlled_ab`/`hardware_evidence` 必须 `unverified`、全部指标无效、副作用 `unmeasured` |
| 必需独立参考 | 名为 `af_target` 的 `reference.af_target`：`present=yes && valid=yes && independent=yes`、`source` 非空、`missing_reason` 为空、`has_value` 且有限、`unit="steps"`（目标真实马达位置/焦距距离目标步数）。缺失/`present=no`/`valid=no`/`independent=no`/非空 `missing_reason`/缺值/单位不符 → `controlled_ab=unverified`，全部指标无效且副作用 `unmeasured` |
| 必需事件 | 至少一个 `kind=query` 且 `arm` 适用于 A（`both` 或 `A`）的事件，以及至少一个适用于 B（`both` 或 `B`）的事件；事件 `time_ms` 有效有限。缺失 → `controlled_ab=unverified`（`missing_query_event:arm=...`） |
| 时间对齐 | 查询观测帧按**场景相对时间**与查询事件配对：`|frame.time_ms - event.time_ms| <= sync_tolerance_ms`；**禁止用帧号相同代替时间依据**（A/B 可用不同 `frame_index`，同帧号但时间窗外仍判未对齐）。每臂至少一帧落入容差窗，否则 `unaligned_query_frame` |
| 必需观测列 | `[values] columns` 必须声明且每行提供有效有限值（空单元格/`value_valid=false` 视为缺失并记录到 `missing_fields`）：`af_query_request_ms`（ms）、`af_query_response_ms`（ms）、`af_position_reported_steps`（steps）、`af_motor_position_steps`（steps）。缺列/缺值/非有限 → `controlled_ab=unverified`，全部指标无效、副作用 `unmeasured` |
| 缺失声明与帧参考 | 任一行 `missing_fields` 非空、`reference_missing` 非空，或 `reference_present/reference_valid/reference_independent` 任一不为 `yes`（`no` 或 `unknown` 均视为参考不可用） → `controlled_ab=unverified` |
| 时序检查 | 对每个对齐查询帧：`af_query_response_ms >= af_query_request_ms`（容差 `1e-9 ms`，`response < request` → `invalid_timing:response_before_request`）；查询延迟 = `response - request`；`stable` 不参与合焦判定 |

---

## 2. 指标总表（固定 3 项，ID / role / direction / unit 冻结）

| # | 指标 ID | role | direction | unit | 定义 |
|---|---|---|---|---|---|
| 1 | `af_query_latency_ms` | `target` | `lower_is_better` | `ms` | 每臂所有对齐查询帧的 `(response_ms - request_ms)` 算术平均 |
| 2 | `af_position_report_error` | `target` | `lower_is_better` | `steps` | 每臂所有对齐查询帧的 `|af_position_reported_steps - af_motor_position_steps|` 算术平均（查询上报位置相对独立马达位置日志的误差） |
| 3 | `af_unexpected_move_count` | `side_effect` | `lower_is_better` | `count` | 每臂全部帧序列中、未被场景扰动/激励/恢复事件或 `perturbation=yes` 合理解释的马达位置跳变次数（`|Δ| > 0.5 steps`） |

- 全部有效指标为有限 `double`；`delta = b - a` 由公共层/报告生成。
- 位置锁检查：每个对齐查询帧的 `af_motor_position_steps` 必须落在 `reference.af_target.value ± 2.0 steps` 内（经验锁容差），否则 `not_locked:...` → `controlled_ab=unverified`、全部指标无效；若该帧同时上报 `stable=yes`，原因写 `stable_flag_contradicted_by_actual_position:...`。`stable=yes` 不能替代真实位置锁证据，位置锁也不靠 `stable` 推断。

---

## 3. 副作用度量与代价

- `af_unexpected_move_count` 逐臂按 `time_ms` 非降序扫描该臂**全部帧**；每帧都必须有有效 `af_motor_position_steps`，缺失 → 副作用 `unmeasured`、指标无效、`controlled_ab=unverified`（`side_effect_unmeasured:...`）。
- 相邻同臂帧位置差 `> 0.5 steps` 记一次移动；若相邻帧任一 `perturbation=yes`，或清单存在 `kind=perturbation|stimulus|restore` 且 `arm` 适用于该臂、`time_ms` 落在相邻两帧时间闭区间内，则该移动视为场景扰动导致，不计数；否则计入意外移动。
- 副作用状态：度量有效时，`B` 臂计数 `> 0` → `side_effect_status = cost`，否则 `clean`；`side_effect_note` 写明 A/B 计数与阈值（`side_effect_cost:...` / `side_effect_clean:...`）。副作用未测 → `unmeasured`，`controlled_ab` 必须 `unverified`。

---

## 4. `controlled_ab` 判定（目标度量）

仅在 `log_format=valid`、参考可用、查询事件/时间对齐、必需列与值齐全、无缺失声明、位置锁满足、副作用已测时计算：

- 延迟阈值：`latency_tol = max(1.0 ms, 0.05 * |A_latency|)`；`B` 相对 `A` 下降达到阈值 → improved，上升达到阈值 → worse。
- 位置报告误差阈值：`position_tol = max(0.5 steps, 0.05 * |A_error|)`；方向同上（越低越好）。
- 合并规则（保守）：任一目标指标 `worse` → `controlled_ab = worse`；否则任一目标指标 `improved` → `improved`；否则 `no_significant_change`。A/B 完全相同 → 全部 delta=0、`no_significant_change`。
- `controlled_ab_reason` 写明 outcome、两项 delta 与阈值（`improved:...`/`no_significant_change:...`/`worse:...`），失败时写明具体原因（缺参考/未对齐/缺值/错时序/失锁/缺副作用等）。`side_effect_status` 独立报告，不合并进 `controlled_ab`。

---

## 5. `hardware_evidence` 判定（实际执行证据）

与 `controlled_ab` 独立，不因 `controlled_ab=improved` 自动确认：

1. `log_format != valid` → `unverified`（模块直调原因 `log_format_invalid:...`）。
2. 取两臂所有对齐查询帧作为执行证据帧；任一臂没有对齐执行帧 → `unverified`（`missing_execution_frames:arm=...`）。
3. 每臂每帧解析执行字段（帧字段非空优先，否则沿用清单 `[arm_a]`/`[arm_b]`）：`config_requested/config_readback/config_applied` 非空、`effective`/`readback_ok` 解析后非 `unknown`。
4. 矛盾优先判 `contradicted`：`effective=yes && readback_ok=no`；或 `config_readback != config_applied` 且 `effective=yes` 或 `readback_ok=yes`。
5. 明确未执行（无矛盾时）判 `not_confirmed`：`effective=no` 或 `readback_ok=no`。
6. 缺执行字段（无矛盾、无明确未执行）判 `unverified`：`effective=unknown` 或 `readback_ok=unknown` 或配置为空。
7. 仅当两臂全部对齐执行帧 `effective=yes`、`readback_ok=yes`、`config_readback == config_applied` 且非空，且清单 `provenance = device_record` 时 → `confirmed`；若 `provenance` 为 `synthetic_selfcheck` 或其他非 `device_record` 值 → `unverified`（模块直调原因 `provenance_not_device_record:<prov>:synthetic_or_non_device_cannot_confirm_hardware`；矛盾/未生效优先于该分支），**合成数据不得判硬件通过**。
8. 只写 `readback_ok=yes` 或 `stable=yes` 而无 `effective=yes`/一致配置读回不得 `confirmed`。

**直接 API 与 CLI 最终输出**：以上为模块直调 `isp_eval_trace_eval_af_query` 的顺序；执行证据状态先于 provenance 检查，因此模块直调遇到 `synthetic_selfcheck`/其他非 `device_record` 且执行字段矛盾或未生效时，可能先返回 `contradicted`/`not_confirmed`。CLI 最终报告（`isp_eval trace`）在 `log_format=valid` 且 `provenance=synthetic_selfcheck` 时由 runner 无条件覆盖为 `hardware_evidence=unverified`，原因 `synthetic_selfcheck_hardware_evidence_unverified`（即使模块直调为 `contradicted`/`not_confirmed`）；`log_format!=valid` 时为 `unverified`、原因 `log_format_not_valid:<log_format_reason>`；`device_record` 按上述执行证据/审计给 `confirmed`/`not_confirmed`/`contradicted`/`unverified`；其他非设备来源可由 runner 审计升级为 `contradicted`/`not_confirmed`，一致证据下保持模块 `unverified`/`provenance_not_device_record:...`，永不 `confirmed`。即使 `device_record` 得到 `confirmed`，也只表示声明与日志内执行字段一致，不确认真实硬件、采集来源或画质。

---

## 6. 失败语义与原因摘要

| 情形 | `log_format` | `controlled_ab` | `hardware_evidence` | 指标/副作用 |
|---|---|---|---|---|
| 可解析格式违规 | `invalid` | `unverified`（`log_format_invalid:...`） | `unverified`（`log_format_invalid:...`） | 全部无效 / `unmeasured` |
| 缺 `reference.af_target`、`present/valid/independent != yes`、非空 `missing_reason`、缺值、单位非 `steps` | `valid`（声明自洽时） | `unverified`（`missing_reference:af_target` / `reference_not_present:...` / `reference_not_valid:...` / `reference_not_independent:...` / `reference_declared_missing:...` / `reference_value_missing:...` / `reference_unit_mismatch:...`） | 按 §5 独立评估 | 全部无效 / `unmeasured` |
| 缺查询事件 / 时间窗外未对齐 / 帧号巧合但时间不齐 | `valid` | `unverified`（`missing_query_event:...` / `unaligned_query_frame:...`） | `unverified`（无对齐执行帧） | 全部无效 / `unmeasured` |
| 缺观测列/值、非空 `missing_fields`、帧参考缺失/无效 | `valid` | `unverified`（`missing_value_column:...` / `missing_value:...` / `missing_fields:...` / `frame_reference_*`） | 按 §5 独立评估 | 全部无效 / `unmeasured` |
| `response < request` | `valid` | `unverified`（`invalid_timing:response_before_request:...`） | 按 §5 独立评估 | 全部无效 / `unmeasured` |
| 实际位置未落目标锁容差或 `stable=yes` 与位置矛盾 | `valid` | `unverified`（`not_locked:...` / `stable_flag_contradicted_by_actual_position:...`） | 按 §5 独立评估 | 全部无效 / `unmeasured` |
| 副作用位置缺失 | `valid` | `unverified`（`side_effect_unmeasured:...`） | 按 §5 独立评估 | 目标指标有效、副作用指标无效/`unmeasured` |
| 参考声明自相矛盾（`present!=yes` 或 `valid!=yes` 却无 `missing_reason`；`has_value` 却无 `unit`；非有限值；事件/帧/列定义违规等） | `invalid` | `unverified` | `unverified` | 全部无效 / `unmeasured` |

注：本表为模块直调结果与原因码；经 `isp_eval trace` CLI 运行时，`log_format!=valid` 统一输出 `log_format_not_valid:<log_format_reason>`，`synthetic_selfcheck` 的 `hardware_evidence` 一律 `unverified`（原因 `synthetic_selfcheck_hardware_evidence_unverified`），`device_record`/其他非合成来源按 §5 执行证据与 runner 审计处理。

---

## 7. 短示例字段（仅格式说明，非真机记录）

```ini
[trace]
trace_schema = 1
module = af_query
trace_id = synthetic_af_query_example
source = synthetic_af_query/logs
device = example-af-fw
scene = target_query_plan
provenance = synthetic_selfcheck
time_basis = relative_ms
sync_tolerance_ms = 100
frames_csv = frames.csv

[event.query_after_target]
kind = query
time_ms = 1000
arm = both

[reference.af_target]
kind = af_target
present = yes
valid = yes
independent = yes
source = synthetic_reference/af_target_distance_2m
value = 100
unit = steps

[values]
columns = af_query_request_ms,af_query_response_ms,af_position_reported_steps,af_motor_position_steps
units = ms,ms,steps,steps
```

逐帧 CSV 在前 22 个固定核心列之后追加上述 4 列；A/B 对齐使用 `time_ms` 相对 `event.query_after_target.time_ms` 的 `sync_tolerance_ms` 窗口，不比较行号或 `frame_index`。

---

## 8. 测试、边界与限制

- 内存自测（`trace_af_query.analysis`，不依赖 IO）覆盖：正例 improved（合成数据 `hardware_evidence=unverified`）、同值无变化、worse、多帧均值、只改善位置报告误差、副作用 cost/clean、扰动事件合理解释移动、缺参考各状态、参考声明矛盾、缺查询事件、时间窗外/帧号巧合、容差 0/边界、缺列/缺值/`missing_fields`/帧参考缺失、`response<request`、`stable` 自证失败、位置失锁、硬件证据 confirmed/not_confirmed/contradicted/unverified（含合成 provenance 拒绝确认、仅 `readback_ok=yes`/`stable=yes` 不足、帧配置与清单冲突）、格式违规与空帧/API 误用边界。
- 限制：本模块只评估日志字段与独立参考的一致性及相对 A/B 统计差异；参考来源/生成方式、日志是否真实来自设备由清单 `provenance` 与外部采集流程保证，工具不能凭日志反推真实硬件/画质；`provenance=device_record` 仅表示记录声明来源，不能视为硬件验证；所有合成用例与内存夹具不代表真实 ISP/AF 闭环、寄存器或真机画质。
