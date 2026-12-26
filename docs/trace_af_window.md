# A08 `af_window` AF 窗口/滤波统计日志评估器冻结约定

本文档冻结 `src/trace_af_window` 中 `isp_eval_trace_eval_af_window` 的输入列、独立参考、扰动事件对齐、窗口校验、指标定义、经验阈值、失败/缺证据语义与限制。实现位于 `src/trace_af_window/trace_af_window.c`，内存自测位于 `tests/trace_af_window/test_trace_af_window.c`，构建目标 `isp_eval_trace_af_window` / `isp_eval_test_trace_af_window`，CTest 名 `trace_af_window.analysis`。本模块只写入独占路径 `src/trace_af_window/**`、`tests/trace_af_window/**`、`docs/trace_af_window.md`。

> 所有阈值均为**项目内部经验值，不是行业标准或真机验收门限**。本模块是**纯 C11 日志评估器，不是 ISP/AF 驱动**：只读取 `isp_eval_trace_document`（trace schema 1），不依赖 SDK/硬件、不读 RAW、不做 IO；`synthetic_selfcheck` 合成记录永远不能把 `hardware_evidence` 判为 `confirmed`。`stable=yes`、帧号相同或行号接近都不能证明时间对齐、正确窗口或效果提升。

---

## 1. 输入范围与前置条件

| 项 | 约定 |
|---|---|
| 入口 | `isp_eval_status isp_eval_trace_eval_af_window(const isp_eval_trace_document *document, isp_eval_trace_result *out, isp_eval_error *err)`，`result.module = ISP_EVAL_TRACE_MODULE_AF_WINDOW`（token `af_window`） |
| API 误用 | `out == NULL` 或 `document == NULL` → `ISP_EVAL_ERR_INVALID_ARG`；内部指标追加失败 → `ISP_EVAL_ERR_INTERNAL`。其余可解析语义问题写报告并返回 `ISP_EVAL_OK`，结论保守 |
| 日志格式 | §13 公共语义：`trace_schema=1`、`time_basis=relative_ms`、必需元数据非空、A/B 臂必需配置非空、至少一个事件、事件/参考/观测列定义合法、帧 `source/device/scene` 与清单一致、`(arm, frame_index)` 唯一且每臂 `time_ms` 非降、事件引用一致、帧配置/状态与清单臂元数据不冲突；可解析违规 → `log_format=invalid`，此时 `controlled_ab`/`hardware_evidence` 必须 `unverified`、全部指标无效、副作用 `unmeasured` |
| 必需独立参考 | 名为 `af_target` 的 `reference.af_target`：`present=yes && valid=yes && independent=yes`、`source` 非空、`missing_reason` 为空、`has_value` 且有限、`unit="steps"`（独立目标距离对应的目标马达位置步数）。缺失/无效/非独立/缺值/单位不符 → `controlled_ab=unverified`，全部指标无效、副作用 `unmeasured` |
| 必需扰动事件 | 清单必须恰好有一个 `kind=perturbation` 或 `kind=stimulus`、`arm=both` 的事件，其 `time_ms` 有效有限；缺失 → `missing_perturbation_event:...`，多个 → `ambiguous_perturbation_event:count=...`；均使 `controlled_ab=unverified` |
| 时间对齐 | 每臂响应统计行取该臂在扰动事件相对时间窗 `[event.time_ms, event.time_ms + sync_tolerance_ms]` 内**最早**的一帧（`time_valid` 且时间有限）；**禁止以帧号或行号相同代替时间依据**。窗外（含事件前旧统计行）不用于响应指标；任一侧无窗内帧 → `unaligned_window_row:arm=...`，`controlled_ab=unverified` |
| 必需观测列 | `[values] columns` 必须声明，响应行必须提供有效有限值（空单元格/`value_valid=false` 视为缺失并记入 `missing_fields`）：`af_window_start_steps`（steps）、`af_window_end_steps`（steps）、`af_window_in_peak`（ratio/响应峰值，窗内）、`af_window_total_peak`（ratio/响应峰值，总峰值）、`af_window_out_energy`（ratio/能量，窗外泄漏）、`af_window_total_energy`（ratio/能量，总能量）。缺列/缺值/非有限 → `controlled_ab=unverified`，全部指标无效、副作用 `unmeasured` |
| 窗口校验（错窗口） | 每侧响应行必须满足 `end_steps - start_steps > 1e-9`（否则 `invalid_window_config:start_ge_end:...`）；独立参考目标位置必须落在配置窗口内：`start_steps - 1e-9 <= target_steps <= end_steps + 1e-9`，否则 `wrong_window:target_outside_window:arm=...`；A/B 窗口边界必须一致（容差 `1e-9 steps`），否则 `window_config_mismatch:...`。任一失败 → `controlled_ab=unverified`，全部指标无效 |
| 统计值校验 | 响应行要求 `in_peak >= 0`、`total_peak > 1e-9`、`in_peak <= total_peak + 1e-9`、`out_energy >= 0`、`total_energy > 1e-9`、`out_energy <= total_energy + 1e-9`；否则 `invalid_window_stats:...` → `controlled_ab=unverified` |
| 缺失声明与帧参考 | 任一行 `missing_fields` 非空、`reference_missing` 非空，或帧 `reference_present/reference_valid/reference_independent` 任一不为 `yes`（`no` 或 `unknown` 均视为参考不可用） → `controlled_ab=unverified` |

