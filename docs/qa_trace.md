# v0.5 独立 QA：设备日志 CLI、错误证据与兼容性（`tests/qa_trace`）

本文记录 v0.5 剩余 15 个设备/日志族（`I07` + `A01–A09` + `S01–S05`）的独立命令行验收框架：冻结 15 族的 `log_format` / `controlled_ab` / `hardware_evidence` 语义、45 个合成夹具用例与 340 次负例运行，用输入事实（清单/CSV 解析结果）而不是照抄产品输出推导预期，并以真实 `isp_eval trace` CLI 复核报告、指标、缺失状态、相对时间对齐和合成来源标记。本套件只新增 `tests/qa_trace/**` 与 `docs/qa_trace.md`，未修改产品代码、公共头、顶层 `CMakeLists.txt`、生成器、既有测试或其他路径。

## 1. 验收范围与边界

- 本套件位于 `tests/qa_trace/**` 与 `docs/qa_trace.md`；只读复用 `tests/qa/qa_util.c` 的通用辅助函数，链接现有公共库 `isp_eval_io` + `isp_eval_core`；临时/输出目录全部位于项目 `build/`（已 gitignore）内。
- 纯 C11 + CMake/CTest（`-Wall -Wextra -Wpedantic`，零告警）；不改产品、生成器、既有测试、公共头、顶层 `CMakeLists.txt` 或其他路径。
- 验收对象是**日志契约语义、三类结论分离、报告/指标与 CLI 退出语义**：`log_format`、`controlled_ab`、`hardware_evidence` 以及独立的 `side_effect`。全部样本显式标记 `provenance = synthetic_selfcheck`；本套件不代表真实 ISP、RAW 内部、寄存器/标定或真机画质验收，**无硬件执行证据不得签真机/真机收益**。

## 2. 冻结的 15 族语义（`tests/qa_trace/qa_trace_expected.c`）

冻结表由 `qa_trace.expected_table` 校验：15 族、45 个用例（15×3，分布为 22 `improved` / 12 `no_significant_change` / 11 `unverified`；副作用固定 clean 25、cost 11、unmeasured 3，输入派生 6）、32 个必需目标指标、14 个必需副作用指标、340 次负例；同时与公共头 `isp_eval_trace_module_table()`、固定 22 列 CSV 头、family id/token/group/flags/required_reference 逐项核对，不从求值器/CLI 输出反推。

冻结的 45 例预期矩阵约定：**所有 `synthetic_selfcheck` 用例的 `hardware_evidence` 必须 `unverified`**，正确语法仍允许 `log_format=valid`；`I07`、`S01`、`S04` 三组 `controlled_ab` 均 `unverified`，分别验证“正确记录 / 异常 / 证据不足”；`S02` base 切换并恢复且独立观察无净变化 → `no_significant_change`，sidefx 读回与生效不符 → `unverified`，nochange 缺独立证据 → `unverified`；`A01–A09`、`S03`、`S05` 按独立目标构造 `improved` / `improved_with_cost` / `no_significant_change`，统计只针对观测误差；trace 报告不合并单一 verdict，因此 `improved_with_cost` 按契约分列为 `controlled_ab=improved` 且 `side_effect=cost`。QA 在副本中构造缺字段、错时序、未生效等负例，**不把硬件未验证等同于所有 `controlled_ab` 禁用**：读回/实际生效/effective 字段的完整一致由独立 `execution_hw` 逻辑门槛判定，合成来源的 `hardware_evidence` 结论恒 `unverified`。

### 2.1 族表与最小报告指标

成员/类/参考/指标/单位/方向冻结如下（方向作为该指标“改善方向”的 QA 保守语义，用于从输入数值独立判定 A/B 变化；必需指标的 id/role/unit/direction 必须与冻结表一致）：

