# I07 RGBIR 离线设备日志评估器（`isp_eval_trace_eval_rgbir`）

本文冻结 `src/trace_rgbir` 中 `isp_eval_trace_eval_rgbir` 的输入约定、证据判定顺序、指标定义、单位、阈值、防误判规则与限制。实现位于 `src/trace_rgbir/trace_rgbir.c`，测试位于 `tests/trace_rgbir/test_trace_rgbir.c`，构建目标 `isp_eval_trace_rgbir` / `isp_eval_test_trace_rgbir`，CTest 名 `trace_rgbir.evaluator`。本实现位于 `src/trace_rgbir/**`、`tests/trace_rgbir/**`、`docs/trace_rgbir.md`，不修改公共头、顶层 CMake、其他族、CLI、解析 runner 或报告层。

> **定位与红线**：本模块是**能力/硬件证据检查器**，不是 ISP、不读 RAW、不控制设备、不生成或修改像素。它始终不宣称画质提升：`controlled_ab` **恒为 `unverified`**（格式有效时原因 `capability_only_unverified`），即使独立观测列显示 IR 泄漏/偏色下降也不改判改善；`provenance = synthetic_selfcheck` 或任何非 `device_record` 记录**绝不能**得到 `hardware_evidence = confirmed`。测试/生成器中的合成夹具只用于验证逻辑，不代表真实设备日志或真机画质验收。
>
> **防伪约束**：禁止仅凭设备/来源/场景/用例名含 `rgbir`、配置或说明文本含 `IR`/`RGBIR`/`Bayer`、或缺少观测列时的推测就给出硬件确认。自由文本（`device/trace_id/scene/source`、`config_*`、`description`、`reference.expected`、事件说明等）**只作格式/追溯元数据，不作任何正向证据，也不解析为 RGBIR/Bayer/IR 照明判定**；能力、照明读回、普通模式污染必须来自 `[values]` 中显式声明的结构化观测列，且硬件确认同时要求实际执行证据、独立 `hardware_spec` 参考和事件相对时间对齐。

---

## 1. 输入范围与前提

| 项 | 约定 |
|---|---|
| 入口函数 | `isp_eval_status isp_eval_trace_eval_rgbir(const isp_eval_trace_document *document, isp_eval_trace_result *out, isp_eval_error *err)`，结果 `module = ISP_EVAL_TRACE_MODULE_RGBIR`（trace token `rgbir`，族 ID `I07`） |
| 输入模型 | 纯内存 `isp_eval_trace_document`（由 `trace_io` 解析后传入，或测试直接构造）；不分配堆、不读写文件、不联网、标准 C 库；不调用 `libm` |
| 空参数 | `out == NULL` 或 `document == NULL` 返回 `ISP_EVAL_ERR_INVALID_ARG`（API 误用）；其余可解析语义问题返回 `ISP_EVAL_OK` + 保守结论与原因 |
| 模块标志 | 公共表固定 `LOG_FORMAT | HARDWARE_EVIDENCE | CAPABILITY_ONLY | SENSOR`，无 `CONTROLLED_AB`；`controlled_ab` 恒 `unverified` |
| 必需独立参考 | `reference.hardware_spec`：独立硬件规格 / IR 能力与照明记录。按引用节名 `hardware_spec` 或 `kind = hardware_spec` 查找（兼容 `trace_io` 的 `reference.` 前缀 name）；必须 `present = yes`、`valid = yes`、`independent = yes`、`source` 非空且 `missing_reason` 为空才可用于硬件证据。可选结构化 `value` 仅在 `unit = flag` 时解释为 0/1 能力规格值，否则不解释 |
| 输入格式 | 固定 `trace_schema = 1`、`time_basis = relative_ms`、`sync_tolerance_ms`（u32）、`frames_csv`、`[trace]` 元数据、`[arm_a]`/`[arm_b]` 配置、至少一个 `[event.<id>]`、逐帧 CSV 核心 22 列与 `[values]` 观测列已由调用方解析到 document；本模块只检查 document 内一致性 |

### 1.1 A/B 语义与普通 Bayer 区分

