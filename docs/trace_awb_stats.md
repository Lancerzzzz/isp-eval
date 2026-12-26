# A05 AWB 统计日志评估器（`awb_stats` / `isp_eval_trace_eval_awb_stats`）

本文冻结 `src/trace_awb_stats/awb_stats.c` 中 `isp_eval_trace_eval_awb_stats` 的输入约定、独立观测量、事件时间对齐、指标定义、经验阈值、判定规则、测试夹具与边界。实现只位于 `src/trace_awb_stats/**`，测试位于 `tests/trace_awb_stats/**`，文档为本文件；构建目标为静态库 `isp_eval_trace_awb_stats`（链接 `isp_eval_core`），不修改公共头、核心层、顶层 CMake 或其他模块路径。

本模块遵循 `docs/contract.md` §13（特别是 §13.1–§13.5 的 A05 行，trace schema 1），是**纯 C11、纯内存的日志评估器**：不读文件、不读 RAW、不调用 ISP SDK、不控制设备、不实现 ISP、不写报告文件；只接收解析后的 `isp_eval_trace_document`，填写 `isp_eval_trace_result`。`hardware_evidence` 仅在完整一致执行证据且 `provenance = device_record` 时可 `confirmed`；合成/自检/占位记录一律**不得**宣称硬件验收，本文全部阈值为项目经验值，不是行业标准或真机画质门限。

---

## 1. 输入约定与格式边界

| 项 | 约定 |
|---|---|
| 模块与入口 | `document->module` 必须为 `ISP_EVAL_TRACE_MODULE_AWB_STATS`；入口 `isp_eval_status isp_eval_trace_eval_awb_stats(const isp_eval_trace_document *, isp_eval_trace_result *, isp_eval_error *)`，结果 `module = ISP_EVAL_TRACE_MODULE_AWB_STATS` |
| API 误用 | `out == NULL` 返回 `ISP_EVAL_ERR_INVALID_ARG`；`document == NULL` 时先写失败安全默认结果（全 `unverified` / `unmeasured`）再返回 `ISP_EVAL_ERR_INVALID_ARG`；解析后的语义错误一律返回 `ISP_EVAL_OK` 并在结果中写明原因，绝不伪造通过 |
| 清单基本字段 | `trace_schema = 1`、`time_basis = relative_ms`；`trace_id/source/device/scene/provenance/frames_csv` 非空；`arm_a`/`arm_b` 的 `config_requested/config_readback/config_applied` 非空且 `effective/readback_ok` 为合法三态；至少 1 个 `[event.<id>]`；`sync_tolerance_ms` 为 u32 对齐容差 |
| 事件字段 | 每个事件 `id` 非空且唯一，`kind` 为 `perturbation/stimulus/restore/settle/capability/query/reference` 之一，`arm` 为 `A/B/both/none` 之一，`time_ms` 有限且有效 |
| 参考声明 | 参考 `name/kind` 非空且唯一；三态合法；`has_value` 时 `value` 有限且 `unit` 非空；`has_time_ms` 时 `time_ms` 有限；`present != yes` 或 `valid != yes` 时 `missing_reason` 必须非空（缺失为格式错误）；`present == yes` 或 `valid == yes` 时 `source` 必须非空 |
| 观测列定义 | `[values]` 的 `columns` 非空、唯一、不得覆盖 22 个核心列，`units` 与列等长且非空；`value_count <= 16` |
| 逐帧核心列 | `frame_index` 为 uint64；`arm` 只能 `A`/`B`；`time_valid=true` 且有限；同一臂 `(arm, frame_index)` 唯一且按文档顺序 `time_ms` 单调不减；`source/device/scene` 与清单一致；`config_requested/config_readback/config_applied` 非空且须为清单对应臂配置的**细化**（完全相同，或在清单配置后以 `; , | 空格 Tab /` 之一续写更多细节；否则视为冲突）；三态列合法；`event_id/event_kind/event_time_ms` 非空时与清单事件一致（事件时间容差 `1e-6 ms`）；`value_valid` 的有效单元格必须有限，不得越界声明未定义列 |
| 空帧 | `frame_count == 0` 判 `log_format = unverified`（`unverified:no_frames`），其余结论均 `unverified`、指标全无效；`frames == NULL` 且 `frame_count > 0` 判 `invalid` |
| 格式失败语义 | `log_format = invalid` 时 `controlled_ab/hardware_evidence` 必须为 `unverified`、`side_effect = unmeasured`，所有指标无效且带原因；`log_format = unverified` 同样阻断其他结论 |
| 失败安全默认 | 任何缺失有效数据、场景不触发、事件未对齐、未生效、缺独立参考、缺关键观测、`missing_fields` 非空，均明确 `unverified`，不得判提升 |