---

## 2. 指标总表（固定 3 项，ID / role / direction / unit 冻结）

| # | 指标 ID | role | direction | unit | 定义 |
|---|---|---|---|---|---|
| 1 | `af_window_peak_ratio` | `target` | `higher_is_better` | `ratio` | 每臂响应统计行 `af_window_in_peak / af_window_total_peak`，限制在 `[0,1]` |
| 2 | `af_window_latency_ms` | `target` | `lower_is_better` | `ms` | 每臂响应统计行 `frame.time_ms - event.time_ms`（扰动事件到窗内统计行的相对时间差） |
| 3 | `af_window_leak_ratio` | `side_effect` | `lower_is_better` | `ratio` | 每臂响应统计行 `af_window_out_energy / af_window_total_energy`，限制在 `[0,1]` |

- 全部有效指标为有限 `double`；`delta = b - a` 由公共层/报告生成。
- 响应行使用每臂窗内最早帧：事件前或窗外的旧统计行被忽略；如果最早窗内行缺值，不会跳到更晚行掩盖缺失，而是按缺证据 `unverified`。

---

## 3. 副作用度量与代价

- `af_window_leak_ratio` 与目标指标来自同一响应统计行；缺行/缺值/窗口或统计无效时副作用 `unmeasured`、`controlled_ab=unverified`。
- 漏能量代价阈值：`leak_tol = max(0.02, 0.05 * |A_leak|)`；`B_leak - A_leak >= leak_tol` → `side_effect_status = cost`，否则 `clean`；`side_effect_note` 写明 A/B 值与 delta/阈值（`side_effect_cost:...` / `side_effect_clean:...`）。A=B 漏能量相同 → `clean`。
- 副作用状态独立于 `controlled_ab` 报告，不合并为单一 verdict。

---

## 4. `controlled_ab` 判定（目标度量）

仅在 `log_format=valid`、参考可用、恰有一个共享扰动事件、必需列与值齐全、响应行时间对齐、窗口正确且 A/B 一致、统计值合法、无缺失声明、副作用已测时计算：

- 峰值比阈值（越高越好）：`peak_tol = max(0.02, 0.05 * |A_peak|)`；`B_peak - A_peak >= peak_tol` → improved，反向达到阈值 → worse。
- 延迟阈值（越低越好）：`latency_tol = max(1.0 ms, 0.05 * |A_latency|)`；`B_latency - A_latency >= latency_tol` → worse，反向达到阈值 → improved。
- 合并规则（保守）：任一目标指标 `worse` → `controlled_ab = worse`；否则任一目标指标 `improved` → `improved`；否则 `no_significant_change`。A/B 完全相同 → delta=0、`no_significant_change`。
- `controlled_ab_reason` 写明 outcome、两项 delta 与阈值（`improved:...`/`no_significant_change:...`/`worse:...`），失败时写明具体原因（缺参考/缺事件/未对齐/错窗口/窗口不一致/统计非法/缺值/缺副作用等）。`stable=yes` 不参与计算，自报 stable 不能把无变化或错误窗口变成 improved。