| 族 | token | 类 | 必需独立参考 | 目标指标（角色 target，单位，改善方向） | 副作用指标（角色 side_effect，单位，改善方向） |
|---|---|---|---|---|---|
| I07 | `rgbir` | `capability_hardware` | `reference.hardware_spec` | `ir_capability_flag`(flag,higher)、`ir_illumination_readback_flag`(flag,higher) | `normal_mode_contamination_flag`(flag,lower) |
| A01 | `ae_stats` | `controlled_ab` | `reference.target_luma` | `ae_luma_error`(code8,lower)、`ae_stats_latency_ms`(ms,lower) | `ae_clip_pct`(%,lower) |
| A02 | `ae_control` | `controlled_ab` | `reference.target_luma` | `ae_settle_time_ms`(ms,lower)、`ae_luma_error`(code8,lower) | `ae_oscillation_count`(count,lower) |
| A03 | `ae_flicker` | `controlled_ab` | `reference.flicker_source` | `flicker_band_amplitude`(%,lower)、`flicker_update_latency_ms`(ms,lower) | `underexposure_pct`(%,lower) |
| A04 | `ae_policy` | `controlled_ab` | `reference.target_luma` | `backlight_subject_error`(code8,lower)、`strategy_settle_time_ms`(ms,lower) | `highlight_clip_pct`(%,lower) |
| A05 | `awb_stats` | `controlled_ab` | `reference.neutral_target` | `awb_chroma_error`(code8,lower)、`awb_stats_latency_ms`(ms,lower) | `neutral_cast_error`(code8,lower) |
| A06 | `awb_control` | `controlled_ab` | `reference.neutral_target` | `awb_settle_time_ms`(ms,lower)、`awb_chroma_error`(code8,lower) | `awb_oscillation_count`(count,lower) |
| A07 | `af_query` | `controlled_ab` | `reference.af_target` | `af_query_latency_ms`(ms,lower)、`af_position_report_error`(steps,lower) | `af_unexpected_move_count`(count,lower) |
| A08 | `af_window` | `controlled_ab` | `reference.af_target` | `af_window_peak_ratio`(ratio,higher)、`af_window_latency_ms`(ms,lower) | `af_window_leak_ratio`(ratio,lower) |
| A09 | `af_search` | `controlled_ab` | `reference.af_target` | `af_focus_time_ms`(ms,lower)、`af_focus_error`(steps,lower) | `af_hunting_count`(count,lower) |
| S01 | `init_gain` | `state_stats` | `reference.expected_state` | `init_ready_time_ms`(ms,lower)、`version_match_flag`(flag,higher)、`gain_index_match_flag`(flag,higher) | `unexpected_reset_count`(count,lower) |
| S02 | `bypass` | `controlled_ab` | `reference.restore_reference` | `bypass_readback_confirm_flag`(flag,higher)、`restore_error`(code8,lower)、`restore_latency_ms`(ms,lower) | `bypass_artifact_count`(count,lower) |
| S03 | `iq_load` | `controlled_ab` | `reference.calibration_expected` | `iq_load_confirm_flag`(flag,higher)、`calibration_match_flag`(flag,higher)、`sensitive_target_error`(code8,lower) | `calibration_artifact_count`(count,lower) |
| S04 | `dummy` | `dummy_capability_only` | 无 | `dummy_interface_flag`(flag,higher，仅诊断/能力标记) | 无 |
| S05 | `day_night` | `controlled_ab` | `reference.day_night_scene` | `day_night_switch_latency_ms`(ms,lower)、`day_night_state_match_flag`(flag,higher) | `day_night_chatter_count`(count,lower) |

### 2.2 三行为目录与三类结论语义

生成器目标 `isp_eval_synth_trace --out <dir>` 必须输出 15 族 × 3 目录：`synthetic_<token>`、`synthetic_<token>_sidefx`、`synthetic_<token>_nochange`（45 个有效合成日志夹具；目录可嵌套但 basename 固定，每目录含唯一 `.ini` 清单）。每个夹具的 `module` 必须等于族 token、`provenance = synthetic_selfcheck`、`time_basis = relative_ms`、至少一个 `[event.<id>]`、`frames_csv` 为安全相对路径、参考/事件/逐帧字段符合 §13.2/§13.3；正常夹具必须提供有效独立参考与完整硬件字段，sidefx/nochange 可按实际契约表达代价/未生效/错误/证据不足（包括缺参考/缺字段，此时仍须保持 `log_format` 合法）。

QA 用自己实现的独立解析器（`qa_trace_model.c`）读取清单与逐帧 CSV，按契约计算“输入事实”，**不读取产品报告来推导预期**。默认每个必需指标在受影响帧（`perturbation=yes`；无则全部帧）上的 A/B 均值按冻结方向比较；零变化判定采用相对容差，避免浮点噪声。

各类族的冻结语义：

