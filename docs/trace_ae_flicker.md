# A03 AE 抗频闪日志评估器（`isp_eval_trace_eval_ae_flicker`）冻结分析定义

本文档冻结 `src/trace_ae_flicker` 中 `isp_eval_trace_eval_ae_flicker` 的输入约定、观测列、独立频闪光源参考、事件相对时间对齐、光照覆盖、指标定义、经验阈值、保护区副作用、硬件证据语义与失败安全规则。实现位于 `src/trace_ae_flicker/trace_ae_flicker.c`，测试位于 `tests/trace_ae_flicker/test_trace_ae_flicker.c`，构建目标为 `isp_eval_trace_ae_flicker` / `isp_eval_test_trace_ae_flicker`，CTest 名为 `trace_ae_flicker.positive`、`trace_ae_flicker.negative`、`trace_ae_flicker.boundary`、`trace_ae_flicker.hardware`。

本模块遵循 `docs/contract.md` §13（trace schema = 1），只写入独占路径 `src/trace_ae_flicker/**`、`tests/trace_ae_flicker/**`、`docs/trace_ae_flicker.md`。

**边界声明（重要）**：本模块是**纯 C11、纯内存的日志/观测评估器**，不是 ISP，不读 RAW、不打开文件、不控制设备或频闪灯。全部阈值为**项目经验值，不是行业标准或真机画质门限**。`provenance = synthetic_selfcheck` 或任何非 `device_record` 记录永远不能得到 `hardware_evidence = confirmed`；测试中的 `device_record` 夹具仅用于验证规则，不代表真实硬件记录。

---

## 1. 输入与前置校验

| 项 | 约定 |
|---|---|
| 模块与入口 | `document->module == ISP_EVAL_TRACE_MODULE_AE_FLICKER`；入口 `isp_eval_status isp_eval_trace_eval_ae_flicker(...)`；结果 `module = ISP_EVAL_TRACE_MODULE_AE_FLICKER` |
| 格式校验（`log_format`） | `trace_schema == 1`、`time_basis == "relative_ms"`、`trace_id/source/device/scene/provenance/frames_csv` 非空、`event_count >= 1`、事件 ID 非空唯一/kind 合法/time 有限/arm 合法、参考名唯一/kind/source 非空/tristate 合法/`present!=yes || valid!=yes` 时 `missing_reason` 必填/`has_value` 时 unit 非空且 value 有限、`[values]` 列名/单位非空唯一；帧必须非空、arm A/B、time 有限、tristate 合法、source/device/scene 与清单一致、`(arm, frame_index)` 唯一、同 arm 时间单调不减、事件字段与清单一致。任何格式违规 → `log_format = invalid`，全部指标无效，`controlled_ab`/`hardware_evidence` 均 `unverified`，`side_effect = unmeasured` |
| 必需独立参考 | 名称精确为 `flicker_source`（`reference.flicker_source`）；必须 `present=yes && valid=yes && independent=yes`、`missing_reason` 为空、`source` 非空、`has_value` 频率有限且 `> 0`、`unit == "Hz"`、`has_time_ms` 且时间有限，并且参考时间与所选场景事件时间之差 `<= sync_tolerance_ms`（否则 `reference_time_unaligned:flicker_source:...`）。缺失/无效/非独立/缺频率/缺单位或时间/未对齐 → `controlled_ab = unverified` |
| 频闪场景事件 | 至少存在一个 kind 属于 `perturbation | stimulus | reference` 且 `arm = "both"` 的事件（按清单顺序取第一个）；缺失 → `controlled_ab` 与 `hardware_evidence` 均 `unverified`（`missing_required_event:kind=perturbation|stimulus|reference:arm=both`） |
| 事件相对时间对齐 | 窗口由 `sync_tolerance_ms` 固定；A/B 帧**按 `time_ms` 最近时间配对**（双指针，`|tA-tB| <= tolerance`），配对时间为两帧时间均值；**禁止帧号相同判同步**。post 配对为 `t_pair >= event.time_ms`；至少 1 个 post 配对落在 `[event.time_ms, event.time_ms + tolerance]`，否则 `event_not_aligned` |
| 光照覆盖 | post 配对至少 `4` 对（`AE_FLICKER_MIN_POST_PAIRS = 4`），且首末 post 配对时间跨度 `>= 2.0 * 1000.0 / frequency_hz` 毫秒（至少 2 个频闪周期）；不足 → `controlled_ab = unverified`（`insufficient_illumination_coverage:...` 或 `short_sequence:...`） |
| 观测列（`[values]`） | 必须声明且单位精确匹配：`ae_flicker_band_luma`（`code8`，频闪带/条带区域逐帧平均亮度）、`ae_flicker_stripe_delta`（`code8`，帧内相邻条带平均亮度差代理，空间条纹对比）、`ae_flicker_update_latency_ms`（`ms`，逐帧抗频闪更新延迟）、`ae_flicker_underexposure_pct`（`%`，保护区欠曝像素比例）。按名称解析，缺列/单位不符/逐帧缺失/NaN/Inf/越界（luma 与 stripe `[0,255]`、latency `>=0`、pct `[0,100]`）→ `controlled_ab = unverified` |
| 独立观察量 | 只依据上述独立观测列评估，不接受仅凭 `stable=yes` 或控制字段自证；`ae_flicker_band_luma` 均值必须 `>= 4.0 code8`，否则 `degenerate_flicker_band:arm=...` 拒绝（防止压暗到近黑骗取相对幅度下降） |
| 帧级参考/缺失字段 | 所有帧 `reference_present/reference_valid/reference_independent` 必须均为 `yes`、`reference_missing` 为空、`missing_fields` 为空；否则 `controlled_ab = unverified` |
| 流式与内存 | 只读 `document` 与 `frames`，零堆分配、不访问文件/设备、不使用 libm；仅有限 double 与溢出检查 |
| 失败语义 | API 误用/内部加指标失败返回非 OK 错误；其余语义证据不足返回 `ISP_EVAL_OK` + `unverified` + 原因，绝不判 `improved` |