模块不信任也不读取 AWB 自身的统计/估计列（如 `awb_cct_estimate`、`awb_gain_*`、`awb_confidence`、自报稳定位）作为评分证据；它们即使出现在 `[values]` 也只作被忽略的附加列。`stable` 列仅校验三态合法性，**从不**作为对齐、独立参考、实际生效、效果或硬件执行证明。

---

## 2. 必需观测列（在清单 `[values]` 中声明，逐帧 CSV 紧随 22 核心列）

| 列名 | 单位 | 含义与来源要求 |
|---|---|---|
| `awb_chroma_error` | `code8` | 每帧**独立**中性参考测量得到的色度误差（由外部灰卡/中性色参考测量；禁止填 AWB 自身估计）。有限且 `>= 0`，负值/空值/非有限均视为无效观测 |
| `awb_stats_latency_ms` | `ms` | 每帧独立记录的 AWB 统计响应/可用延迟（外部计时/日志时间戳导出，非 AWB 自评估计）。有限且 `>= 0` |
| `neutral_cast_error` | `code8` | 每帧独立测量的残留中性色偏（作为副作用度量，防止统计路径以偏色换误差）。有限且 `>= 0` |

- 三个列名与单位必须精确匹配（区分大小写）；缺失任一列或单位不符 → `controlled_ab = unverified`（原因 `missing_observation_column:<col>` / `observation_unit_mismatch:<col>:...`），全部指标无效、副作用 `unmeasured`。
- 事后测量窗内任一帧的必需单元格为空、非有限或负值：对应指标无效并在 `invalid_reason` 写明具体帧/列；`controlled_ab` 必为 `unverified`。不以缺失值补 0，不在帧号相同的基础上配对。
- 未声明的附加列可由清单 `[values]` 声明并忽略，用于保留原始设备字段；它们不参与本模块变量/指标/判定。

---

## 3. 事件、独立参考与时间对齐

1. **触发事件**：从清单事件中按声明顺序选取第一个 `kind` 为 `perturbation` 或 `stimulus` 且 `arm = both` 的事件作为冷暖/光照切换事件 `E`（需 A/B 共享同一场景事件）。若无 `perturbation/stimulus` 事件 → `controlled_ab` 与 `hardware_evidence` 均 `unverified`，原因 `missing_perturbation_event`；若只有非 `both` 臂事件 → `event_not_shared_by_ab`。`settle/restore/query/capability/reference` 事件不能替代触发事件。
2. **时间对齐（禁止帧号巧合）**：令对齐容差 `T = sync_tolerance_ms`。每臂必须至少有一帧真实 `time_ms` 落在事件前锚窗 `[E - T, E]` 内（`pre_anchor`）、至少有一帧落在事件后锚窗 `[E, E + T]` 内（`post_anchor`），端点闭区间。任何一臂缺前/后锚 → `controlled_ab` 与 `hardware_evidence` 均 `unverified`，原因 `event_not_aligned:arm=<A|B>:missing_pre_anchor|missing_post_anchor`。配对完全基于事件相对时间；A/B 帧号是否相同、是否对齐均不参与判断。
3. **事后测量窗**：`[E, E + 5000]` ms，且若清单中存在严格晚于 `E` 的最近 `perturbation/stimulus/restore` 事件 `E_next`，测量窗在该事件前关闭（仅取 `time_ms < E_next` 的帧）；窗外的帧既不参与指标也未计入副作用。真实帧时间 `time_ms` 决定一切，`frame_index` 仅做格式唯一性校验。
4. **独立参考**：必须在清单中存在 `[reference.neutral_target]`（`name = neutral_target`），且 `present = yes && valid = yes && independent = yes`、`source` 非空、`missing_reason` 为空（或被保留并受检）。否则 `controlled_ab = unverified`（`missing_reference:neutral_target`、`reference_not_present:...`、`reference_invalid:...`、`reference_not_independent:...`、`reference_missing_reason:...`），指标全无效、副作用 `unmeasured`；不得把无目标/混合光/自证参考日志夸大为色准结论。
5. **逐帧参考证据**：事后测量窗内每一帧的 `reference_present/reference_valid/reference_independent` 必须均为 `yes` 且 `reference_missing` 为空；否则 `controlled_ab = unverified`（`reference_not_confirmed_in_frames:...` / `reference_missing_in_frames:...`）。
6. **缺失字段**：任一帧 `missing_fields` 非空（含空白字符之外内容）→ 不得判效果或硬件确认；`controlled_ab = unverified`、`hardware_evidence = unverified`。
7. **实际生效证据**：`controlled_ab` 还要求执行证据完整一致（见 §6.3）：两臂 `effective = yes`、`readback_ok = yes`，`config_readback/config_applied` 与 `config_requested` 相容，且清单与逐帧执行状态不冲突；否则 `controlled_ab = unverified`（`execution_evidence_not_complete:...`）。未生效/读回失败/未给出证据时绝不判提升。