| 族组 | `synthetic_<token>`（正常） | `_sidefx`（副作用/异常） | `_nochange`（无变化/证据不足） |
|---|---|---|---|
| `A01–A09`、`S03`、`S05`（11 族） | 有效观测：`log_format=valid`、`hardware_evidence=unverified`、`controlled_ab=improved`、`side_effect=clean`；输入事实须有完整独立参考/值/对齐/逻辑执行一致且目标改善 | 副作用代价：`log_format=valid`、`hardware_evidence=unverified`、`controlled_ab=improved`、`side_effect=cost`；输入事实须目标改善且副作用指标按方向变差 | 无显著变化：`log_format=valid`、`hardware_evidence=unverified`、`controlled_ab=no_significant_change`、`side_effect=clean`；输入事实须完整有效且目标 A≈B |
| `S02` bypass | base 切换并恢复且独立观察无净变化：`log_format=valid`、`hardware_evidence=unverified`、`controlled_ab=no_significant_change`、`side_effect=clean` | 读回与生效不符：`log_format=valid`、`hardware_evidence=unverified`、`controlled_ab=unverified`；输入逻辑执行证据须矛盾（`readback != applied`） | 缺独立证据：`log_format=valid`、`hardware_evidence=unverified`、`controlled_ab=unverified`；输入须缺必需参考/字段/值 |
| `I07` RGBIR / `S01` init_gain | 正确记录（有效观测）：`log_format=valid`、`hardware_evidence=unverified`、`controlled_ab=unverified`、`side_effect=clean`；必需参考（`hardware_spec`/`expected_state`）、字段、值与逻辑执行字段完整一致 | 异常记录：`log_format=valid`、`hardware_evidence=unverified`、`controlled_ab=unverified`；输入须表达异常（逻辑执行字段不一致/未执行/矛盾、副作用 cost、缺参考/字段/值或目标变差） | 证据不足：`log_format=valid`、`hardware_evidence=unverified`、`controlled_ab=unverified`；输入须缺必需参考/字段/值或不一致 |
| `S04` DUMMY | 正确能力记录：`log_format=valid`、`controlled_ab=unverified` 且原因含 `capability_only_unverified`、`hardware_evidence=unverified`、`side_effect=unmeasured`、无副作用指标；接口标志值有限 | 异常记录：同上固定结论；输入须表达接口/执行异常（逻辑执行字段异常、缺值/字段或标志变差），仍永不提升 | 证据不足：同上固定结论；输入须缺接口值/缺失字段/执行证据不全；仍永不提升 |

独立推导规则补充：