---

## 5. `hardware_evidence` 判定（实际执行证据）

与 `controlled_ab` 独立，不因 `controlled_ab=improved` 自动确认：

1. `log_format != valid` → `unverified`（模块直调原因 `log_format_invalid:...`）。
2. 必须存在唯一共享扰动事件（`perturbation|stimulus`、`arm=both`）；缺失/多个 → `unverified`（`missing_perturbation_event:...` / `ambiguous_perturbation_event:...`）。
3. 两臂各取窗内最早响应统计行作为执行证据帧；任一臂缺失 → `unverified`（`missing_execution_frames:arm=...`）。
4. 每帧解析执行字段（帧字段非空优先，否则沿用清单 `[arm_a]`/`[arm_b]`）：`config_requested/config_readback/config_applied` 非空、`effective`/`readback_ok` 非 `unknown`。
5. 矛盾优先判 `contradicted`：`effective=yes && readback_ok=no`；或 `config_readback != config_applied` 且 `effective=yes` 或 `readback_ok=yes`。
6. 明确未执行（无矛盾时）判 `not_confirmed`：`effective=no` 或 `readback_ok=no`。
7. 缺执行字段判 `unverified`：`effective=unknown` 或 `readback_ok=unknown` 或配置为空。
8. 仅当两臂执行证据帧 `effective=yes`、`readback_ok=yes`、`config_readback == config_applied` 且非空，且清单 `provenance = device_record` → `confirmed`；`synthetic_selfcheck` 或其他非 `device_record` → `unverified`（模块直调原因 `provenance_not_device_record:<prov>:synthetic_or_non_device_cannot_confirm_hardware`；矛盾/未生效优先于该分支）。只写 `readback_ok=yes` 或 `stable=yes` 不足以 `confirmed`。

**直接 API 与 CLI 最终输出**：以上为模块直调 `isp_eval_trace_eval_af_window` 的顺序；执行证据状态先于 provenance 检查，因此模块直调遇到 `synthetic_selfcheck`/其他非 `device_record` 且执行字段矛盾或未生效时，可能先返回 `contradicted`/`not_confirmed`。CLI 最终报告（`isp_eval trace`）在 `log_format=valid` 且 `provenance=synthetic_selfcheck` 时由 runner 无条件覆盖为 `hardware_evidence=unverified`，原因 `synthetic_selfcheck_hardware_evidence_unverified`（即使模块直调为 `contradicted`/`not_confirmed`）；`log_format!=valid` 时为 `unverified`、原因 `log_format_not_valid:<log_format_reason>`；`device_record` 按上述执行证据/审计给 `confirmed`/`not_confirmed`/`contradicted`/`unverified`；其他非设备来源可由 runner 审计升级为 `contradicted`/`not_confirmed`，一致证据下保持模块 `unverified`/`provenance_not_device_record:...`，永不 `confirmed`。即使 `device_record` 得到 `confirmed`，也只表示声明与日志内执行字段一致，不确认真实硬件、采集来源或画质。

---

## 6. 失败语义与原因摘要

