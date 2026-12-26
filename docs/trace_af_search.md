# A09 `af_search` AF 搜索/跟踪日志评估器冻结约定

本文档冻结 `src/trace_af_search` 中 `isp_eval_trace_eval_af_search` 的近/远靶参考编码、事件相位对齐、收敛判据、指标定义、经验阈值、搜索/失锁代价与失败语义。实现位于 `src/trace_af_search/trace_af_search.c`，内存自测位于 `tests/trace_af_search/test_trace_af_search.c`，构建目标 `isp_eval_trace_af_search` / `isp_eval_test_trace_af_search`，CTest 名 `trace_af_search.analysis`。本模块只写入独占路径 `src/trace_af_search/**`、`tests/trace_af_search/**`、`docs/trace_af_search.md`。

> 所有阈值均为**项目内部经验值，不是行业标准或真机验收门限**。本模块是**纯 C11 日志评估器，不是 ISP/AF 驱动**：只读取 `isp_eval_trace_document`（trace schema 1），不依赖 SDK/硬件、不读 RAW、不做 IO；`synthetic_selfcheck` 合成记录永远不能把 `hardware_evidence` 判为 `confirmed`。自报 `stable=yes`、拉风箱后恰好停在目标附近或帧号相同都不能自证合焦成功。

---

## 1. 输入范围与前置条件

| 项 | 约定 |
|---|---|
| 入口 | `isp_eval_status isp_eval_trace_eval_af_search(const isp_eval_trace_document *document, isp_eval_trace_result *out, isp_eval_error *err)`，`result.module = ISP_EVAL_TRACE_MODULE_AF_SEARCH`（token `af_search`） |
| API 误用 | `out == NULL` 或 `document == NULL` → `ISP_EVAL_ERR_INVALID_ARG`；内部指标追加失败 → `ISP_EVAL_ERR_INTERNAL`。其余可解析语义问题写报告并返回 `ISP_EVAL_OK`，结论保守 |
| 日志格式 | §13 公共语义：`trace_schema=1`、`time_basis=relative_ms`、必需元数据非空、A/B 臂必需配置非空、至少一个事件、事件/参考/观测列定义合法、帧 `source/device/scene` 与清单一致、`(arm, frame_index)` 唯一且每臂 `time_ms` 非降、事件引用一致、帧配置/状态与清单臂元数据不冲突；可解析违规 → `log_format=invalid`，此时 `controlled_ab`/`hardware_evidence` 必须 `unverified`、全部指标无效、副作用 `unmeasured` |
| 必需独立参考 | 名为 `af_target` 的 `reference.af_target`：`present=yes && valid=yes && independent=yes`、`source` 非空、`missing_reason` 为空。近/远靶目标位置按以下优先级解析（单位 steps，必须有限且互不相同）：**①** `expected` 文本包含 `near_steps=<n>;far_steps=<n>`（亦接受 `near=<n>;far=<n>`、`,`/空格分隔、大小写不敏感）；**②** `expected` 只给一个键且 `reference.af_target` 自身带 `value` + `unit="steps"` 时，用自身 `value` 补另一侧；**③** `expected` 未含任何近/远键时，使用额外独立参考 `reference.af_target_near` 与 `reference.af_target_far`（各自 `present/valid/independent=yes`、`source` 非空、`missing_reason` 为空、`value` 有限、`unit="steps"`）；若只提供一个额外参考且 `reference.af_target` 自身带 `value` + `unit="steps"`，用自身 `value` 补另一侧。`expected` 只给一个键且无可用自身值 → `invalid_near_far_reference:expected_partial_near_far_keys`；近/远缺项且无可用额外参考/自身值 → `missing_near_far_reference:...`；近/远相等 → `invalid_near_far_reference:identical_near_far_steps`；参考或额外参考缺失/无效/非独立/缺值/单位不符 → `controlled_ab=unverified`，全部指标无效、副作用 `unmeasured` |
| 相位事件 | 清单必须各恰有一个 `kind=perturbation` 或 `kind=stimulus`、`arm=both` 的事件，其 `id` 不区分大小写包含 `near` / `far`（规范 id 例 `near_target`、`far_target`）；`id` 同时含 `near` 与 `far` → `ambiguous_near_far_event`；缺/多 → `missing_near_far_event` / `ambiguous_near_far_events`；两事件 `time_ms` 相同（`<=1e-9 ms`）→ `invalid_timing:near_far_events_same_time`。任一失败 → `controlled_ab=unverified`（副作用 `unmeasured`） |
| 相位窗口与对齐 | 每个相位事件定义相位窗：较早事件为 `[early.time_ms, late.time_ms)`，较晚事件为 `[late.time_ms, +∞)`（允许 near→far 或 far→near 任一先后顺序）。每臂每相位至少一帧，且最早相位帧相对相位事件延迟必须 `<= sync_tolerance_ms`（`time_valid` 且 `time_ms` 有限），否则 `missing_phase_frames:arm=...:phase=...` / `unaligned_phase_start:arm=...:phase=...` → `controlled_ab=unverified`；**禁止用帧号/行号代替事件相对时间** |
| 必需观测列 | `[values] columns` 必须声明 `af_motor_position_steps`（steps）；相位窗内每帧及该臂全部帧（副作用度量）都必须提供有效有限值；缺列/缺值/非有限 → 对应指标无效、`controlled_ab=unverified`（相位缺值 → 全部指标无效且副作用 `unmeasured`；仅非相位帧缺值 → 目标指标可有效但副作用 `unmeasured` 且 `controlled_ab=unverified`） |
| 收敛判据 | 相位内按时间顺序扫描该臂马达位置：`|position - phase_target| <= 2.0 steps` 为锁定；**收敛帧** = 相位末尾连续锁定段的起始帧（即从该帧到相位结束每帧都在锁定容差内；若最后一段不在锁容差内则 `not_converged`）。相位焦点时间 = `收敛帧.time_ms - phase_event.time_ms`；相位残差 = `|相位末帧位置 - phase_target|`。任一臂任一相位未收敛 → `not_converged:arm=...:phase=...`，全部指标无效、副作用 `unmeasured`、`controlled_ab=unverified` |
| 缺失声明与帧参考 | 任一行 `missing_fields` 非空、`reference_missing` 非空，或帧 `reference_present/reference_valid/reference_independent` 任一不为 `yes`（`no` 或 `unknown` 均视为参考不可用） → `controlled_ab=unverified` |