- **格式门禁**：`log_format` 独立检查 schema=1、固定 22 列头顺序与拼写、`[values]` 声明列/单位一一对应、必需 trace/arm 元数据、事件 kind/time/arm 合法、逐帧 `(arm, frame_index)` 唯一且 `time_ms` 单调不减、`source/device/scene` 清单与 CSV 一致、`event_id/event_kind/event_time_ms` 与清单事件一致、三态字段合法、参考 `missing_reason` 在 `present!=yes` 或 `valid!=yes` 时必填。`log_format != valid` 时 `controlled_ab` 与 `hardware_evidence` 强制 `unverified`。
- **相对时间对齐**：按场景事件相对时间 `time_ms` 与 `sync_tolerance_ms` 判定；要求事件窗口内两臂各有帧且存在扰动/事后效果窗（`perturbation=yes` 或 `time_ms >= event.time_ms`）。帧号相同、`stable=yes` 不是同步/执行证明。
- **独立参考与缺失状态**：非 DUMMY 族必需参考必须 `present=yes && valid=yes && independent=yes`、`source` 非空、`missing_reason` 空；缺段、`present=no`、`valid=no`、`independent=no` 或非空 `missing_reason` 均使受影响结论 `unverified` 且原因保留参考名/缺失状态；逐帧参考状态与缺失字段亦须一致。`S02` nochange、`I07`/`S01` nochange 的“证据不足”即按此验证。
- **观测值与缺失字段**：空单元格或非法/非有限观测值按缺失处理，不得补 0/默认；缺必需观测列/值或 `missing_fields` 非空使 `controlled_ab=unverified`，对应必需指标不得 `valid=true`，且不得判提升。
- **硬件证据与逻辑执行门槛**：任何 `provenance = synthetic_selfcheck` 的夹具，报告 `hardware_evidence` 必须为 `unverified`（不签真机/真实执行）；`log_format` 仍按正确语法为 `valid`。QA 另从输入清单/逐帧字段独立推导逻辑执行状态 `execution_hw`：A/B 两臂 `config_requested/readback/applied` 与 `effective/readback_ok` 完整一致且事件窗对齐 → `confirmed`；`readback != applied` 或 `effective=yes && readback_ok=no` 或清单/逐帧矛盾 → `contradicted`；明确 `effective=no`/`readback_ok=no` → `not_confirmed`；缺失/unknown/字段不全/时间未对齐/窗口不足 → `unverified`。`controlled_ab` 仅在逻辑 `execution_hw=confirmed`（所需 readback/effective 字段齐全一致）且格式/对齐/独立参考/关键值/副作用已测满足时才可给 `improved`/`no_significant_change`/`worse`；**不要求**合成报告的 `hardware_evidence=confirmed`，也不因 `hardware_evidence=unverified` 禁用所有 `controlled_ab`。对 I07/S01/S04 的 `controlled_ab` 恒 `unverified`：I07/S01 由必需参考（硬件规格/期望状态）与能力/状态记录判定正确记录/异常/证据不足，S04 恒 `capability_only_unverified`。
- **副作用**：由副作用指标按方向比较 A/B；无列/缺值/非法值 → `unmeasured`；B 变差 → `cost`；否则 `clean`。`controlled_ab=improved` 还要求 `side_effect != unmeasured`（未测副作用不得判提升）。
- **报告指标与来源**：`summary.txt` 必须含 `trace_schema/module/trace_id/source/device/scene/provenance/log_format(+reason)/controlled_ab(+reason)/hardware_evidence(+reason)/side_effect(+note)` 与 `metrics:` 列表；`metrics.csv` 表头固定 11 列、无 BOM/CR/NUL、`module` 为 trace token、与 summary 指标逐行一致、`delta=b-a`、无效行空数值+非空原因、有效行数值有限+原因 `-`；必需指标 id/role/unit/direction 精确匹配；不得生成 `crops/` 或任何 PPM；`provenance=synthetic_selfcheck` 的摘要不得出现 `real device ISP output comparison` 或 `provenance: real_device`，不得合并成单一 `verdict=improved`。

## 3. 真实 CLI 执行与独立核对流程

每个族套件（`qa_trace.<token>`）执行：

1. **生成**：`isp_eval_synth_trace --out <work>/samples` 必须退出 0；递归检查 15 族 ×3 目录全部存在、各族目录含唯一清单；本族 3 个夹具逐一独立加载并校验（目录 basename、module、`provenance=synthetic_selfcheck`、独立 log_format 校验、参考/字段/事件/时间对齐/必需指标列与单位）。
2. **输入事实推导与夹具检查**：用 QA 自有解析器推导 `log_format`、`controlled_ab`、`hardware_evidence`、`side_effect` 与内部逻辑执行事实；校验 45 例符合上述冻结矩阵（合成 `hardware_evidence=unverified`、`log_format=valid`）；`I07`/`S01`/`S04` 分别验证正确记录、异常、证据不足；`S02` 分别验证无净变化、读回/生效不符、缺独立证据；`A01–A09`/`S03`/`S05` 验证 improved/cost/nochange 且统计只针对观测误差；DUMMY 恒 `unverified`。
3. **真实 CLI**：`isp_eval trace --manifest <abs> --out <report_dir>`：
   - 退出 0；`summary.txt`、`metrics.csv` 存在，无 `crops/`/PPM；
   - 解析报告并核对结构与指标一致性、元数据与清单逐项一致；
   - `log_format=valid`、`controlled_ab` 与 45 例冻结矩阵一致、`hardware_evidence=unverified`（全部合成夹具）、`side_effect` 与冻结值或输入事实推导一致（DUMMY 的 `controlled_ab_reason` 必须含 `capability_only_unverified`）；
   - 必需指标角色/单位/方向正确；正常/sidefx 有效指标按声明方向支持 `improved`/`cost`；nochange 有效目标 delta≈0；worse 目标方向变差；无效指标原因非空、不伪造 0。
4. 通过后打印检查计数；任一差异输出具体失败断言，不放宽阈值、不改冻结预期。

## 4. 负例（共 340 次真实 CLI 运行）