- A 臂为基线（通常普通 Bayer / IR 关闭），B 臂为候选（RGBIR 传感器与红外照明开启）。本模块只判断**能力与执行证据**，不以 A/B 图像质量收益计分。
- **普通 Bayer 区分只看结构化能力标志**：B 臂 `ir_capability_flag = 0` 一律不确认硬件证据，`hardware_evidence = unverified`，原因 `no_ir_capability:ordinary_bayer`；即使设备名、`trace_id`、`scene`、`config_*` 或 `reference.expected` 文本写了 `rgbir`/`IR` 也不改变该判定。
- 显式伪造名称/文本（如 `device = rgbir-fake-board`、`config = sensor=rgbir;ir_illumination=on`、`expected = rgbir_sensor_ir_capability_850nm_spec`）在缺少结构化观测列时只能保持 `unverified`，绝不能作为确认依据；结构化字段齐全且一致时，设备名/文本也不参与加减分。

### 1.2 `[values]` 结构化观测列（必需输入）

公共契约 §13.5.2 规定 I07 三列真实逐帧原始观测列；本模块按列名匹配（首选精确名称，兼容少量同义列名；别名同样必须是结构化观测列）：

| 契约指标 | 首选观测列名 | 兼容别名 |
|---|---|---|
| `ir_capability_flag` | `ir_capability_flag` | `ir_capability`、`rgbir_capability_flag`、`rgbir_capability` |
| `ir_illumination_readback_flag` | `ir_illumination_readback_flag` | `ir_illumination_flag`、`ir_illumination_readback`、`ir_illumination` |
| `normal_mode_contamination_flag` | `normal_mode_contamination_flag` | `normal_mode_contamination`、`ir_contamination_flag`、`ir_contamination` |

- 三列单位必须声明为精确 `flag`（区分大小写）；否则对应指标无效，原因 `unit_mismatch:<col>:expected=flag:got=<unit>`。
- 三个 flag 列在**同一臂所有有效帧必须各自一致**（只能 0 或 1；前 0 后 1 等不一致 → 对应指标无效 `inconsistent_flag_values:<col>:arm=<A/B>`）。缺失或非法单元格按缺失处理，不补 0、不复制帧、不推导。
- **缺列不推导**：任一必需观测列未声明时，对应指标无效（`missing_value:<metric>`），硬件证据只能 `unverified`（`missing_evidence:<metric>:<reason>`），文本/设备名/能力事件/独立规格均不能替代该列。`normal_mode_contamination_flag` 缺列时污染副作用不可测（`side_effect = unmeasured`）。
- 附加测量列（`[values]` 中三列之外）可按名保留并量化（见 §2.2），但不得替代三个必需列，也不得替代必需列参与硬件确认。

### 1.3 独立测量列与主收益/副作用（任务扩展）

- 对 `[values]` 中除三个契约 flag 列之外的每一列，在 A/B 帧上有合法数值时输出同名附加指标（最多 16 项指标总上限，三个契约指标优先，其余按 `[values]` 声明顺序加入）。
- 附加指标单位采用清单 `[values] units` 声明的非空单位（公共契约未冻结名称的测量列由清单显式声明，同用例可比较，不跨清单假设单位语义）。
- 数值列对每臂所有可用帧取算术平均作为 A/B 值；附加 `flag` 单位列按 0/1 且同臂一致校验。
- **角色/方向启发式**（仅用于已声明的附加测量列名，不用于硬件证据）：
  - 含 `contam/loss/noise/artifact/cost/degrade/drop/penalty` → `role = side_effect`；否则含 `leak/cast/chroma/benefit/gain/improv`、前缀 `ir_` 或含 `infrared` → `role = target`；其余保守归 `side_effect`。
  - 单位为 `flag` → `direction = none`；名称含 `error/leak/cast/loss/noise/contam/artifact/cost/degrade/drop` → `lower_is_better`；含 `snr/benefit/gain/improv/preserve/retain` → `higher_is_better`；其余 `none`。
- 因此 `ir_leakage`、`color_cast` 等主收益测量作为 `target` 指标给出 A/B 与差值，`visible_loss`、`noise` 等副作用测量作为 `side_effect` 指标；但**无论这些数值是否改善，`controlled_ab` 恒 `unverified`**，不生成画质提升结论。无对应列时不伪造数值；无法支持的结论在无效原因或副作用 note 中写明。

---

## 2. 指标与单位（公共契约最小集 + 可选独立测量）