| 情形 | `log_format` | `controlled_ab` | `hardware_evidence` | 指标/副作用 |
|---|---|---|---|---|
| 可解析格式违规 | `invalid` | `unverified`（`log_format_invalid:...`） | `unverified`（`log_format_invalid:...`） | 全部无效 / `unmeasured` |
| 缺参考/无效/非独立/非空 `missing_reason`/缺值/单位非 `steps` | `valid`（声明自洽时） | `unverified`（`missing_reference:af_target` / `reference_not_present:...` / `reference_not_valid:...` / `reference_not_independent:...` / `reference_declared_missing:...` / `reference_value_missing:...` / `reference_unit_mismatch:...`） | 按 §5 独立评估 | 全部无效 / `unmeasured` |
| 缺扰动事件/多个扰动事件 | `valid` | `unverified`（`missing_perturbation_event:...` / `ambiguous_perturbation_event:...`） | `unverified`（同上原因） | 全部无效 / `unmeasured` |
| 响应行在时间窗外/帧号巧合但时间不齐 | `valid` | `unverified`（`unaligned_window_row:arm=...`） | `unverified`（`missing_execution_frames:...`） | 全部无效 / `unmeasured` |
| 缺观测列/值、帧参考缺失、非空 `missing_fields` | `valid` | `unverified`（`missing_value_column:...` / `missing_value:...` / `frame_reference_*` / `missing_fields:...`） | 按 §5 独立评估 | 全部无效 / `unmeasured` |
| 窗口错（目标不在窗内/`start>=end`/A/B 窗口不同） | `valid` | `unverified`（`wrong_window:...` / `invalid_window_config:...` / `window_config_mismatch:...`） | 按 §5 独立评估 | 全部无效 / `unmeasured` |
| 统计值非法（总峰/总能量非正、窗外能量或窗内峰越界、负值） | `valid` | `unverified`（`invalid_window_stats:...`） | 按 §5 独立评估 | 全部无效 / `unmeasured` |
| 参考声明自相矛盾或事件/帧/列定义违规 | `invalid` | `unverified` | `unverified` | 全部无效 / `unmeasured` |

注：本表为模块直调结果与原因码；经 `isp_eval trace` CLI 运行时，`log_format!=valid` 统一输出 `log_format_not_valid:<log_format_reason>`，`synthetic_selfcheck` 的 `hardware_evidence` 一律 `unverified`（原因 `synthetic_selfcheck_hardware_evidence_unverified`），`device_record`/其他非合成来源按 §5 执行证据与 runner 审计处理。

---

## 7. 短示例字段（仅格式说明，非真机记录）

```ini
[trace]
trace_schema = 1
module = af_window
trace_id = synthetic_af_window_example
source = synthetic_af_window/logs
device = example-af-fw
scene = target_disturb_window
provenance = synthetic_selfcheck
time_basis = relative_ms
sync_tolerance_ms = 100
frames_csv = frames.csv

[event.disturb]
kind = perturbation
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
expected = target_distance=2m;window_ref

[values]
columns = af_window_start_steps,af_window_end_steps,af_window_in_peak,af_window_total_peak,af_window_out_energy,af_window_total_energy
units = steps,steps,ratio,ratio,ratio,ratio
```

逐帧 CSV 在前 22 个固定核心列之后追加上述 6 列；响应统计行按 `time_ms` 落入 `[disturb.time_ms, disturb.time_ms + sync_tolerance_ms]` 选取，不按行号或 `frame_index` 对齐。

---

## 8. 测试、边界与限制

- 内存自测（`trace_af_window.analysis`，不依赖 IO）覆盖：正例 improved（合成数据 `hardware_evidence=unverified`）、事件前旧行忽略、同值无变化、worse、漏能量副作用 cost/clean、目标出窗错窗口、`start>=end`、A/B 窗口不一致、各类非法统计、缺参考各状态与声明矛盾、缺/多扰动事件、时间窗外/帧号巧合、容差 0 与边界、缺列/缺值/`missing_fields`/帧参考缺失、`stable` 自证失败、硬件证据 confirmed/not_confirmed/contradicted/unverified（合成 provenance 拒绝确认、仅 `readback_ok=yes`/`stable=yes` 不足、帧配置冲突）、格式违规与空帧/API 误用边界。
- 限制：本模块只评估日志中的窗口配置/滤波统计与独立目标参考、扰动事件相对时间的一致性及 A/B 差异；参考来源/生成方式、日志是否真实来自设备由清单 `provenance` 与外部采集流程保证，工具不能凭日志反推真实硬件/画质；`provenance=device_record` 仅表示记录声明来源，不能视为硬件验证；所有合成用例与内存夹具不代表真实 ISP/AF 闭环、窗口硬件实现或真机画质。
