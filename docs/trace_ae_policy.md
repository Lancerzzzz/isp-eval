# A04 AE 策略/HDR/稳定器日志评估器（`isp_eval_trace_eval_ae_policy`）冻结分析定义

本文档冻结 `src/trace_ae_policy` 中 `isp_eval_trace_eval_ae_policy` 的输入约定、观测列、独立目标参考、逆光事件相对时间对齐、指标定义、经验阈值、保护区副作用、硬件证据语义与失败安全规则。实现位于 `src/trace_ae_policy/trace_ae_policy.c`，测试位于 `tests/trace_ae_policy/test_trace_ae_policy.c`，构建目标为 `isp_eval_trace_ae_policy` / `isp_eval_test_trace_ae_policy`，CTest 名为 `trace_ae_policy.positive`、`trace_ae_policy.negative`、`trace_ae_policy.boundary`、`trace_ae_policy.hardware`。

本模块遵循 `docs/contract.md` §13（trace schema = 1），只写入独占路径 `src/trace_ae_policy/**`、`tests/trace_ae_policy/**`、`docs/trace_ae_policy.md`。

**边界声明（重要）**：本模块是**纯 C11、纯内存的日志/观测评估器**，不是 ISP，不读 RAW、不打开文件、不控制设备。全部阈值为**项目经验值，不是行业标准或真机画质门限**。`provenance = synthetic_selfcheck` 或任何非 `device_record` 记录永远不能得到 `hardware_evidence = confirmed`；测试中的 `device_record` 夹具仅用于验证规则，不代表真实硬件记录。

---

## 1. 输入与前置校验

| 项 | 约定 |
|---|---|
| 模块与入口 | `document->module == ISP_EVAL_TRACE_MODULE_AE_POLICY`；入口 `isp_eval_status isp_eval_trace_eval_ae_policy(...)`；结果 `module = ISP_EVAL_TRACE_MODULE_AE_POLICY` |
| 格式校验（`log_format`） | `trace_schema == 1`、`time_basis == "relative_ms"`、`trace_id/source/device/scene/provenance/frames_csv` 非空、`event_count >= 1`、事件 ID 非空唯一/kind 合法/time 有限/arm 合法、参考名唯一/kind/source 非空/tristate 合法/`present!=yes || valid!=yes` 时 `missing_reason` 必填/`has_value` 时 unit 非空且 value 有限、`[values]` 列名/单位非空唯一；帧必须非空、arm A/B、time 有限、tristate 合法、source/device/scene 与清单一致、`(arm, frame_index)` 唯一、同 arm 时间单调不减、事件字段与清单一致。任何格式违规 → `log_format = invalid`，全部指标无效，`controlled_ab`/`hardware_evidence` 均 `unverified`，`side_effect = unmeasured` |
| 必需独立参考 | 名称精确为 `target_luma`（`reference.target_luma`）；必须 `present=yes && valid=yes && independent=yes`、`missing_reason` 为空、`source` 非空、`has_value` 数值有限且在 code8 域 `[0, 255]`、`unit == "code8"`。否则 `controlled_ab = unverified`，不补默认值 |
| 逆光场景事件 | 至少存在一个 kind 属于 `perturbation | stimulus` 且 `arm = "both"` 的事件（按清单顺序取第一个）；缺失 → `controlled_ab` 与 `hardware_evidence` 均 `unverified`（`missing_required_event:kind=perturbation|stimulus:arm=both`） |
| 事件相对时间对齐 | 窗口由 `sync_tolerance_ms` 固定；A/B 帧**按 `time_ms` 最近时间配对**（双指针，`|tA-tB| <= tolerance`），配对时间为两帧时间均值；**禁止帧号相同判同步**。post 配对为 `t_pair >= event.time_ms`；必须至少 1 个 post 配对落在 `[event.time_ms, event.time_ms + tolerance]`，否则 `event_not_aligned` |
| 观测列（`[values]`） | 必须声明且单位精确匹配：`ae_policy_subject_luma`（`code8`，逆光主体逐帧独立观测平均亮度）、`ae_policy_highlight_luma`（`code8`，保护区高光区域逐帧平均亮度）、`ae_policy_highlight_clip_pct`（`%`，保护区高光剪切像素比例）。按名称解析，缺列/单位不符/逐帧 `value_valid=false`/NaN/Inf/越界（luma `[0,255]`、pct `[0,100]`）→ `controlled_ab = unverified` |
| 独立观察量 | 只依据独立观测列评估，不接受仅凭 `stable=yes` 或控制面字段自证；`ae_policy_highlight_luma` 用于识别“压暗亮部”代价 |
| 帧级参考/缺失字段 | 所有帧 `reference_present/reference_valid/reference_independent` 必须均为 `yes`、`reference_missing` 为空、`missing_fields` 为空；否则 `controlled_ab = unverified` |
| 序列长度 | post 配对至少 3 对（`AE_POLICY_MIN_POST_PAIRS = 3`）；不足 → `short_sequence` 且 `controlled_ab = unverified` |
| 流式与内存 | 只读 `document` 与 `frames`，零堆分配、不访问文件/设备、不使用 libm；仅有限 double 与溢出检查 |
| 失败语义 | API 误用/内部加指标失败返回非 OK 错误；其余语义证据不足返回 `ISP_EVAL_OK` + `unverified` + 原因，绝不判 `improved` |