---

## 2. 指标总表（固定 3 项，ID / role / direction / unit 冻结）

| # | 指标 ID | role | direction | unit | 定义 |
|---|---|---|---|---|---|
| 1 | `af_focus_time_ms` | `target` | `lower_is_better` | `ms` | 每臂取近靶/远靶两个相位焦点时间的**最大值**（最坏相位收敛时间） |
| 2 | `af_focus_error` | `target` | `lower_is_better` | `steps` | 每臂取近靶/远靶两个相位末帧残差 `|position - phase_target|` 的**最大值** |
| 3 | `af_hunting_count` | `side_effect` | `lower_is_better` | `count` | 每臂在两个相位窗内累计：马达位置相邻有效差 `|Δ| > 0.5 steps` 的方向反转次数 + 已入锁后离开锁容差（`|Δtarget| > 2.0 steps`）的失锁事件次数（同一相位内每次入锁后再失锁计 1 次） |

- 全部有效指标为有限 `double`；`delta = b - a` 由公共层/报告生成。
- 方向反转仅在同一相位内统计，不把相位切换（近靶→远靶）的正常移动误计为拉风箱；相位边界后的搜索振荡与失锁仍计入副作用。

---

## 3. 副作用度量与代价

- `af_hunting_count` 需要该臂**全部帧**的 `af_motor_position_steps` 有效且有限；任一帧缺失 → 副作用指标无效、`side_effect_status=unmeasured`、`controlled_ab=unverified`（`side_effect_unmeasured:...`），目标指标在相位收敛齐全时仍可有效。
- 相位内方向反转与失锁事件按 §2 计数；`B` 臂计数 `> 0` → `side_effect_status=cost`，`= 0` → `clean`；`side_effect_note` 写明 A/B 计数与移动阈值（`side_effect_cost:...` / `side_effect_clean:...`）。
- `stable=yes` 不参与收敛判定、不减少 hunting 计数、不把失锁/振荡判为 clean；拉风箱与失锁代价必须如实保留。

---

## 4. `controlled_ab` 判定（目标度量）

仅在 `log_format=valid`、近/远靶参考与相位事件有效、相位窗对齐、观测列/值齐全、每臂每相位收敛、无缺失声明、副作用已测时计算：