### 2.1 公共契约必需指标（恒输出三项）

| # | 指标 ID | role | direction | unit | 定义 |
|---|---|---|---|---|---|
| 1 | `ir_capability_flag` | `target` | `none` | `flag` | 专用 RGBIR 传感器能力标志（0/1）。A/B 取各臂全部有效帧的一致值；0 表示普通 Bayer 或无专用 IR 能力，1 表示具备专用 RGBIR 能力。`none` 表示能力/执行标记而非画质奖励 |
| 2 | `ir_illumination_readback_flag` | `target` | `none` | `flag` | 红外照明读回确认标志（0/1）。1 表示 IR 照明读回证据成立；0 表示未确认/关闭。`none` 表示执行证据标记而非画质奖励 |
| 3 | `normal_mode_contamination_flag` | `side_effect` | `lower_is_better` | `flag` | 普通可见光模式污染/IR 泄漏污染标志（0 = 未观察到污染，1 = 观察到污染）。唯一必需副作用指标 |

- 有效指标必须 `a_value/b_value` 为有限 `double`；`flag` 指标域严格为 `{0, 1}`，不使用其他有限数值兜底；无效指标必须带非空 `invalid_reason`。
- 公共契约只冻结上述三项最小指标 ID/角色/方向/单位；附加测量指标 ID 由清单列名声明，单位由清单声明。

### 2.2 附加观测指标（声明了非契约观测列时输出）

| 项 | 约定 |
|---|---|
| ID | 与 `[values] columns` 中该列名完全相同 |
| role/direction | 按 §1.3 名称启发式；无法判断时 `side_effect` + `none` |
| unit | 该列清单声明的非空单位；`flag` 单位列按 flag 规则校验 |
| A/B 值 | 每臂可用帧算术平均（至少每臂 1 帧）；`flag` 列要求每臂一致且只为 0/1 |
| 无效条件 | 缺臂/缺帧值（`missing_value:<name>:arm=A/B`）、帧 `missing_fields` 非空导致无可用帧（`missing_fields:<name>:arm=...`）、flag 非 0/1（`invalid_flag_value`）、同臂 flag 冲突（`inconsistent_flag_values`）、均值或差值非有限（`non_finite_aggregate` / `numeric_range_overflow`） |
| 上限 | 总指标数上限 16；三个契约指标优先，其余按 `[values]` 顺序加入 |

### 2.3 帧选择、缺失与聚合规则

- 指标提取跳过 `frame.missing_fields` 非空的帧（其值不参与平均/一致性判定，不补数）；若因此某臂无可用值，指标无效（`missing_fields:<col>:arm=<A/B>` 或 `missing_value:<col>:arm=<A/B>`）。
- 多帧同臂数值列取算术平均；flag 列所有可用帧必须一致（0 或 1），冲突即指标无效，不做多数表决或择一。
- 不做任何“复制帧”“补 0”“默认通过”；无效指标必须带非空 `invalid_reason`。

---

## 3. 冻结判定规则

### 3.1 `log_format`（依据 document 的解析后可检查一致性）

`log_format` 只取 `valid` 或 `invalid`（发现任一违规即 `invalid`，原因写首个违规）。