---

## 4. 固定指标（3 项，ID/角色/方向/单位冻结）

| # | 指标 ID | role | direction | unit | 定义 |
|---|---|---|---|---|---|
| 1 | `awb_chroma_error` | `target` | `lower_is_better` | `code8` | 事后测量窗内该臂所有帧独立 `awb_chroma_error` 的算术平均（A 值 vs B 值） |
| 2 | `awb_stats_latency_ms` | `target` | `lower_is_better` | `ms` | 事后测量窗内该臂所有帧独立 `awb_stats_latency_ms` 的算术平均 |
| 3 | `neutral_cast_error` | `side_effect` | `lower_is_better` | `code8` | 事后测量窗内该臂所有帧独立 `neutral_cast_error` 的算术平均 |

- 每个指标在窗内该臂至少需 1 帧有效观测；否则该指标无效并写原因（`no_post_event_frames`、`missing_observation_value`、`invalid_observation_value` 等）。
- 有效指标 `a_value/b_value` 有限；无效指标必填 `invalid_reason`。delta 由报告层按既有 `metrics.csv` 规则输出（`b - a`），模块不写文件。
- 统计有效性体现在：必需列齐全且单位正确、事后窗观测单元格有限非负、事件/帧时间有效且对齐、独立参考与执行状态齐全；不能只看 `stable` 或盲信统计增益/自估 CCT。

---

## 5. 阈值与判定规则（项目冻结值）

代码顶部常量与本文同步：

| 常量 | 值 | 含义 |
|---|---|---|
| `AWBS_RESPONSE_WINDOW_MS` | `5000.0` | 事后测量窗上限（ms，受下一个场景事件提前截断） |
| `AWBS_TARGET_MIN_ABS_CHROMA` / `AWBS_TARGET_MIN_REL` | `0.5` / `0.10` | `awb_chroma_error` 改善/变差的最小绝对变化（code8）与相对变化（对 A 值） |
| `AWBS_TARGET_MIN_ABS_LATENCY_MS` / `AWBS_TARGET_MIN_REL` | `10.0` / `0.10` | `awb_stats_latency_ms` 的最小绝对/相对变化 |
| `AWBS_CAST_COST_ABS_CODE8` / `AWBS_CAST_COST_REL` | `0.5` / `0.10` | `neutral_cast_error` 副作用代价阈值 |
| `AWBS_TIME_EPS_MS` | `1e-6` | 事件/帧时间一致性比较容差 |
| `AWBS_REL_EPS` | `1e-12` | 阈值比较浮点容差 |

单指标分类（lower-is-better，`a` 为 A 臂、`b` 为 B 臂）：

- `gain = a - b`，若 `gain >= min_abs` 且（`a <= 0` 或 `gain >= min_rel * a`）→ `improved`；
- `loss = b - a`，若 `loss >= min_abs` 且（`a <= 0` 或 `loss >= min_rel * a`）→ `worse`；
- 否则 `no_change`。

副作用判定：若 `neutral_cast_error` 的 `b - a >= 0.5 code8` 且（`a <= 0` 或 `(b-a) >= 0.10*a`）→ `side_effect_status = cost`，否则 `clean`；`side_effect_note` 以 `neutral_cast_cost:` / `neutral_cast_clean:` 开头记录 A/B 均值与差值。指标无效时 → `unmeasured`，note `not_measured: <原因>`。

`controlled_ab` 判定顺序：

1. 全局前提（格式/事件/对齐/参考/列/逐帧参考/执行证据）不满足 → `unverified`，原因明确且指标全无效、副作用 `unmeasured`。
2. 任一 target 指标无效 → `unverified`（`target_metric_invalid:<id>:<reason>`）。
3. `side_effect == unmeasured` → `unverified`（`side_effect_not_measured:<reason>`），即使目标指标有效也不得给效果结论。
4. 两 target 指标均有效且副作用已测：
   - 任一 target 为 `worse` → `controlled_ab = worse`（`target_outcome_worse`）；
   - 否则任一 target 为 `improved` → `controlled_ab = improved`（`target_improved`）；若副作用同时为 `cost`，`side_effect_status` 独立保留 `cost`，不合并成单一结论；
   - 否则（无显著变化）：副作用 `cost` → `controlled_ab = worse`（`side_effect_cost_without_target_improvement`）；副作用 `clean` → `controlled_ab = no_significant_change`（`target_no_significant_change`）。