负例从本族 `synthetic_<token>` 正面夹具目录复制后构造，使用真实 CLI；每个族执行 18 个通用负例 +（非 DUMMY）5 个参考负例 = 23 次，DUMMY 18 次；合计 14×23 + 18 = **340** 次。除特别说明外，语义负例均应退出 0 写报告，`log_format=valid`，且结论与输入事实推导一致。

### 4.1 输入/结构错误（退出 3，不写 `summary.txt`/`metrics.csv`/`crops`）

| 负例 | 构造 | 预期 |
|---|---|---|
| `neg_bad_header` | CSV 表头 `time_ms` 改为 `time_ms_bad` | exit 3；无报告目录文件 |
| `neg_bad_column_count` | 首条数据行删掉最后一列 | exit 3；无报告 |
| `neg_manifest_nonfinite` | 首个事件 `time_ms = nan` | exit 3；无报告 |
| `neg_no_events` | 删除全部 `[event.*]` 段 | exit 3；无报告 |
| `neg_wrong_time_basis` | `time_basis = absolute_ms` | exit 3；无报告 |
| `neg_ref_missing_reason_required` | 非 DUMMY：参考 `present=no, valid=no, missing_reason=` 空 | exit 3；无报告（`missing_reason` 条件必填） |

### 4.2 语义/证据负例（退出 0，写报告）

| 负例 | 构造 | 预期与检查 |
|---|---|---|
| `neg_value_nonfinite` | 所有 B 行目标指标单元格 `nan`、副作用列 `inf` | 非法值按缺失处理；`log_format=valid`、`controlled_ab=unverified`、合成 `hardware_evidence=unverified`；受影响必需指标必须 `valid=false` 且原因非空；不得补 0/默认 |
| `neg_missing_values` | 所有 B 行目标指标单元格清空 | 缺关键观测值；`log_format=valid`、`controlled_ab=unverified`、合成 `hardware_evidence=unverified`；受影响目标指标 `valid=false` |
| `neg_out_of_order_time` | 末行 `time_ms` 改为小于首行时间 | 可解析语义格式违规：`log_format` 为 `invalid` 或 `unverified`，`controlled_ab`/`hardware_evidence` 均 `unverified` |
| `neg_duplicate_arm_frame` | 末尾追加重复 B 行（同 arm/frame_index） | 同上：格式违规，另两类 `unverified` |
| `neg_scene_mismatch` | 行 `scene` 改为 `qa_scene_mismatch` | 同上：来源/设备/场景一致性违规 |
| `neg_unknown_event_ref` | 行 `event_id` 改为未知事件 | 同上：未知事件引用违规 |
| `neg_ineffective` | B 臂清单与行：`config_readback=none, config_applied=none, effective=no, readback_ok=no` | `log_format=valid`；输入逻辑执行事实为“明确未生效”`not_confirmed`；报告合成 `hardware_evidence=unverified`；`controlled_ab=unverified`；不得提升 |
| `neg_readback_conflict` | B 臂清单与行：`config_readback` 保留、`config_applied=qa_applied_mismatch`，`effective/readback_ok=yes` | `log_format=valid`；输入逻辑执行事实为矛盾 `contradicted`；报告合成 `hardware_evidence=unverified`；`controlled_ab=unverified` |
| `neg_stable_event_unaligned` | 全事件 `time_ms +100000` 并同步行 `event_time_ms`，保持 A/B 帧号相同且 `stable=yes` | `log_format=valid`；事件相对时间未对齐 → `controlled_ab=unverified`、`hardware_evidence=unverified`；证明帧号巧合与 `stable` 自证无效 |
| `neg_short_log` | 仅保留事件前 1 帧 A + 1 帧 B（`perturbation=no`，窗口外） | `log_format=valid`；无事后效果窗 → `controlled_ab=unverified`、`hardware_evidence=unverified`；过短日志不得判提升 |
| `neg_hardware_unknown` | B 臂清单与行：readback/applied/effective/readback_ok 全部 `unknown` | `log_format=valid`；输入逻辑执行事实缺失 → `execution_hw=unverified`；报告 `hardware_evidence=unverified`、`controlled_ab=unverified` |
| `neg_missing_fields` | 所有 B 行 `missing_fields = <首个目标指标>` | `log_format=valid`；`missing_fields` 非空 → `controlled_ab=unverified`；合成 `hardware_evidence=unverified` |
| `neg_stable_target_failed` | B 行目标指标值改为明显变差、全部行 `stable=yes` | 受控 `controlled_ab` 族：`controlled_ab=worse`（有效目标指标按方向变差、无改善），`log_format=valid`、合成 `hardware_evidence=unverified`；所有族均不得 `improved`；I07/S01/S04 仍 `unverified` |
| `neg_missing_reference` | 删除必需参考段，行参考状态改 no/no/no + missing 标记 | 非 DUMMY：`log_format=valid`、`controlled_ab=unverified`、原因保留参考名与 missing 状态；合成 `hardware_evidence=unverified`、逻辑执行字段仍 `confirmed`（参考缺失不改变 readback/applied/effective 字段） |
| `neg_invalid_reference` | 必需参考 `valid=no` + `missing_reason=qa_invalid_reference`，行同步 | 同上；原因保留参考名与 invalid 状态 |
| `neg_nonindependent_reference` | 必需参考 `independent=no` + `missing_reason=qa_non_independent_reference`，行同步 | 同上；原因保留参考名与 non-independent 状态 |
| `neg_ref_missing_reason_note` | 参考标志均为 yes 但 `missing_reason=qa_missing_reason_marker`，行 `reference_missing` 同步 | `log_format=valid`；非空 `missing_reason` 仍使 `controlled_ab=unverified`，报告保留 marker/原因；合成 `hardware_evidence=unverified` |