- 焦点时间阈值（越低越好）：`time_tol = max(5.0 ms, 0.05 * |A_focus_time|)`；`B - A >= time_tol` → worse，反向达到阈值 → improved。
- 焦点误差阈值（越低越好）：`error_tol = max(0.5 steps, 0.05 * |A_focus_error|)`；方向同上。
- 合并规则（保守）：任一目标指标 `worse` → `controlled_ab = worse`；否则任一目标指标 `improved` → `improved`；否则 `no_significant_change`。A/B 完全相同 → delta=0、`no_significant_change`。
- `controlled_ab_reason` 写明 outcome、两项 delta 与阈值（`improved:...`/`no_significant_change:...`/`worse:...`），失败时写明具体原因（缺参考/缺事件/未对齐/未收敛/缺值/缺副作用等）。

---

## 5. `hardware_evidence` 判定（实际执行证据）

与 `controlled_ab` 独立，不因 `controlled_ab=improved` 自动确认：

1. `log_format != valid` → `unverified`（模块直调原因 `log_format_invalid:...`）。
2. 必须存在唯一近/远靶相位事件且时间不同；缺失/歧义/同刻 → `unverified`（`missing_near_far_event:...` / `ambiguous_near_far_events:...` / `ambiguous_near_far_event` / `invalid_timing:...`）。
3. 两臂近/远两个相位窗都必须有帧，最早相位帧延迟不超过 `sync_tolerance_ms`；缺失 → `unverified`（`missing_execution_frames:arm=...:phase=...` / `unaligned_phase_start:...`）。
4. 相位窗内全部帧必须提供有效 `af_motor_position_steps`（马达读回实际位置日志）；缺列/缺值 → `unverified`（`missing_motor_readback:...`）。
5. 每帧解析执行字段（帧字段非空优先，否则沿用清单 `[arm_a]`/`[arm_b]`）：`config_requested/config_readback/config_applied` 非空、`effective`/`readback_ok` 非 `unknown`。
6. 矛盾优先判 `contradicted`：`effective=yes && readback_ok=no`；或 `config_readback != config_applied` 且 `effective=yes` 或 `readback_ok=yes`。
7. 明确未执行（无矛盾时）判 `not_confirmed`：`effective=no` 或 `readback_ok=no`。
8. 缺执行字段/缺马达读回判 `unverified`：`effective=unknown` 或 `readback_ok=unknown` 或配置为空或马达位置缺失。
9. 仅当两臂全部相位帧 `effective=yes`、`readback_ok=yes`、`config_readback == config_applied` 且非空、马达位置读回齐全，且清单 `provenance = device_record` → `confirmed`；`synthetic_selfcheck` 或其他非 `device_record` → `unverified`（模块直调原因 `provenance_not_device_record:<prov>:synthetic_or_non_device_cannot_confirm_hardware`；矛盾/未生效优先于该分支）。只写 `readback_ok=yes` 或 `stable=yes` 不足以 `confirmed`。

**直接 API 与 CLI 最终输出**：以上为模块直调 `isp_eval_trace_eval_af_search` 的顺序；执行证据状态先于 provenance 检查，因此模块直调遇到 `synthetic_selfcheck`/其他非 `device_record` 且执行字段矛盾或未生效时，可能先返回 `contradicted`/`not_confirmed`。CLI 最终报告（`isp_eval trace`）在 `log_format=valid` 且 `provenance=synthetic_selfcheck` 时由 runner 无条件覆盖为 `hardware_evidence=unverified`，原因 `synthetic_selfcheck_hardware_evidence_unverified`（即使模块直调为 `contradicted`/`not_confirmed`）；`log_format!=valid` 时为 `unverified`、原因 `log_format_not_valid:<log_format_reason>`；`device_record` 按上述执行证据/审计给 `confirmed`/`not_confirmed`/`contradicted`/`unverified`；其他非设备来源可由 runner 审计升级为 `contradicted`/`not_confirmed`，一致证据下保持模块 `unverified`/`provenance_not_device_record:...`，永不 `confirmed`。即使 `device_record` 得到 `confirmed`，也只表示声明与日志内执行字段一致，不确认真实硬件、采集来源或画质。

---

## 6. 失败语义与原因摘要

