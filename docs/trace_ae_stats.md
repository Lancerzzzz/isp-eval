# A01 AE 统计日志评估器（`isp_eval_trace_eval_ae_stats`）冻结分析定义

本文档冻结 `src/trace_ae_stats` 中 `isp_eval_trace_eval_ae_stats` 的输入约定、观测列、独立参考、事件相对时间对齐、指标定义、经验阈值、副作用判定、硬件证据语义与失败安全规则。实现位于 `src/trace_ae_stats/trace_ae_stats.c`，测试位于 `tests/trace_ae_stats/test_trace_ae_stats.c`，构建目标为 `isp_eval_trace_ae_stats` / `isp_eval_test_trace_ae_stats`，CTest 名为 `trace_ae_stats.positive`、`trace_ae_stats.negative`、`trace_ae_stats.boundary`、`trace_ae_stats.hardware`。

本模块遵循 `docs/contract.md` §13（trace schema = 1），只写入独占路径 `src/trace_ae_stats/**`、`tests/trace_ae_stats/**`、`docs/trace_ae_stats.md`；不改公共头、公共层、其他族目录或产品版本。

**边界声明（重要）**：本模块是**纯 C11、纯内存的日志/观测评估器**，不是 ISP，不读 RAW、不打开文件、不控制设备、不实现 AE 闭环。它只对调用方已解析的 `isp_eval_trace_document` 做规则化评估。全部阈值均为**项目经验值，不是行业标准或真机画质门限**。`provenance = synthetic_selfcheck` 或任何非 `device_record` 记录永远不能得到 `hardware_evidence = confirmed`；测试中的 `device_record` 夹具只用于验证规则，不代表真实硬件记录。

---

## 1. 输入与前置校验

| 项 | 约定 |
|---|---|
| 模块与入口 | `document->module == ISP_EVAL_TRACE_MODULE_AE_STATS`；入口 `isp_eval_status isp_eval_trace_eval_ae_stats(const isp_eval_trace_document *, isp_eval_trace_result *, isp_eval_error *)`；结果 `module = ISP_EVAL_TRACE_MODULE_AE_STATS` |
| 格式校验（`log_format`） | `trace_schema == 1`、`time_basis == "relative_ms"`、`trace_id/source/device/scene/provenance/frames_csv` 非空、`event_count >= 1`、事件 ID 非空且唯一/kind 合法/time 有限/arm 合法、参考名唯一/kind/source 非空/tristate 合法/`present!=yes || valid!=yes` 时 `missing_reason` 必填/`has_value` 时 unit 非空且 value 有限、`[values]` 列名/单位非空且唯一；帧必须非空、`arm` 为 A/B、`time_valid` 且 time 有限、各 tristate 枚举合法、`source/device/scene` 与清单一致、`(arm, frame_index)` 唯一、同一 arm 的 `time_ms` 单调不减、帧 `event_id/event_kind/event_time_ms` 若非空必须与清单事件一致（无 `event_id` 时不得单独给出 kind/time）。任何格式违规 → `log_format = invalid`，全部指标无效，`controlled_ab` 与 `hardware_evidence` 均为 `unverified`，`side_effect = unmeasured` |
| 必需独立参考 | 名称精确为 `target_luma`（对应 `reference.target_luma`）；必须 `present=yes && valid=yes && independent=yes`、`missing_reason` 为空、`source` 非空、`has_value` 且数值有限并落在 code8 域 `[0, 255]`、`unit == "code8"`。缺失/无效/非独立/带缺失原因/值或单位不符 → `controlled_ab = unverified` 并写明原因，不补默认值 |
| 场景事件 | 至少存在一个 kind 属于 `perturbation | stimulus | restore | settle | query | reference` 且 `arm = "both"` 的事件；按清单顺序取第一个。缺失 → `controlled_ab` 与 `hardware_evidence` 均 `unverified`（`missing_required_event:...`） |
| 事件相对时间对齐 | 允许窗口由清单 `sync_tolerance_ms` 固定；A/B 帧**按 `time_ms` 最近时间配对**（按各自 arm 时间序双指针，`|tA-tB| <= sync_tolerance_ms`），配对时间为两帧时间均值；**禁止按 `frame_index` 相同判同步**。至少 1 个 post 配对落入事件后窗 `[event.time_ms, event.time_ms + tolerance]`；观测使用 `t_pair >= event.time_ms` 的 post 配对。无 anchor → `event_not_aligned` |
| 观测列（`[values]`） | 必须声明且单位精确匹配：`ae_stats_reported_luma`（`code8`）、`ae_stats_observed_luma`（`code8`）、`ae_stats_latency_ms`（`ms`）、`ae_stats_clip_pct`（`%`）。列按名称解析，不依赖顺序；缺列/单位不符/逐帧 `value_valid=false`/NaN/Inf/越界（luma `[0,255]`、latency `>=0`、pct `[0,100]`）→ `controlled_ab = unverified` |
| 独立观察量 | `ae_stats_observed_luma` 是独立观测/统计一致性校验量，**不能**由控制字段或设备自报统计替代；每帧必须满足 `|reported_luma - observed_luma| <= 4.0 code8`，否则 `controlled_ab = unverified`（`stats_inconsistent:...`）并全部指标无效 |
| 帧级参考/缺失字段 | 所有帧的 `reference_present/reference_valid/reference_independent` 必须均为 `yes` 且 `reference_missing` 为空、`missing_fields` 为空；否则 `controlled_ab = unverified`（不忽略缺失状态） |
| 序列长度 | post 配对至少 3 对（`AE_STATS_MIN_POST_PAIRS = 3`）；不足 → `controlled_ab = unverified`（`short_sequence:...`），不输出指标结论 |
| 流式与内存 | 只读调用方拥有的 `document` 与 `frames`，不分配堆内存、不释放、不访问文件或设备、不使用 libm；所有计算为有限 double 检查，聚合溢出标为无效证据 |
| 失败语义 | API 误用（`out/document == NULL`）或内部加指标失败返回非 OK 错误码；所有语义证据不足返回 `ISP_EVAL_OK` + 对应 `unverified` 与原因，绝不判 `improved` |