A 与自身对照（A/B 数据完全相同）所有 delta 为 0，必为 `no_significant_change`（副作用 `clean`），不会因 `stable=yes` 或额外自估列变成改善。

---

## 6. 三类结论与硬件执行证据

### 6.1 结论分离

`log_format`、`controlled_ab`、`hardware_evidence` 三类结论独立写入 `isp_eval_trace_result`，另有 `side_effect_status/note`；`hardware_evidence` 不会因 `controlled_ab = improved` 自动变 `confirmed`，`controlled_ab` 也不会因 `hardware_evidence = confirmed` 自动变 `improved`。

### 6.2 `log_format`

`valid` 需通过 §1 全部检查（schema/版本、模块、time_basis、元数据、事件、配置、参考声明、观测列定义、帧标识/时间顺序/唯一性/事件引用/有限观测值）。任何解析后语义违规给 `invalid` 并写原因；零帧给 `unverified`（`unverified:no_frames`）。`log_format != valid` 时其余两类必为 `unverified`、指标全无效。

### 6.3 `hardware_evidence`（仅执行证据；不使用 `stable`）

**模块直调 `isp_eval_trace_eval_awb_stats`** 只依据实际执行证据，按以下顺序：

1. `log_format != valid` → `unverified`（模块直调原因 `log_format_invalid`）。
2. 触发事件缺失/非共享/时间未对齐 → `unverified`（与 §3 相同原因）。
3. 执行证据计算（清单 A/B 与全部逐帧行）：
   - **矛盾 → `contradicted`**：任一来源在 `readback_ok = yes` 时 `config_readback` 与 `config_requested` 不相容；或 `readback_ok = yes` 时 `config_applied` 与 `config_readback` 不相容；或 `effective = yes` 时 `readback_ok = no`；或 `effective = yes` 时 `config_applied` 与 `config_requested/config_readback` 不相容；或同一臂逐帧 `effective`/`readback_ok` 与清单已知值冲突。原因 `execution_evidence_contradicted:<detail>`。
   - **明确未执行/未生效 → `not_confirmed`**：在无矛盾前提下，清单或任一帧出现 `effective = no` 或 `readback_ok = no`。原因 `execution_not_confirmed:<detail>`。
   - **缺失/未知 → `unverified`**：任一帧 `missing_fields` 非空；或清单/任一帧 `effective/readback_ok = unknown`。原因 `execution_evidence_missing:<detail>`。
   - **执行证据完整一致**：两臂清单与全部帧的配置非空且彼此相容，`effective = yes`、`readback_ok = yes`，无缺失/未知/矛盾。
4. 执行证据完整一致时：
   - `provenance = device_record` → `hardware_evidence = confirmed`，原因 `execution_evidence_confirmed:event=<id>:arms=A,B`；
   - `provenance = synthetic_selfcheck` → 必须 `unverified`，模块直调原因 `synthetic_selfcheck:cannot_confirm_hardware`；
   - 其他显式 `provenance`（非 `device_record`）→ 必须 `unverified`，模块直调原因 `provenance_not_device_record:<prov>:cannot_confirm_hardware`。
   - 注意（模块直调）：执行证据检查先于 provenance 检查，因此 `synthetic_selfcheck`/其他非 `device_record` 在出现明确矛盾或明确 `effective=no`/`readback_ok=no` 时，模块直调仍可返回负向的 `contradicted`/`not_confirmed`，但**永远不得** `confirmed`，不表述为真机硬件验收或闭环收益。
5. 只写 `readback_ok=yes` 或 `stable=yes` 不足以 `confirmed`：必须同时有真实事件时刻对齐、`effective=yes`、`readback_ok=yes`、配置读回/生效相容且无缺失字段。

**CLI 最终报告（`isp_eval trace`，由 `trace_io` runner 写出）**：