检查清单：
1. `trace_schema == 1`；`module == rgbir`；计数字段不超上限（事件 16 / 参考 8 / 观测列 16）；`frame_count > 0` 时 `frames != NULL`。
2. 所有固定字符字段在容量内含 NUL（防畸形内存越界）；必需元数据非空：`trace_id/source/device/scene/provenance/time_basis/frames_csv`；`time_basis == relative_ms`；元数据无控制字符。
3. 事件：至少 1 个；`id` 非空且唯一；`kind` ∈ `perturbation|stimulus|restore|settle|capability|query|reference`；`time_valid` 为真且 `time_ms` 有限；`arm` ∈ `A|B|both|none`。
4. 参考：`name/kind` 非空且 `name` 唯一；`present` 必须为 `yes|no`；`valid/independent` 为合法三态；`present=yes` 时 `source` 非空；`present!=yes || valid!=yes` 时 `missing_reason` 必须非空；有 `value` 时数值有限且 `unit` 非空；有 `time_ms` 时数值有限。
5. A/B 臂配置键 `config_requested/config_readback/config_applied` 非空；`effective/readback_ok` 为合法三态（`unknown` 允许，后续按缺失证据处理）。
6. `[values]` 列定义：`name/unit` 非空；列名唯一；不得覆盖 22 个核心列名。
7. 逐帧：`arm` 必须为 `A` 或 `B`；`source/device/scene` 非空且与清单完全一致；`config_requested/config_readback/config_applied` 非空；各三态字段值域合法；`time_valid` 为真且 `time_ms` 有限；同臂 `time_ms` 单调不减（`(arm, frame_index)` 唯一；同臂允许相等，禁止回退）；允许有限负相对时间（契约只要求有限，不要求非负）。注：本检查按每臂时间单调，不假设 A/B 行交错顺序。
8. 事件引用：帧 `event_id` 非空时必须在清单事件中存在；`event_kind` 非空时必须与对应事件一致；`event_time_ms` 非空（`event_time_valid`）时必须有限且与事件时间一致（相对/绝对误差 ≤ 1e-9）；`event_id` 为空但给出 `event_kind`/`event_time_ms` 时也必须能匹配到清单事件。
9. 观测值：`value_valid[i]` 为真时 `values[i]` 必须有限（NaN/Inf 为格式错误）。

- `log_format = invalid` 时：`controlled_ab`、`hardware_evidence` 均为 `unverified`，原因以 `log_format_invalid:<detail>` 开头；三个必需指标全部无效（同一原因）；`side_effect = unmeasured`，note 非空。
- `log_format = valid` 时：`log_format_reason = format_ok`。

### 3.2 时间对齐（禁止帧号巧合）

- `sync_tolerance_ms` 固定相对时间窗口；判定使用 `|frame.time_ms - event.time_ms| <= sync_tolerance_ms`（含 1e-9 ms 浮点容差，边界含等号）。
- 帧 `event_id` 非空时只按该事件对齐，且事件 `arm` 必须与帧臂兼容（`A`/`B` 匹配自身，`both`/`none` 兼容两臂）；`event_id` 为空时可在所有臂兼容事件中找落入时间窗者。
- **A/B 帧号相同不是同步证据**；本模块从不读取“帧号相同”作为对齐依据。
- 事件 `arm` 不兼容（如 `capability` 事件只写 `arm = A`）时，B 帧不算对齐到该能力事件。

### 3.3 证据判定顺序（`hardware_evidence`）

判定顺序固定（先结构化矛盾、再明确未执行、再缺证据/缺列，最后才可确认）：

1. `log_format != valid` → `unverified`，原因 `log_format_invalid:<detail>`。
2. `provenance != device_record` → `unverified`：
   - `synthetic_selfcheck` → `synthetic_selfcheck_not_hardware_evidence`（模块直调原因；合成记录禁止标为硬件验证，但其合法一致的观测列仍正常计算指标/副作用）；
   - 其他非空显式值 → `provenance_not_device_record:<value>`（模块直调原因）。
3. 必需参考 `reference.hardware_spec` 语义门槛：缺失 / `present!=yes` → `missing_reference:hardware_spec[:reason]`；`valid!=yes` → `invalid_reference:hardware_spec[:reason/state]`；`independent!=yes` → `non_independent_reference:hardware_spec` 或 `reference_independence_unknown:hardware_spec`；`missing_reason` 非空 → `reference_missing_reason:hardware_spec:<reason>`；`unit=flag` 且 `value` 非 0/1 → `invalid_reference_value:hardware_spec:flag_not_0_or_1`。以上均 `unverified`。
4. 至少各有 1 条 A 帧与 B 帧，否则 `unverified`（`missing_arm_frames:A/B`）。
5. **结构化矛盾证据 → `contradicted`**（优先于缺失/未执行）：
   - A/B 臂或对齐 B 帧的 `config_applied != config_readback`（`contradiction:config_applied_readback_mismatch[:frame]`）；
   - A/B 臂或对齐 B 帧 `effective = yes` 且 `readback_ok = no`（`contradiction:effective_yes_but_readback_ok_no:arm|frame`）；
   - 观测的 B 臂 `ir_illumination_readback_flag = 1` 但 B 臂或对齐 B 帧 `effective = no`（`contradiction:illumination_readback_on_but_config_not_effective`）；
   - 独立 `hardware_spec` 的结构化 `unit=flag value=0` 与 B 臂能力或照明 flag=1 冲突（`contradiction:hardware_spec_flag_0_vs_ir_capability_flag_1` / `..._vs_ir_illumination_flag_1`）；
   - 独立 `hardware_spec` 的结构化 `unit=flag value=1` 与 B 臂能力 flag=0 冲突（`contradiction:hardware_spec_flag_1_vs_ir_capability_flag_0`）。
   - 自由文本不参与任何矛盾判定（不扫描 `bayer`/`rgbir`/`ir_illumination` 等字样）。