---

## 2. 冻结指标（固定 3 项，ID/角色/方向/单位冻结）

| # | 指标 ID | role | direction | unit | 定义 |
|---|---|---|---|---|---|
| 1 | `backlight_subject_error` | `target` | `lower_is_better` | `code8` | post 配对集合上 `mean(|ae_policy_subject_luma - target_luma|)`，A/B 各值；目标亮度锁死在独立参考 |
| 2 | `strategy_settle_time_ms` | `target` | `lower_is_better` | `ms` | 从逆光事件时刻到首次连续 2 个 post 配对的 `|subject_luma - target_luma| <= 8.0 code8` 中第一个配对的耗时（`pair_time - event.time_ms`）；若窗口内未连续满足则该项无效（`not_settled_within_log:arm_x`）并判 `unverified` |
| 3 | `highlight_clip_pct` | `side_effect` | `lower_is_better` | `%` | post 配对集合上保护区 `mean(ae_policy_highlight_clip_pct)`，A/B 各值 |

有效指标必须有限；无效指标必填 `invalid_reason`。`delta = b - a` 由 core 统一报告。

---

## 3. 判定规则与经验阈值

### 3.1 证据门

必须先全部满足：`log_format == valid`；合法逆光 `perturbation|stimulus` `both` 事件、后窗 anchor 且 post 配对 `>= 3`；`reference.target_luma` 完整独立且 `code8`；所有帧参考声明 yes、无缺失字段；执行证据（§4）为 `OK`；三个观测列存在、单位正确、逐帧有效；双臂均在 post 窗口内达到连续 2 帧 `|error| <= 8.0`。

任一不满足 → `controlled_ab = unverified`、全部指标无效、`side_effect = unmeasured`。**未生效、缺读回/生效字段、矛盾配置、短序列、未对齐、缺参考、缺独立观测、稳定位自证、仅帧号相同一律不得判提升**；偏离锁定目标导致无法进入 8.0 窗口时判 `unverified`，不判提升。

### 3.2 目标判定（`backlight_subject_error`、`strategy_settle_time_ms`）

对每项 lower-is-better 目标指标：

```
gain = a - b; loss = b - a;
improved: gain >= min_abs 且 (a > 0 时 gain/a >= 0.10)
worse:    loss >= min_abs 且 (a > 0 时 loss/a >= 0.10；a == 0 时按绝对差)
否则: no_change
```

`min_abs`：`backlight_subject_error = 1.0 code8`，`strategy_settle_time_ms = 20.0 ms`；相对阈值均为 `0.10`。

- 任一目标指标 `worse` → `controlled_ab = worse`。
- 否则任一目标指标 `improved` → `controlled_ab = improved`。
- 否则 → `controlled_ab = no_significant_change`。

控制面字段只作为执行证据门槛，本身不算画质改善；`stable=yes` 不参与判定；降低 `highlight_clip_pct` 不是目标 `improved` 的来源（它只作副作用）。

### 3.3 保护区副作用（`highlight_clip_pct` 与亮部压暗）

`highlight_clip_pct` 已测得时，以下任一成立 → `side_effect = cost`（note 以 `guard_cost:` 开头并列出 `clip_cost`/`crush_cost`）：

| 触发 | 条件（项目经验阈值） |
|---|---|
| 高光剪切增加 | `highlight_clip_pct_b - highlight_clip_pct_a >= 1.0` 个百分点 |
| 压暗保护区亮部 | `highlight_luma_a - highlight_luma_b >= 8.0 code8` 且相对下降 `>= 10%`（`highlight_luma_a > 0`） |

否则 `side_effect = clean`（`guard_clean:`）。即使 `highlight_clip_pct` 下降或主体误差改善，只要压暗保护区亮部即记 `cost`，禁止用亮部压暗冒充无代价改善；若仅有副作用指标下降而目标指标无改善，则 `controlled_ab = no_significant_change` 且 `side_effect` 按规则报告。