所有语义负例（含上述及 DUMMY）都在 `synthetic_selfcheck` 副本上运行，因此报告 `hardware_evidence` 一律 `unverified`；`neg_ineffective`/`neg_readback_conflict`/`neg_hardware_unknown` 由 QA 额外核对输入逻辑执行事实分别为 `not_confirmed`/`contradicted`/`unverified`，并要求 `controlled_ab=unverified`。DUMMY 负例补充：所有语义负例均要求 `log_format=valid`、`controlled_ab=unverified` 且原因含 `capability_only_unverified`、`hardware_evidence=unverified`、`side_effect=unmeasured`；格式违规负例仍 `log_format=invalid|unverified` 且另两类 `unverified`；任何情况下不得出现 `improved`/`worse`/`no_significant_change` 质量结论。

## 5. CMake/CTest 接入与全量验收结果

### 5.1 接入方式

顶层已纳入 `tests/qa_trace` 可选目录发现；`tests/qa_trace/CMakeLists.txt` 自带独立构建规则，不修改顶层或其他目录：

- 可执行 `isp_eval_test_qa_trace`：纯 C11，链接 `isp_eval_io` + `isp_eval_core`，只读编译 `../qa/qa_util.c`，编译零告警。
- 始终注册并实际运行 `qa_trace.expected_table`（校验冻结 15 族表、45 用例、32+14 指标、340 负例计划及公共契约一致性）。
- 为 15 族各注册 `qa_trace.<token>`，配置期探测 `isp_eval`、`isp_eval_trace_io`、`isp_eval_synth_trace` 以及全部 15 个 `isp_eval_trace_<token>` 目标并把结果传入测试：
  - 全部存在 → 配置日志打印 `QA trace <token>: enabled`，该族测试**必须实际执行** 3 个正常例 + 本族全部负例；
  - 任一缺失 → 配置日志与运行输出均显式打印 `UNRUN/SKIPPED ... not executed, not passed`（列明 cli/trace_io/generator/all_modules/当前模块缺失位），返回码 77，CTest 记为 **Skipped**，不计为通过；
  - 目标探测存在但可执行文件缺失 → **FAIL**，避免零误报。
- 完整构建（所有依赖目标齐全）执行量为 **45 个正例 + 340 个负例 = 385 次真实 CLI 运行**，外加 45 份夹具的独立格式/事实核对。

### 5.2 全量构建与执行结果

干净构建命令：`powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -Clean`。