6. **明确未执行 → `not_confirmed`**：无上述矛盾时，`arm_a.effective = no`、`arm_b.effective = no` 或对齐 B 帧 `effective = no`，原因 `config_not_effective:arm_a|arm_b|frame`。
7. **缺失/不成立证据 → `unverified`**（顺序如下）：
   - 能力指标无效（含缺列/缺值/单位不符/不一致/越界）→ `missing_evidence:ir_capability_flag:<reason>`；
   - B 能力标志为 0 → `no_ir_capability:ordinary_bayer`；
   - 照明指标无效（含缺列/缺值/单位不符/不一致/越界）→ `missing_evidence:ir_illumination_readback_flag:<reason>`；
   - B 照明读回标志为 0 → `ir_illumination_not_confirmed:flag=0`；
   - 污染指标无效/缺列 → `missing_evidence:normal_mode_contamination_flag:<reason>`（硬件确认同样必须具有结构化污染字段；污染 B=1 属已测代价不阻止硬件证据本身，但缺列/无效必阻止确认）；
   - 没有任何 `kind = capability` 事件 → `missing_capability_log:no_capability_event`；
   - 没有对齐到任一兼容事件的 B 帧 → `events_not_aligned:no_aligned_b_frame`；
   - 有 `capability` 事件但没有 B 帧对齐到该能力事件 → `capability_event_not_aligned:<event_id>`；
   - A/B 臂或对齐 B 帧 `effective/readback_ok = unknown` → `missing_execution_evidence:...`；`readback_ok = no` 且 `effective = unknown` → `readback_failed:...`；
   - 对齐 B 帧 `missing_fields` 非空 → `frame_missing_fields:<fields>`；对齐 B 帧缺少任一必需结构化观测值（即使其它未对齐帧有值）→ `frame_missing_structured_value:frame=<frame_index>`；
   - 对齐 B 帧 `reference_missing` 非空 → `frame_reference_missing:<reason>`；帧参考三态全 `unknown` 时沿用清单 `reference.hardware_spec` 的有效声明；任一显式 `no` → `frame_reference_unavailable:frame=<idx>`；混合未知 → `frame_reference_state_unknown:frame=<idx>`。
8. **只有全部满足才 `confirmed`**：`log_format=valid`、`provenance=device_record`、独立 `hardware_spec` 参考全部语义有效、三个结构化观测指标全部有效且同臂一致、B 能力与照明读回均为 1、存在对齐 B 帧的 `capability` 事件、对齐 B 帧三列结构化值/执行/参考证据齐全、无缺失字段/矛盾/未生效；原因 `confirmed:device_record:ir_capability:ir_illumination_readback:independent_hardware_spec:events_aligned`。

- `stable = yes` 只是输入标志，不参与确认、对齐或证据门槛；只写 `stable=yes` 或 `readback_ok=yes` 而无三列结构化值、能力事件对齐、独立参考与执行证据的日志保持 `unverified`。
- `controlled_ab` 在 `log_format=valid` 时恒 `unverified`、原因 `capability_only_unverified`；格式无效时原因随 `log_format_invalid:<detail>`。不存在任何分支输出 `improved` 或质量“全面改善”。