---

## 4. 执行证据与三类结论分离

执行证据检查 `arm_a`/`arm_b` 及所有 post 配对帧的 `config_requested/config_readback/config_applied/effective/readback_ok`：

| 状态 | 条件 | `hardware_evidence`（仅 `device_record`） | `controlled_ab` |
|---|---|---|---|
| `OK` | 双臂配置字符串齐全且 `requested == readback == applied`，`effective=yes`，`readback_ok=yes`，帧与清单无冲突 | `confirmed` | 可继续评估 |
| `missing` | 任一配置字符串为空，或 `effective/readback_ok == unknown` | `unverified`（`missing_execution_evidence:...`） | `unverified` |
| `not_effective` | `effective=no`、`readback_ok=no`，或非空 `applied != requested` | `not_confirmed` | `unverified`（`execution_evidence_not_effective:...`） |
| `contradicted` | `readback != applied`、`effective=yes && readback_ok=no`、帧配置/状态与清单冲突 | `contradicted` | `unverified`（`execution_evidence_contradicted:...`） |

- 模块直调 `isp_eval_trace_eval_ae_policy` 时，`provenance != "device_record"` 一律 `hardware_evidence=unverified`（模块原因 `provenance_not_device_record:<provenance>`）；合成/占位不能判硬件有效。
- 事件未对齐/缺事件时 `hardware_evidence` 同样 `unverified`。
- **直接 API 与 CLI 最终输出**：CLI 最终报告（`isp_eval trace`）在 `log_format=valid` 且 `provenance=synthetic_selfcheck` 时无条件强制 `hardware_evidence=unverified`（原因 `synthetic_selfcheck_hardware_evidence_unverified`，覆盖模块直调原因 `provenance_not_device_record:synthetic_selfcheck`）；`log_format!=valid` 时统一为 `unverified`（原因 `log_format_not_valid:<log_format_reason>`）；`device_record` 按上表与 runner 审计给 `confirmed`/`not_confirmed`/`contradicted`/`unverified`；其他非设备来源在审计一致时保持 `unverified`（模块原因 `provenance_not_device_record:<provenance>`），若审计发现矛盾/未生效可由 runner 升级为 `contradicted`/`not_confirmed`，永不 `confirmed`。即使 `device_record` 得到 `confirmed`，也只表示声明与日志内执行字段一致，不确认真实硬件、传感器、寄存器/标定、采集来源或画质；报告 `data_note` 保留该限制。
- 三类结论独立：硬件确认不等于画质改善；缺参考可阻断 `controlled_ab` 而 device_record 执行证据仍可确认硬件。

---

## 5. 测试夹具与覆盖

`tests/trace_ae_policy/test_trace_ae_policy.c` 为纯 C11 内存构造（无文件 IO、无解析器、无设备），按 4 个 CTest 套件运行：

- `trace_ae_policy.positive`：逆光主体误差/策略稳定改善 + clean、A==B 无变化、变差、高光剪切代价、亮部压暗代价（即使剪切下降）、仅压暗亮部无目标改善判无变化 + 代价、控制字段与 `stable=yes` 不冒充改善。
- `trace_ae_policy.negative`：缺参考/present/valid/independent/missing_reason/缺 value/单位不符/越界值；缺观测列/单位不符/逐帧缺失/缺字段/帧参考声明；短序列、事件未对齐、仅事件前帧、同帧号时间错位；未稳定收敛；格式元数据/事件/参考/values/帧非法；合成来源不得确认硬件。
- `trace_ae_policy.boundary`：稳定连续 2 帧与 0ms、主体误差/稳定时间显著性阈值、高光剪切 1.0pp 边界、亮部压暗 8.0 code8 与 10% 双阈值边界、目标锁定前后评分差异、观测域 0/255 与 clip 0/100、NaN/Inf/越界、事件窗口恰好/略超、事件选择（capability/restore/A-only 忽略）。
- `trace_ae_policy.hardware`：确认、合成、未生效 not_confirmed、readback/applied 冲突 contradicted、缺 effective 字段 unverified、缺参考阻断 controlled 但 device_record 硬件确认。

---

## 6. 限制

- 只评估日志/观测规则，不认证真实 AE 策略/HDR/稳定器控制、寄存器、传感器或硬件执行；不验证 `device_record` 声明的真实性。
- 独立目标亮度与主体/亮部观测列由外部记录提供；其采集、区域对应和同源对齐由实验设计保证。
- 阈值均为项目经验值；合成自检结果不代表真机画质、闭环收益或硬件验收结论。
- 不修改公共头、`docs/contract.md`、CLI、image `run` 或其他族目录。