---

## 2. 冻结指标（固定 3 项，ID/角色/方向/单位冻结）

| # | 指标 ID | role | direction | unit | 定义 |
|---|---|---|---|---|---|
| 1 | `ae_luma_error` | `target` | `lower_is_better` | `code8` | post 配对集合上 `mean(|ae_stats_observed_luma - target_luma|)`，A/B 各值；目标亮度锁死在清单独立参考，不随臂变化 |
| 2 | `ae_stats_latency_ms` | `target` | `lower_is_better` | `ms` | post 配对集合上 `mean(ae_stats_latency_ms)`，A/B 各值 |
| 3 | `ae_clip_pct` | `side_effect` | `lower_is_better` | `%` | post 配对集合上保护区 `mean(ae_stats_clip_pct)`，A/B 各值 |

有效指标必须有限；无效指标必填 `invalid_reason`。`delta = b - a` 由 core 统一报告。

---

## 3. 判定规则与经验阈值

### 3.1 证据门（必须先全部通过才可给出三类效果结论）

1. `log_format == valid`；
2. 存在合法 `both` 场景事件且至少 1 个 post 配对位于事件相对窗内，post 配对 `>= 3`；
3. `reference.target_luma` 完整、独立、数值有限且单位 `code8`；
4. 所有帧参考声明为 `yes`、无 `reference_missing`、无 `missing_fields`；
5. 执行证据（§4）为 `OK`（`effective=yes`、`readback_ok=yes`、请求/读回/实际生效配置齐全且一致）；**未生效、缺读回/生效字段、配置矛盾一律不得给 `improved/no_significant_change/worse`**；
6. 四个观测列存在且单位正确、逐帧观测有效且在域内；
7. 设备自报 `reported_luma` 与独立 `observed_luma` 每帧一致（`<= 4.0 code8`）。

任一不满足 → `controlled_ab = unverified`、全部指标无效、`side_effect = unmeasured`，绝不判提升。

### 3.2 目标判定（`ae_luma_error`、`ae_stats_latency_ms`）

对每项 lower-is-better 目标指标：

```
gain = a - b; loss = b - a;
improved: gain >= min_abs 且 (a > 0 时 gain/a >= 0.10)
worse:    loss >= min_abs 且 (a > 0 时 loss/a >= 0.10；a == 0 时按绝对差)
否则: no_change
```

`min_abs`：`ae_luma_error = 1.0 code8`，`ae_stats_latency_ms = 1.0 ms`；相对阈值均为 `0.10`。

- 任一目标指标 `worse` → `controlled_ab = worse`（原因 `target_worse:...`）。
- 否则任一目标指标 `improved` → `controlled_ab = improved`。
- 否则 → `controlled_ab = no_significant_change`。

因为 `ae_luma_error` 以锁定的独立 `target_luma` 计算，单纯降亮/抬亮会远离目标而判差；即使篡改自报统计声称更接近目标，也会被 `stats_inconsistent` 门拦为 `unverified`。`stable=yes` 不参与任何判定。

### 3.3 保护区副作用（`ae_clip_pct`）

保护区裁剪比例 `ae_clip_pct` 已测得时：若 `clip_b - clip_a >= 1.0` 个百分点 → `side_effect = cost`（note 以 `guard_cost:` 开头）；否则 `side_effect = clean`（`guard_clean:`）。`controlled_ab` 与 `side_effect` 分开报告；目标改善但保护区代价仍为 `improved` + `cost`，绝不把代价隐藏或折算成无条件提升。

---

## 4. 执行证据与三类结论分离

执行证据检查清单 `arm_a`/`arm_b` 及所有 post 配对帧的 `config_requested/config_readback/config_applied/effective/readback_ok`：