---

## 2. 冻结指标（固定 3 项，ID/角色/方向/单位冻结）

| # | 指标 ID | role | direction | unit | 定义 |
|---|---|---|---|---|---|
| 1 | `flicker_band_amplitude` | `target` | `lower_is_better` | `%` | 对每个 arm，记 post 配对上 `ae_flicker_band_luma` 均值 `mean_b`、最小/最大 `min_b/max_b`、`ae_flicker_stripe_delta` 均值 `mean_stripe`；`temporal_pct = (max_b - min_b) / mean_b * 100`，`stripe_pct = mean_stripe / mean_b * 100`，取 `max(temporal_pct, stripe_pct)`。同时覆盖时间波动与空间条纹 |
| 2 | `flicker_update_latency_ms` | `target` | `lower_is_better` | `ms` | post 配对集合上 `mean(ae_flicker_update_latency_ms)`，A/B 各值 |
| 3 | `underexposure_pct` | `side_effect` | `lower_is_better` | `%` | post 配对集合上保护区 `mean(ae_flicker_underexposure_pct)`，A/B 各值 |

有效指标必须有限；无效指标必填 `invalid_reason`。`delta = b - a` 由 core 统一报告。

---

## 3. 判定规则与经验阈值

### 3.1 证据门

必须先全部满足：`log_format == valid`；合法频闪事件 + 后窗 anchor + post 配对 `>= 4`；`reference.flicker_source` 完整独立、频率 `>0` 且 unit `Hz`、带时间戳并与事件对齐；光照覆盖 `>= 2` 个频闪周期；所有帧参考声明 yes、无缺失字段；执行证据（§4）为 `OK`；四个观测列齐全、单位正确、逐帧有效；双臂 `mean(ae_flicker_band_luma) >= 4.0 code8`。

任一不满足 → `controlled_ab = unverified`、全部指标无效、`side_effect = unmeasured`。

### 3.2 目标判定（`flicker_band_amplitude`、`flicker_update_latency_ms`）

对每项 lower-is-better 目标指标：

```
gain = a - b; loss = b - a;
improved: gain >= min_abs 且 (a > 0 时 gain/a >= 0.10)
worse:    loss >= min_abs 且 (a > 0 时 loss/a >= 0.10；a == 0 时按绝对差)
否则: no_change
```

`min_abs`：`flicker_band_amplitude = 1.0` 个百分点，`flicker_update_latency_ms = 1.0 ms`；相对阈值均为 `0.10`。

- 任一目标指标 `worse` → `controlled_ab = worse`。
- 否则任一目标指标 `improved` → `controlled_ab = improved`。
- 否则 → `controlled_ab = no_significant_change`。

幅度同时取时间波动与空间条纹较大者：只压时间波动但条纹仍在时不会虚报改善；`stable=yes` 不参与任何判定。

### 3.3 保护区副作用（`underexposure_pct` 与亮度下降）

`underexposure_pct` 已测得时，以下任一成立 → `side_effect = cost`（note 以 `guard_cost:` 开头并列出 `under_cost`/`drop_cost`）：

| 触发 | 条件（项目经验阈值） |
|---|---|
| 欠曝增加 | `underexposure_pct_b - underexposure_pct_a >= 1.0` 个百分点 |
| 压低频闪带亮度 | `mean_band_a - mean_band_b >= 8.0 code8` 且相对下降 `>= 20%` |