| 情形 | `log_format` | `controlled_ab` | `hardware_evidence` | 指标/副作用 |
|---|---|---|---|---|
| 可解析格式违规 | `invalid` | `unverified`（`log_format_invalid:...`） | `unverified`（`log_format_invalid:...`） | 全部无效 / `unmeasured` |
| 缺参考/无效/非独立/非空 `missing_reason`/近远靶解析失败/相同目标 | `valid`（声明自洽时） | `unverified`（`missing_reference:af_target` / `reference_not_present:...` / `reference_not_valid:...` / `reference_not_independent:...` / `reference_declared_missing:...` / `invalid_near_far_reference:...` / `missing_near_far_reference:...`） | 按 §5 独立评估 | 全部无效 / `unmeasured` |
| 缺/多/同刻近远靶事件、事件 arm 非 both 或 kind 非扰动/激励 | `valid` | `unverified`（`missing_near_far_event:...` / `ambiguous_near_far_events:...` / `ambiguous_near_far_event` / `invalid_timing:near_far_events_same_time`） | `unverified`（事件原因） | 全部无效 / `unmeasured` |
| 相位无帧 / 相位起点超出容差 / 帧号巧合但时间不齐 | `valid` | `unverified`（`missing_phase_frames:...` / `unaligned_phase_start:...`） | `unverified`（同上原因） | 全部无效 / `unmeasured` |
| 相位内未收敛（含锁后失锁未恢复） | `valid` | `unverified`（`not_converged:arm=...:phase=...`） | 按 §5 独立评估 | 全部无效 / `unmeasured` |
| 缺观测列/相位缺马达值/`missing_fields`/帧参考缺失 | `valid` | `unverified`（`missing_value_column:...` / `missing_value:...` / `missing_fields:...` / `frame_reference_*`） | 按 §5 独立评估 | 全部无效 / `unmeasured` |
| 仅非相位帧缺马达值（副作用证据不全） | `valid` | `unverified`（`side_effect_unmeasured:...`） | 按 §5 独立评估 | 目标指标有效、副作用无效 / `unmeasured` |
| 参考声明自相矛盾或事件/帧/列定义违规 | `invalid` | `unverified` | `unverified` | 全部无效 / `unmeasured` |

注：本表为模块直调结果与原因码；经 `isp_eval trace` CLI 运行时，`log_format!=valid` 统一输出 `log_format_not_valid:<log_format_reason>`，`synthetic_selfcheck` 的 `hardware_evidence` 一律 `unverified`（原因 `synthetic_selfcheck_hardware_evidence_unverified`），`device_record`/其他非合成来源按 §5 执行证据与 runner 审计处理。

---

## 7. 短示例字段（仅格式说明，非真机记录）

```ini
[trace]
trace_schema = 1
module = af_search
trace_id = synthetic_af_search_example
source = synthetic_af_search/logs
device = example-af-fw
scene = af_near_far_search
provenance = synthetic_selfcheck
time_basis = relative_ms
sync_tolerance_ms = 100
frames_csv = frames.csv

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
source = synthetic_reference/af_near_far_target
expected = near_steps=100;far_steps=400

[values]
columns = af_motor_position_steps
units = steps
```

也可用两个独立参考 `reference.af_target_near` / `reference.af_target_far`（各带 `value=<steps>`、`unit=steps`）替代 `expected` 中的近/远键。逐帧 CSV 在前 22 个固定核心列后追加 `af_motor_position_steps`；相位归属按 `time_ms` 相对相位事件时间确定，不按行号或 `frame_index`。

---

## 8. 测试、边界与限制

- 内存自测（`trace_af_search.analysis`，不依赖 IO）覆盖：正例 improved（合成数据 `hardware_evidence=unverified`）、同值无变化、worse、拉风箱振荡+失锁副作用 cost、锁后失锁未恢复未收敛、瞬态入锁后恢复收敛与 hunting 计数、参考缺/无效/非独立/声明矛盾、`expected` 近远键与额外参考两种编码、近远键部分/相同/缺失、缺/多/歧义/同刻事件、相位起点超容差、帧号巧合但窗外、近→远与远→近顺序、容差 0/边界、缺列/相位缺值/仅非相位帧缺值/`missing_fields`/帧参考缺失、`stable` 自证失败且不抹除 hunting cost、硬件证据 confirmed/not_confirmed/contradicted/unverified（合成 provenance 拒绝确认、仅 `readback_ok=yes`/`stable=yes` 不足、缺马达读回、帧配置冲突）、格式违规与空帧/API 误用边界。
- 限制：本模块只评估日志中的近/远靶参考、相位事件相对时间、马达位置轨迹与 A/B 差异；参考来源/生成方式、日志是否真实来自设备由清单 `provenance` 与外部采集流程保证，工具不能凭日志反推真实硬件/画质；`provenance=device_record` 仅表示记录声明来源，不能视为硬件验证；所有合成用例与内存夹具不代表真实 ISP/AF 闭环、搜索策略硬件实现或真机画质。