| 状态 | 条件 | `hardware_evidence`（仅 `device_record`） | `controlled_ab` |
|---|---|---|---|
| `OK` | 双臂配置字符串齐全且 `requested == readback == applied`，`effective=yes`，`readback_ok=yes`，帧与清单无冲突 | `confirmed` | 可继续评估 |
| `missing` | 任一配置字符串为空，或 `effective/readback_ok == unknown` | `unverified`（`missing_execution_evidence:...`） | `unverified` |
| `not_effective` | `effective=no`、`readback_ok=no`，或非空 `applied != requested` | `not_confirmed` | `unverified`（`execution_evidence_not_effective:...`） |
| `contradicted` | `readback != applied`、`effective=yes && readback_ok=no`、帧配置/状态与清单冲突 | `contradicted` | `unverified`（`execution_evidence_contradicted:...`） |

- **合成/占位来源红线（模块直调）**：模块直调 `isp_eval_trace_eval_ae_stats` 时，`provenance != "device_record"`（包括 `synthetic_selfcheck` 与其他显式占位声明）时 `hardware_evidence` 恒为 `unverified`（模块原因 `provenance_not_device_record:<provenance>`），即使执行字段齐全也不得判硬件有效；`controlled_ab` 仍只按日志内部证据评估，不代表真机收益。
- 事件未对齐/缺必需事件时 `hardware_evidence` 同样 `unverified`。
- `hardware_evidence` 不因 `controlled_ab = improved` 自动变为 `confirmed`；缺参考/缺观察量可阻断 `controlled_ab` 而不妨碍 `device_record` 下执行证据成立，反之执行证据不足也会阻断 `controlled_ab` 改善判定。
- **直接 API 与 CLI 最终输出**：CLI 最终报告（`isp_eval trace`，由 `trace_io` runner 写出）在 `log_format=valid` 且 `provenance=synthetic_selfcheck` 时无条件强制 `hardware_evidence=unverified`（原因 `synthetic_selfcheck_hardware_evidence_unverified`，覆盖模块直调原因 `provenance_not_device_record:synthetic_selfcheck`）；`log_format!=valid` 时统一为 `unverified`（原因 `log_format_not_valid:<log_format_reason>`）；`device_record` 按上表与 runner 审计给 `confirmed`/`not_confirmed`/`contradicted`/`unverified`；其他非设备来源在审计一致时保持 `unverified`（模块原因 `provenance_not_device_record:<provenance>`），若审计发现矛盾/未生效可由 runner 升级为 `contradicted`/`not_confirmed`，永不 `confirmed`。即使 `device_record` 得到 `confirmed`，也只表示声明与日志内执行字段一致，不确认真实硬件、传感器、寄存器/标定、采集来源或画质；报告 `data_note` 保留该限制。

---

## 5. 测试夹具与覆盖

`tests/trace_ae_stats/test_trace_ae_stats.c` 为纯 C11 内存构造（无文件 IO、无解析器、无设备），按 4 个 CTest 套件运行：

- `trace_ae_stats.positive`：统计一致改善 + clean、A==B 无变化、变差、仅延迟改善、保护区 clip 代价、诚实降亮判差、伪造自报统计被一致性门拦截、一致性恰好 4.0 边界接受、`stable=yes` 不自证。
- `trace_ae_stats.negative`：缺参考、present/valid/independent 失败、非空 missing_reason、缺 value、单位不符、越界目标值；帧级参考声明/缺失；缺观测列/单位不符/逐帧缺失；短序列、事件未对齐、仅事件前帧、同帧号但时间错位；格式元数据/事件/参考/values/帧各类非法；合成来源不得确认硬件。
- `trace_ae_stats.boundary`：一致性阈值上下界、目标/延迟变化显著性阈值、clip 代价 1.0pp 边界、观测数值域边界与 NaN/Inf/负值、极端有限延迟聚合溢出、时间对齐窗口恰好/略超、参考值 0/255 与越界、事件选择（capability/A 臂事件忽略、无合法事件）。
- `trace_ae_stats.hardware`：构造目标零、确认/合成、未生效 not_confirmed、请求与生效不一致 not_confirmed、readback/applied 冲突 contradicted、effective=yes 无 readback contradicted、帧/清单配置冲突 contradicted、缺字段 unverified、事件未对齐、缺参考阻断 controlled 但 device_record 硬件仍可确认。

---

## 6. 限制

- 只评估日志/观测一致性，不认证真实 AE 统计模块、寄存器、传感器或设备闭环；`provenance=device_record` 仅表示记录来源声明，本工具不验证其真实性。
- 独立目标参考与观测列由外部记录提供，不由本模块反推；其采集质量、区域对应和同源对齐由实验设计保证。
- 阈值均为项目经验值；合成自检结果不代表真机画质或硬件验收结论。
- 不修改 `docs/contract.md`、公共头、CLI、image `run` 或其他族目录。