**直接 API 与 CLI 最终输出**：以上为模块直调 `isp_eval_trace_eval_rgbir` 的判定与模块级原因。CLI 最终报告（`isp_eval trace`，由 `trace_io` runner 写出）在 `log_format=valid` 时对 `provenance=synthetic_selfcheck` 无条件强制 `hardware_evidence=unverified`，原因 `synthetic_selfcheck_hardware_evidence_unverified`（不保留模块直调原因 `synthetic_selfcheck_not_hardware_evidence`）；`log_format!=valid` 时由 runner 统一为 `unverified`、原因 `log_format_not_valid:<log_format_reason>`；`device_record` 按上述结构化证据与 runner 审计给 `confirmed`/`not_confirmed`/`contradicted`/`unverified`；其他非设备来源可由 runner 审计升级为 `contradicted`/`not_confirmed`，一致证据下保持 `unverified`（模块原因 `provenance_not_device_record:<value>`），永不 `confirmed`。即使 `device_record` 得到 `confirmed`，也只表示声明与日志内结构化观测/执行/参考字段一致，不确认真实传感器、IR 滤光/照明、采集来源或画质。
- 自由文本（设备名/来源/场景名/config/description/reference.expected）**不作正向证据**；忽略这些文本不会为硬件确认加分或减分。公共 trace schema 尚无专用 `sensor_type` 等结构化枚举字段，因此本模块以“三列结构化观测 + 结构化硬件规格状态/flag 值 + 实际执行/对齐字段”作为现有契约下的保守替代，不以字符串猜测补齐。

---

## 4. 副作用（`side_effect_status` / `side_effect_note`）

- 契约副作用指标 `normal_mode_contamination_flag` **有效**时：
  - B 为 1 → `cost`；
  - B 为 0 → `clean`；
  - 其它声明的 `side_effect` 附加指标（如 `visible_loss`、`noise`）有效且超过代价阈值（`threshold = max(1e-9, 0.01 * max(|A|, |B|))`；`lower_is_better` 时 `B-A > threshold`，`higher_is_better` 时 `A-B > threshold`）也记为代价 → `cost`；
  - 否则 `clean`。
- 契约副作用指标 `normal_mode_contamination_flag` **无效/缺列/不一致**时：`side_effect_status = unmeasured`（即使附加副作用列给出数值，也只在 note 中作为附加观测写明，不把契约副作用状态改为 clean/cost，避免缺列回退）；note 必须以 `not_measured:` 开头并写明污染指标未测原因。
- note 恒非空，前缀分别为 `side_effect_cost: `、`side_effect_clean: `、`not_measured: `；格式无效时为 `not_measured: log_format_invalid:<detail>`。

---

## 5. 数值边界、失败安全与测试覆盖

- 数值边界：flag 严格 0/1；NaN/Inf 观测值或时间/参考值触发 `log_format=invalid`；极端有限值聚合溢出或 `b-a` 溢出使对应指标 `invalid`（不产生非有限指标值）；`frame_index` 支持完整 `uint64`（含 `UINT64_MAX`）且不溢出格式化；时间容差边界含等号；`sync_tolerance_ms = 0` 要求精确相对时间匹配；空帧/缺臂/缺值/缺失字段/缺列均无效且 `unverified`/`unmeasured`。
- 失败安全：任何无法成立的情况返回 `ISP_EVAL_OK` + 保守结论（不崩溃、不伪造通过）；只有 `out/document == NULL` 返回 API 错误。无堆分配、无文件 IO。
- 测试（纯内存，无文件/解析器/硬件）：`tests/trace_rgbir/test_trace_rgbir.c` 覆盖：
  - 真实结构化证据正例（三列观测 + 能力事件 + 独立 `hardware_spec` 有效 + 执行/对齐齐全；含 `reference.` 前缀参考名兼容）；
  - **伪名称/伪文本回归**（`trace_id/source/device/scene` 全含 `rgbir`、config 含 `sensor=rgbir;ir_illumination=on`、`expected` 含 `rgbir...`、规格 flag=1，但无观测列 → 指标全无效、硬件 `unverified`，不确认；同名文本下只有结构化列齐全才 `confirmed`）；
  - **缺列回归**（分别缺 capability/illumination/contamination 列、全部缺列 → 对应指标 `missing_value`，硬件 `unverified` 并指出缺哪项结构化证据，缺污染列时副作用 `unmeasured`，不推导不确认）；
  - 普通 Bayer（结构化能力=0，即使文本/名称声称 RGBIR/IR → `no_ir_capability:ordinary_bayer`）；