否则 `side_effect = clean`（`guard_clean:`）。目标改善但欠曝/压暗代价仍分别报告 `controlled_ab = improved` 与 `side_effect = cost`。

---

## 4. 执行证据与三类结论分离

执行证据检查 `arm_a`/`arm_b` 及所有 post 配对帧的 `config_requested/config_readback/config_applied/effective/readback_ok`：

| 状态 | 条件 | `hardware_evidence`（仅 `device_record`） | `controlled_ab` |
|---|---|---|---|
| `OK` | 双臂配置字符串齐全且 `requested == readback == applied`，`effective=yes`，`readback_ok=yes`，帧与清单无冲突 | `confirmed` | 可继续评估 |
| `missing` | 任一配置字符串为空，或 `effective/readback_ok == unknown` | `unverified`（`missing_execution_evidence:...`） | `unverified` |
| `not_effective` | `effective=no`、`readback_ok=no`，或非空 `applied != requested` | `not_confirmed` | `unverified`（`execution_evidence_not_effective:...`） |
| `contradicted` | `readback != applied`、`effective=yes && readback_ok=no`、帧配置/状态与清单冲突 | `contradicted` | `unverified`（`execution_evidence_contradicted:...`） |

- 模块直调 `isp_eval_trace_eval_ae_flicker` 时，`provenance != "device_record"` 一律 `hardware_evidence=unverified`（模块原因 `provenance_not_device_record:<provenance>`）；合成/占位不能判硬件有效。
- 事件未对齐/缺事件/缺参考/短序列可分别阻断对应结论；`hardware_evidence` 不因 `controlled_ab = improved` 自动确认。
- **直接 API 与 CLI 最终输出**：CLI 最终报告（`isp_eval trace`）在 `log_format=valid` 且 `provenance=synthetic_selfcheck` 时无条件强制 `hardware_evidence=unverified`（原因 `synthetic_selfcheck_hardware_evidence_unverified`，覆盖模块直调原因 `provenance_not_device_record:synthetic_selfcheck`）；`log_format!=valid` 时统一为 `unverified`（原因 `log_format_not_valid:<log_format_reason>`）；`device_record` 按上表与 runner 审计给 `confirmed`/`not_confirmed`/`contradicted`/`unverified`；其他非设备来源在审计一致时保持 `unverified`（模块原因 `provenance_not_device_record:<provenance>`），若审计发现矛盾/未生效可由 runner 升级为 `contradicted`/`not_confirmed`，永不 `confirmed`。即使 `device_record` 得到 `confirmed`，也只表示声明与日志内执行字段一致，不确认真实硬件、传感器、频闪光源、寄存器/标定、采集来源或画质；报告 `data_note` 保留该限制。

---

## 5. 测试夹具与覆盖

`tests/trace_ae_flicker/test_trace_ae_flicker.c` 为纯 C11 内存构造（无文件 IO、无解析器、无设备），按 4 个 CTest 套件运行：

- `trace_ae_flicker.positive`：时间波动 + 条纹 + 延迟改善/clean、A==B 无变化、变差、恒定时间但条纹主导的幅度改善、仅降时间波动但条纹恶化判差、欠曝代价、压暗频闪带代价、合成来源不确认硬件、`stable=yes` 不自证。
- `trace_ae_flicker.negative`：缺参考/present/valid/independent/missing_reason/缺 value/单位不符/频率 0 或负/缺时间/时间未对齐；光照覆盖不足（不足 2 周期）与恰好覆盖；短序列、事件未对齐、仅事件前帧、同帧号时间错位；缺观测列/单位不符/逐帧缺失/缺字段/帧参考声明；频闪带均光 `<4.0` 退化；格式元数据/事件/参考/values/帧非法。
- `trace_ae_flicker.boundary`：幅度显著性阈值与相对阈值、延迟阈值、频闪带均值 4.0 边界、观测数值域与 NaN/Inf/越界、延迟聚合溢出、时间对齐窗口恰好/略超、A/B 时间差恰好容差、参考时间容差边界、高频短覆盖边界。
- `trace_ae_flicker.hardware`：确认、合成、未生效 not_confirmed、effective=yes 无 readback contradicted、缺字段 unverified、缺参考阻断 controlled 但 device_record 硬件确认。

---

## 6. 限制

- 只评估日志/观测规则，不认证真实抗频闪控制、曝光/增益策略、寄存器、传感器或频闪灯硬件；不验证 `device_record` 声明的真实性。
- 频闪频率、时间戳、带/条带观测列由外部独立记录提供；其采集与同源对齐由实验设计保证。
- 阈值均为项目经验值；合成自检结果不代表真机画质、闭环收益或硬件验收结论。
- 不修改公共头、`docs/contract.md`、CLI、image `run` 或其他族目录。