- `log_format != valid`：不调用业务求值器，`controlled_ab=unverified` 与 `hardware_evidence=unverified`，原因均为 `log_format_not_valid:<log_format_reason>`，指标无效、副作用 `unmeasured`。
- `log_format = valid` 且 `provenance = synthetic_selfcheck`：runner 无条件强制 `hardware_evidence=unverified`，原因 `synthetic_selfcheck_hardware_evidence_unverified`；即使模块直调返回 `contradicted`/`not_confirmed` 或 `synthetic_selfcheck:cannot_confirm_hardware` 也不保留，CLI 不会将合成项升级为负向结论。`controlled_ab` 仍按门控独立判断。
- `log_format = valid` 且 `provenance = device_record`：按模块/runner 审计给 `confirmed`/`not_confirmed`/`contradicted`/`unverified`；`confirmed` 仅表示声明与日志内执行字段一致，不确认真实硬件、传感器、寄存器/标定、来源或画质。
- `log_format = valid` 且其他显式非设备来源（如 `vendor_custom`）：执行证据一致时保持 `unverified`（模块原因 `provenance_not_device_record:<prov>:cannot_confirm_hardware`）；执行字段矛盾或明确未生效时可由 runner 审计升级为 `contradicted`/`not_confirmed`；永不 `confirmed`。

---

## 7. 测试夹具与覆盖

`tests/trace_awb_stats/test_trace_awb_stats.c` 为纯 C11 内存自测（不依赖 IO、不写文件、不联网、不建实时设备），由 3 个 CTest 入口运行：

- `trace_awb_stats.positive`：标准独立中性目标改善（A/B 事后均值 6→2 code8、延迟 110→70 ms、色偏 4→4）、无变化/A==B、变差、仅延迟改善、误差改善但延迟变差判变差、无目标变化但色偏代价判变差、目标改善伴副作用代价分开报告、AWB 自估列与 `stable=yes` 被忽略、不同帧号但事件时间对齐仍可评估、同帧号但时间越界判 `unverified`、对齐容差边界（900/1100 与 `T=100` 闭区间、`T=0` 事件时刻）、下一场景事件提前关闭测量窗、清单配置逐行细化、合成自检 `hardware_evidence=unverified`、`device_record` 逻辑分支模拟夹具（仅测分支，非真实设备记录）确认、其他 provenance 不确认、`stable=yes` 无法弥补缺失读回。
- `trace_awb_stats.negative`：缺 `neutral_target` 参考（无参考/未呈现/无效/非独立/混光/非空缺失原因）、缺必需观测列/单位不符、空观测值、负观测值、副作用列缺失导致 `unmeasured`、逐帧参考状态缺失/带缺失原因、`missing_fields` 非空、事件种类不触发/非共享、前后锚缺失、未生效/读回失败/矛盾/未知/帧-清单执行冲突、自估列不能替代独立测量、`stable` 自证失败等。
- `trace_awb_stats.format`：模块不匹配、schema/时基错误、各必需元数据缺失、无事件/重复事件/非法事件种类臂与时间、臂配置缺失/三态非法、参考重复/字段/缺失原因/数值单位/时间边界、观测列空名空单位/重复/覆盖核心列/超限、无帧/帧空指针、帧臂/时间非有限/时间回退/同臂帧号重复、来源/设备/场景不一致、帧配置缺失/冲突、三态非法、未知事件/事件种类与时间不一致/无事件 ID 的事件字段、非有限观测值/越界观测值、API 空指针失败安全。

所有测试夹具均为显式合成内存文档；标注 `synthetic_selfcheck` 的场景只用于工具自检，`device_record` 分支夹具仅用于验证逻辑，不代表真实设备记录或硬件验收。

---

## 8. 边界与限制

- 本模块只评估符合 trace schema 1 的**日志记录**的相对时间统计与独立中性目标证据，不是 ISP、不是 AWB 算法实现、不读 RAW/Bayer、不访问寄存器/标定/固件、不控制设备、不做闭环控制。
- 独立参考 `[reference.neutral_target]` 必须由外部提供且真实独立；缺参考、无效、非独立、混合光或来源不明日志一律 `unverified`，不得表述为色准/白平衡质量认证或真机收益。
- `awb_stats_latency_ms`、`awb_chroma_error`、`neutral_cast_error` 均要求独立测量/外部计时；AWB 自身 CCT/增益/置信度估计和 `stable` 标志不能替代它们，本模块也不对自报统计增益做盲信。
- `provenance = synthetic_selfcheck` 的日志只做链路与规则自检，**不证明真实硬件行为、不构成硬件验收、不代表真机画质或闭环收益**；`hardware_evidence = confirmed` 仅在 `device_record` 且执行证据完整一致时给出，该结论仅为日志声明证据，不验证真实硬件来源。
- 所有阈值/窗口为项目经验冻结值（非行业标准或设备规格）；换阈值需同步修改 `src/trace_awb_stats/awb_stats.c`、本文与测试断言。
- 不修改清单 schema、公共头、报告格式或其他模块路径；本模块不做 IO，不依赖 libm/第三方库/堆分配。