- 合成 `synthetic_selfcheck`（合法一致观测仍有效计算指标/副作用 clean/cost，但 `hardware_evidence` 恒 `unverified`：模块直调原因 `synthetic_selfcheck_not_hardware_evidence`，CLI 最终报告原因 `synthetic_selfcheck_hardware_evidence_unverified`；`controlled_ab` 恒 `unverified`）；
  - 参考缺失/无效/非独立/带 `missing_reason`/格式错误、能力事件缺失与事件相对时间对齐（帧号相同但时间超出容差、容差边界、`sync_tolerance_ms=0`、事件仅 A 臂、有限负时间）、配置未生效 `not_confirmed`；
  - 结构化矛盾回归（applied≠readback、effective=yes/readback_ok=no、照明=1 且未生效、规格 flag=0/1 与能力/照明 flag 冲突、污染/能力 flag 跨帧不一致、对齐帧缺结构化值不能借用未对齐帧）；
  - A=B 无变化、污染 flag 代价、`visible_loss`/`noise` 附加代价量化、IR 泄漏/偏色/可见光损失/噪声独立测量量化与多帧平均、无帧/缺臂/缺值/`missing_fields`/帧参考不可用、全量 `log_format` 负例、flag 越界/冲突、NaN/Inf、`DBL_MAX` 溢出、`UINT64_MAX` 索引与 API 空参数。
  - 测试夹具只验证本评估器，不是真实设备记录。

构建与运行（项目内，无安装/无联网）：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -Clean
# 或手动后 ctest --test-dir build/dev --output-on-failure -R trace_rgbir
```

---

## 6. 无法支持的结论与剩余限制（必须明示）

1. **无画质收益结论**：I07 仅能力/硬件证据检查，`controlled_ab` 恒 `unverified`；不能声称“RGBIR 带来画质提升/IR 泄漏修复收益”，即使独立观测列 `ir_leakage`/`color_cast` 数值下降也只作为量化记录，不进入改善判定。
2. **无真实硬件验证**：仓库内测试全部为内存构造，生成器 45 例均为 `synthetic_selfcheck`；`synthetic_selfcheck` 或任何非 `device_record` 记录一律 `unverified`。本模块不能验证真实传感器光谱响应、IR 滤光片物理性能、照明功率/波长或真实场景效果。
3. **`device_record` 仍是未认证字符串**：公共 trace schema 的 `provenance` 是自由文本，无签名/设备身份认证/日志完整性校验；自填 `device_record` 且结构化字段自洽的伪造日志仍可能得到模块规则内的 `confirmed`。本模块只做契约规则内的保守证据检查，不提供可审计的真实硬件证明；该限制保留在公共层文档。
4. **公共 schema 尚无专用结构化 sensor/IR 字段**：本模块已移除全部文本/名称推断与缺列回退，只采用现有 `[values]` 三列结构化 flag、`reference.hardware_spec` 状态/结构化 `unit=flag` 值、`[arm_*]`/帧执行字段和事件相对时间对齐。若未来公共契约新增 `sensor_type`/照明请求读回等专用枚举字段，应由公共层升级契约后接入，本模块不自行扩展公共头/清单。
5. **无解析/报告职责**：本模块不实现 `trace_io` 的清单/CSV 解析与报告输出；document 字段由公共解析 runner 填充，字段缺失或格式违规的最终退出码/报告由 runner 按 §13 处理。
6. **附加观测指标契约未逐一冻结**：公共契约只冻结三个 flag 指标及单位 `flag`；`ir_leakage`/`color_cast`/`visible_loss`/`noise` 等附加指标的名称/单位由清单 `[values]` 显式声明，本模块保留列名与声明单位并按键名启发式分类，不保证跨清单单位可比，也不把未声明的测量补造出来。
7. **阈值均为项目内经验规则**：flag 严格 0/1、时间对齐容差 `sync_tolerance_ms`、副作用代价相对阈值 1%（下限 1e-9）均为本模块冻结规则，不是行业标准或真机验收门槛；不得通过放宽阈值或修改预期取得通过。
8. **缺失即不确认**：缺能力事件、缺 IR 照明/能力结构化证据、缺独立有效规格参考、配置未生效/未读回、事件无法按相对时间对齐、字段缺失或矛盾时，结论只能为 `unverified`/`not_confirmed`/`contradicted`，绝不输出确认或改善；v0.5.0 已通过集成与独立 QA 验收，验收范围仅限本仓库日志/合成文件自检。