- 配置/编译/链接：**零告警**；CMake 打印 15 条 `QA trace <token>: enabled (generator + trace_io + CLI + all 15 module targets present)` 与 `QA trace: full build detected; all 15 family CLI suites enabled (45 positive cases + 340 negative runs = 385 real CLI runs)`。
- 全量 CTest：**242 total / 242 passed / 0 failed / 0 skipped**；既有全部产品/契约/CLI/报告/生成器/旧 QA 测试无回归；`qa_trace.expected_table` 与 15 个族套件共 16 项全部实际执行通过，无 Skipped/UNRUN。
- 真实 CLI 执行量确认：**45 正常例 + 340 负例 = 385 次真实 CLI 运行全部通过**（每族 3 正常 + 23 负例 = 26 次；DUMMY 3 正常 + 18 负例 = 21 次）；45 例报告全部 `log_format=valid`、`hardware_evidence=unverified`，`controlled_ab` 与 `side_effect` 分列且与冻结矩阵一致；0 个负例被误放行/误判提升。
- 旧图像回归：77 个合成样本（19+15+16+27）与 161 个负例（13+25+29+94）全部通过；`docs/trace_example.ini` 真实 CLI 运行通过（`log_format=valid`、`controlled_ab=improved`、`side_effect=clean`、`hardware_evidence=unverified`）。

### 5.3 历史差异与修复记录

最终验收前发现并关闭的历史差异均在保持冻结预期、阈值与样本语义不变的前提下解决，未放宽断言：

- **参考名与相位窗**：`trace_io` 解析 `[reference.<name>]` 后曾存为全名 `reference.<name>`，而 A01–A09 模块按裸名查找，导致 9 族正例报 `missing_reference:*` 及 `neg_stable_target_failed` 被短路；修复后只剥离一次 `reference.` 前缀为裸名，并支持 A09 near/far 的 `[event, next_event)` 相位窗。
- **合成来源硬件证据边界**：所有 `synthetic_selfcheck` 正例与冲突负例的 `hardware_evidence` 均恒为 `unverified`（即使执行字段矛盾或未生效也不升级为 `contradicted`/`not_confirmed`），`controlled_ab` 仍按独立执行审核判定。
- **原始观测列与样本事实**：生成器 45 例改用各模块文档要求的真实逐帧原始观测列（不再把 §13.5 输出指标当输入）；I07 三 flag 整臂一致、S05 nochange A/B 均匹配且等效、A06 逐帧 `awb_chroma_error` 序列、A09 near/far 双相位；QA 在 `tests/qa_trace/**` 内同步从原始逐帧值独立推导输出事实，保持 45 例冻结结论、指标 ID/角色/单位/方向与 340 负例断言不变。
- **负例误放行复核**：385 次真实 CLI 运行中未发现 `controlled_ab` 负例误放行；缺参考/缺字段/未对齐/过短/未生效/读回矛盾/错格式/自报 `stable` 但目标失败均按预期为 `unverified`/`worse` 或退出 3 且不写报告；DUMMY 全部用例恒 `unverified`/`unmeasured`。
- **冻结预期保持**：45 个冻结预期、340 个负例清单、生成器与模块阈值均未因验收修改；历史失败分类仅作为差异关闭记录保留在验收结论中。

## 6. 验证结论与保留限制

- **最终验证结论**：v0.5.0 干净构建零告警，CTest **242/242 通过、0 failed、0 skipped**；`qa_trace.expected_table` 与 15 个族套件全部实际执行，45 正常例 + 340 负例全部通过；全部结论与 `docs/contract.md` §13 及本套件冻结矩阵一致，所有历史差异均已关闭，验收通过。
- 冻结预期和断言不得放宽或修改生成器预期取巧；若出现差异应先核对是否产品违反 `docs/contract.md` §13（合成 `hardware_evidence` 必须 `unverified`、缺参考/缺字段不得判提升、未对齐/帧号巧合不得放行、`stable` 不能自证、逻辑执行未生效/矛盾不得使 `controlled_ab` 有效、DUMMY 不得判提升等）。仅当 QA 对契约的假设有误时允许在 `tests/qa_trace/**` 修正并记录证据，且不得改变契约结论。
- **保留限制**：所有夹具与报告均为 `synthetic_selfcheck` 合成自检，仅验证日志契约/错误证据/CLI 报告链路；不代表真实 ISP、RAW 内部处理、寄存器/标定、真机画质或设备闭环收益；`provenance=device_record` 字符串仅为日志声明、不能验证硬件来源，`hardware_evidence` 不是独立硬件验收；帧级多参考限制（帧级仅一组 `reference_*`，A09 多参考额外状态仅在清单级）；S04 DUMMY 仅占位；25 图像模块 + 15 日志族不是 40 项实机画质验收；v0.5.0 已通过集成与独立 QA 验收，验收范围仅限本仓库日志/合成文件自检。
