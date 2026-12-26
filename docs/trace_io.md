# trace 解析/分派/报告组（`isp_eval_trace_io`）实现说明

本实现位于 `src/trace_io/**`、`tests/trace_io/**`、`docs/trace_io.md`，按冻结公共契约
（`docs/contract.md` §13、`include/isp_eval/trace.h`、`docs/trace_example.*`）实现纯 C11
`isp_eval_trace_run_file()` 与目标库 `isp_eval_trace_io`。未修改公共头、`src/core`、
顶层 `CMakeLists.txt`、CLI 路由、image `run` 或任何其他目录；不依赖 SDK、真实硬件、
外部库或网络，不读 RAW，不驱动设备。

> 边界声明：本工具只做本地日志/CSV 自检与格式/证据一致性检查。合成样本与合成报告
> 均不构成真实 ISP、RAW 内部处理、寄存器/标定、真实设备闭环或**硬件验收**结论；
> 所有报告都带 `provenance` 与明确 `data_note`。

## 1. 目标、文件与 CMake 接入

- 库目标：`isp_eval_trace_io`（STATIC），由顶层固定列表 `src/trace_io` 自动纳入，仅
  `PUBLIC` 链接 `isp_eval_core`（提供公共头与结果/枚举辅助），并在配置期检测可选
  `src/trace_<token>` 目标（`ISP_EVAL_TRACE_STREAMS` 15 项）：
  - 目标存在：定义 `ISP_EVAL_TRACE_IO_HAVE_<UPPER>=1` 并链接 `isp_eval_trace_<token>`；
  - 目标不存在：定义 `...=0`，分派表对应项为 `NULL`，运行到该模块时明确报缺库。
- 源文件：
  - `trace_io_internal.h`：内部结构/常量与跨源声明（非公共头，不暴露产品 API）；
  - `trace_util.c`：定位诊断、严格 u32/u64/十进制浮点解析、配置细化兼容判断、
    词法绝对路径规范化、UTF-8/行长受限行读取；
  - `trace_manifest.c`：trace schema 1 清单解析与相对 `frames_csv` 安全解析；
  - `trace_csv.c`：固定 22 核心列 + `[values]` 观测列逐帧 CSV 解析与语义 log-format 收集；
  - `trace_checks.c`：事件相对时间对齐、独立参考、关键值、执行证据审计与结论安全门控；
  - `trace_dispatch.c`：15 族可选目标分派表；
  - `trace_report.c`：`summary.txt` / `metrics.csv` 输出、目录/覆盖/失败清理；
  - `trace_io.c`：`isp_eval_trace_run_file()` 编排入口。
- 测试目录 `tests/trace_io/`：`test_trace_io.c`（13 个主题）、`test_missing_dependency.c`
  （真实产品库缺依赖）、`test_cli_missing_module.c`（真实 CLI 端到端缺模块）、
  `fake_modules.c`（**仅测试库**编译的隔离假求值器）、`test_util.c`。假源不进入
  `isp_eval_trace_io`、CLI 或任何产品目标。
- 顶层未改动；`src/cli/CMakeLists.txt` 既有的 `if(TARGET isp_eval_trace_io)` 自动把
  本库接入 CLI，使 `trace` 子命令从“缺解析库”转为调用本 runner。初版基线尚无
  `src/trace_<token>` 业务库时，有效 `trace` 调用会如实退出 `3` 且不写报告；当前全量
  集成已链接 15 个 `src/trace_<token>` 业务库，真实 `isp_eval trace` 可运行并写出
  `summary.txt`/`metrics.csv`（最终状态见 §8）。若部分构建缺少某个业务库，runner 仍按
  §2 明确报不可用、退出 `3` 且不写报告。

## 2. 运行顺序与错误分级

`isp_eval_trace_run_file(manifest_path, out_dir, err)`：

1. 参数校验（空/`NULL` 路径返回 `INVALID_ARG`；CLI 退出 `3`）。
2. 解析清单（结构、键、枚举、类型、版本、相对路径）；失败返回非 OK（CLI 退出 `3`），
   **不创建输出目录、不写任何报告**，错误信息带 `line N:` 定位。
3. 检查 `module` 对应可选求值器是否存在；缺失时返回 `ISP_EVAL_ERR_UNSUPPORTED`，
   消息形如 `trace module 'ae_control' is not available in this build (missing
   isp_eval_trace_ae_control library); no report was written`，**不打开 CSV、不创建
   输出目录/报告**。绝不生成空报告或假通过。
4. 解析逐帧 CSV（表头、列数、类型、行长、UTF-8）；结构/版本/表头/行格式错误返回非 OK
   （CLI 退出 `3`）且不写报告，错误带 `line N:` 与列名定位。
5. 运行 runner 侧检查：log-format 语义问题汇总、事件相对时间对齐、独立参考、关键值、
   readback/applied/effective 执行证据。
6. 仅在 `log_format == valid` 时调用对应 `isp_eval_trace_eval_<token>()`；求值器返回
   `OK` 后统一做结论安全门控；求值器返回 `NO_MEMORY` 原样返回，其余非 OK 视为求值器
   硬错误转换为 `ISP_EVAL_ERR_INTERNAL`（CLI 退出 `4`，不写报告）。
7. 拒绝输入覆盖、创建单层输出目录、写 `summary.txt` 与 `metrics.csv`；写失败清理半成品。

`ISP_EVAL_OK` 表示报告已写出（结论可以是 `unverified`/`invalid`/`not_confirmed`/
`contradicted`）；日志/CSV/IO/缺库/报告写入错误不写报告（CLI `3`）；求值器硬错误不写
报告（CLI `4`）。

## 3. 清单解析（trace schema 1）

- 词法同既有清单约定：UTF-8/ASCII，支持 LF/CRLF 与文件首 UTF-8 BOM；拒绝 NUL、孤立
  `\r`、除 `\t` 外的 ASCII 控制字符、DEL、C1 控制字符、非法 UTF-8、非法段头、缺失
  `key = value` 的行；单行上限 2048 字节（超长报带行号错误，不截断）。空行/仅空白行与
  首个非空白字符为 `#` 的整行忽略；`key = value` 在首个 `=` 切分，两端去空白，值内
  `#`/`=` 按字面保留，不做行内注释。
- 必需段/键、未知键/段、重复键/段/事件 ID/参考名、空必需值、非法枚举、越界数值均为
  输入错误（无报告），错误消息统一 `line <N>: ...`：
  - `[trace]`（必需唯一）：`trace_schema=1`、`module`（15 个 trace token 之一）、
    `trace_id/source/device/scene/provenance`（非空且长度受限）、
    `time_basis=relative_ms`、`sync_tolerance_ms`（非负 u32 十进制，溢出/负数拒绝）、
    `frames_csv`（相对安全路径）、可选 `description`。
  - `[arm_a]` / `[arm_b]`（必需各一）：`config_requested/config_readback/config_applied`
    均必须出现且非空（长度 < `ISP_EVAL_CONFIG_MAX`）；`effective/readback_ok` 为
    `yes|no|unknown`。
  - `[event.<id>]`（至少 1 个，最多 16 个）：`<id>` 为 `[A-Za-z0-9_.-]` 且唯一；
    `kind` 为 `perturbation|stimulus|restore|settle|capability|query|reference`；
    `time_ms` 为有限十进制（拒绝 `NaN`/`inf`/溢出/非十进制/hex）；`arm` 为
    `A|B|both|none`；可选 `description`。
  - `[reference.<name>]`（可选，最多 8 个）：解析器**只剥一次**合法 `reference.` 前缀，
    内存 `document.references[i].name` 存**裸名** `<name>`（例如 `[reference.target_luma]`
    → `target_luma`，报告 `references:` 行同样输出裸名）；模块表 `required_reference`
    也按其 `reference.` 前缀剥一次后与裸名**精确匹配**（不做完整/裸名双匹配、大小写或
    前缀模糊匹配）。`<name>` 允许 `[A-Za-z0-9_.-]`，长度 1..63；**拒绝**空名
    `[reference.]`、重复裸名、混淆项（双前缀 `[reference.reference.<x>]` 或裸名
    `reference`，以及前导/结尾/连续 `.`），解析错误带行号且不写报告。其余键：
    `kind`、`present(yes|no)`、`valid(yes|no|unknown)`、`independent(yes|no|unknown)`、
    `source` 必填且非空；`value` 可选有限十进制，有 `value` 时 `unit` 必填且非空；
    `expected`/`time_ms` 可选；`present!=yes || valid!=yes` 时 `missing_reason` 必须出现
    且非空。
    - `present=no` 且 `valid=yes` 或 `independent=yes` 的声明矛盾不阻断解析，记入
      `log_format=invalid` 并在报告中保留参考状态。
    - `present=yes && valid=yes && independent=yes` 但 `missing_reason` 非空时保留原文，
      不判格式非法，但使 `controlled_ab=unverified` 且原因保留。
  - `[values]`（可选唯一）：`columns` 与 `units` 均必填、非空、等长、最多 16 项；列名
    `[A-Za-z_][A-Za-z0-9_]*`、不重复（忽略大小写）、不覆盖 22 个核心列（忽略大小写）；
    unit 非空且长度 < `ISP_EVAL_UNIT_MAX`。
- **相对路径与安全**：`frames_csv` 必须是相对清单目录的安全路径：拒绝绝对路径（`/`、
  `\`、盘符/UNC）、`..`/`.` 分量、空分量/重复斜杠/结尾斜杠、反斜杠、`:`、`*?<>|"`、
  控制字符、以 `.` 或空格结尾的分量；允许安全子目录（如 `data/frames.csv`）。清单
  目录由清单路径规范化后求得，跨工作目录时相对清单路径和 `frames_csv` 始终相对清单
  所在目录解析，不依赖进程当前目录。`document.frames_csv` 保留清单原始相对字符串，
  解析后的绝对路径保存在 runner 内部用于打开与输入覆盖检查。
- 清单解析失败不创建输出目录、不写报告。

## 4. 逐帧 CSV 解析（v1）

- 文件由 `frames_csv` 定位；UTF-8/ASCII、首 BOM 跳过、LF/CRLF、单行上限 16384 字节
  （超长/非法 UTF-8/控制字符/NUL/裸 CR 报带行号错误，无报告）。
- 表头必须逐字节等于 `ISP_EVAL_TRACE_CSV_HEADER` 的 22 个核心列（顺序/拼写固定），
  后接清单 `[values] columns` 声明的列（无 `[values]` 时只能正好 22 列）；表头错误、
  空文件、空行、数据行列数与期望不符均为输入错误（无报告，带行号）。
- 每行核心列：
  - `trace_schema` 必须为 `1`（否则输入错误）；`frame_index` 为严格 u64 非负十进制
    （拒绝负号/`+`/hex/空白/溢出）；`arm` 为 `A|B`（否则输入错误）。
  - `time_ms`：非空时必须为有限十进制（拒绝 `NaN`/`inf`/溢出/hex/非十进制，输入错误）；
    空单元格视为时间戳缺失，记 `log_format=unverified`（写报告，受影响的
    `controlled_ab`/`hardware_evidence` 必为 `unverified`）。
  - `source/device/scene`：长度受限；空或与清单不一致为可解析语义违规，写报告且
    `log_format=invalid`（原因带行号与字段）。
  - `config_requested/config_readback/config_applied`：空单元格是**合法缺失**（记入
    `missing_fields`，后续使 `controlled_ab` 与执行证据不可确认）；非空时与清单对应臂
    配置必须“兼容”：相等，或一方是另一方以 `; , space tab / | :` 为边界的细化前缀；
    不兼容即配置冲突，写报告且 `log_format=invalid`（带行号/字段）。
  - `effective/readback_ok/stable/perturbation`：`yes|no|unknown`；非空非法枚举为输入
    错误；空 `effective`/`readback_ok` 视为缺失并记入 `missing_fields`，空
    `stable`/`perturbation` 记为 `unknown`。`stable` 仅作输入保留，**从不**作为对齐、
    参考、实际生效或硬件执行证明。
  - `event_id/event_kind/event_time_ms`：三者可全空（不引用事件）；非空 `event_id` 必须
    存在于清单，`event_kind` 非空时必须与清单事件一致，`event_time_ms` 非空时必须为
    有限十进制（非法/非有限输入错误）并与清单事件时间一致；为空时从清单事件补全 kind
    与 time。只有事件字段而无 `event_id`、未知事件 ID、kind/time 不一致均记
    `log_format=invalid`（带行号），写报告。
  - `reference_present/reference_valid/reference_independent`：`yes|no|unknown`；空单元格
    视为 `unknown` 并记入 `missing_fields`；`present=no` 且 `valid/independent=yes`
    记 `log_format=invalid`；`reference_missing` 非空保留在报告中并使
    `controlled_ab=unverified`。
  - `missing_fields`：原样保留（分号分隔、长度 < 256）；空观测列/非法观测值以及空的
    `config_*`/`effective`/`readback_ok`/参考三态字段自动追加，去重；追加溢出时报带
    行号格式错误而非静默截断。
- `[values]` 观测列：有限十进制或空；空或非法（含 `NaN`/`inf`/hex/溢出/非十进制）按
  §13.3 视为缺失：`value_valid=false`、不补 0/默认值，并把列名追加到 `missing_fields`；
  不因观测列非法而静默通过。
- 语义检查（写报告、`log_format invalid/unverified`，不阻断解析）：
  - 来源/设备/场景空或不一致；
  - `(arm, frame_index)` 重复（按行号定位第二次出现）；同一臂 `time_ms` 严格回退
    （非递减序列，允许相等）；缺失时间戳；
  - 事件引用/kind/time 一致性；
  - 逐帧配置与清单臂元数据冲突；
  - 清单或逐帧参考声明矛盾。
  - 没有任何数据行 -> `log_format=invalid`（原因 `no_frame_rows`）。
- 输入/结构错误（`trace_schema` 行值非 1、表头/列数、枚举、类型/非有限数值、行长、
  UTF-8）不写报告；可解析语义违规写报告且 `log_format != valid`，此时 runner 不调用
  业务求值器，`controlled_ab`/`hardware_evidence` 恒为 `unverified`，指标全无效
  （`log_format_not_valid`）。

## 5. 三类结论与安全门控

runner 在求值器前后独立执行以下检查，任何业务求值器都不能绕过红线：

- `log_format`：`valid`（全部格式检查通过）/`unverified`（如缺时间戳、无法确认顺序）/
  `invalid`（语义矛盾/不一致/重复/回退/未知事件/参考声明矛盾等）；reason 带首个问题的
  行号。`log_format != valid` 时强制 `controlled_ab=unverified`、
  `hardware_evidence=unverified`（原因 `log_format_not_valid:<reason>`），所有指标无效。
- 事件**相对时间对齐**：事件与帧共用 `relative_ms`；要求所有帧时间有效、所有显式引用
  事件的帧满足 `frame.time_ms >= event.time_ms - sync_tolerance_ms`，且若存在更晚的
  场景事件则帧时间必须早于下一个事件时刻（支持 A09 near/far 这类从事件到下一相位事件
  的模块文档相位窗 `[event, next_event)`），否则落在事件 `±sync_tolerance_ms` 内（含
  边界）；同时至少存在一个事件同时有落在 `±sync_tolerance_ms` 内的 A 帧与 B 帧。
  **完全不使用 `frame_index` 配对**；相同帧号或 `stable=yes` 不能证明同步。对齐失败
  原因带事件/臂/行号。
- **独立参考**：模块表 `required_reference`（形如 `reference.target_luma`）剥一次
  `reference.` 前缀得到裸名 `target_luma`，与 `document.references[i].name` 裸名精确
  匹配（不匹配完整名或其他模糊项）；命中参考必须
  `present=yes && valid=yes && independent=yes && missing_reason==''`；所有帧的
  `reference_present/valid/independent` 也必须为 `yes` 且 `reference_missing==''`；
  否则 `controlled_ab=unverified`，原因与报告 `references:`/`frame_reference_missing:`
  保留缺失/无效/非独立/原因文本。`required_reference == NULL`（S04 DUMMY）不要求参考。
- **关键值**：任一帧 `missing_fields` 非空或声明观测列无效 -> `controlled_ab=unverified`
  （`critical_values_missing:...`）。`[values]` 声明的观测列全部有效才通过。
- **副作用**：非 `unverified` 的 `controlled_ab` 必须以 `side_effect != unmeasured`
  为前提，否则降级 `unverified`（`side_effect_not_measured`）。
- **实际生效/执行证据审计**：对 A/B 两臂的清单与全部帧检查
  `config_requested/config_readback/config_applied/effective/readback_ok`：
  - 缺字段（空配置/未知 `effective`/`readback_ok`、某臂无帧）-> `unverified`；
  - 值矛盾（readback 与 applied 不兼容；`readback_ok=yes` 但 requested 与 readback
    不兼容；`effective=yes` 但 requested 与 applied 不兼容）-> `contradicted`；
  - 明确 `effective=no` 或 `readback_ok=no` -> `not_confirmed`；
  - 两臂字段齐全、一致、`effective=yes && readback_ok=yes` -> 审计 `confirmed`。
  矛盾优先于明确未执行，未执行优先于缺字段。
- **结论门控**：
  - `controlled_ab`：仅当 `log_format=valid`、事件时间对齐、必需独立参考齐全、关键值
    齐全、副作用已测、执行证据审计 `confirmed` 时才允许业务求值器给出
    `improved/no_significant_change/worse` 并保留；否则降级 `unverified` 并写原因。
    无 `CONTROLLED_AB` 标记的模块：DUMMY/RGBIR 恒 `unverified`（原因
    `capability_only_unverified`）；S01 `init_gain` 恒 `unverified`（原因
    `controlled_ab_not_applicable`）。
  - `hardware_evidence`（CLI 最终报告，按顺序判定）：
    1. `log_format != valid`：不调用业务求值器，统一 `unverified`，原因
       `log_format_not_valid:<log_format_reason>`（对所有模块含 S04 DUMMY 生效，指标
       无效、副作用 `unmeasured`）。
    2. `log_format=valid` 且 `module` 为 S04 DUMMY：恒 `unverified`，原因
       `capability_only_unverified`（`controlled_ab` 同为 `unverified`/
       `capability_only_unverified`，`side_effect` 恒 `unmeasured`）。
    3. `log_format=valid` 且 `provenance=synthetic_selfcheck`：非 DUMMY 模块一律
       `unverified`，原因 `synthetic_selfcheck_hardware_evidence_unverified`；runner
       无条件覆盖模块直调结果（即使模块直调返回 `confirmed`/`contradicted`/
       `not_confirmed` 或其它模块级原因，也不保留）。其 `controlled_ab` 仍在结构正确、
       事件时间对齐、独立参考与关键值齐全、副作用已测且执行证据审计通过时另行判断；
       I07 RGBIR、S01 init_gain、S04 DUMMY 永不输出 `controlled_ab=improved`
       （RGBIR/S01 为 `unverified`，S04 为 `capability_only_unverified`），S02 bypass
       正确切换并恢复无净变化可报 `no_significant_change`。
    4. 其他来源：模块评估器给出 `confirmed` 时，若审计为 `contradicted` -> 覆盖为
       `contradicted`；审计 `not_confirmed` -> 覆盖为 `not_confirmed`；事件时间未对齐 ->
       `unverified`；帧 `missing_fields` 含执行证据类字段（`config_*`/`effective`/
       `readback*`）-> `unverified`；审计 `unverified` -> `unverified`（原因含缺项）；
       仅当全部通过才保留 `confirmed`。评估器给 `unverified` 时，若审计发现
       `contradicted`/`not_confirmed` 则如实升级为对应结论（例如其他非设备来源
       `vendor_custom` 搭配读回/生效矛盾可由 runner 审计升级为 `contradicted`，原因
       `hardware_contradicted:...`），否则不升级（其他非设备来源在审计一致时保留模块
       的 `unverified` 及模块原因，永不 `confirmed`）；评估器给 `not_confirmed` 时若
       审计 `contradicted` 则覆盖为 `contradicted`；评估器给 `contradicted` 保留。
       只靠 `readback_ok=yes`、`stable=yes` 或 `controlled_ab=improved` 不会自动变成
       `confirmed`。参考缺失只影响 `controlled_ab`；`device_record` 在独立执行证据
       齐全时可按模块规则/审计给 `confirmed`/`contradicted`/`not_confirmed`（三类结论
       分开报告）。
    **模块直调原因码与 CLI 报告原因码**：模块直调（`isp_eval_trace_eval_<token>()`）
    的规则与原因码见各族文档，例如 `synthetic_selfcheck_not_hardware_evidence`、
    `synthetic_selfcheck:cannot_confirm_hardware`、`provenance_not_device_record:...`、
    `non_device_provenance:...`、`hardware_execution_confirmed:...` 等；CLI 最终报告对
    合成的非 DUMMY 项固定写 `synthetic_selfcheck_hardware_evidence_unverified`，
    DUMMY 写 `capability_only_unverified`，格式门控失败写
    `log_format_not_valid:<log_format_reason>`。按 `summary.txt` 写断言或脚本时应使用
    CLI 原因码，不要把模块直调原因码当作 CLI 报告原因码。
    **硬件证明边界**：`provenance`、`device`、`source`、`scene` 都是未签名的自由文本
    元数据，runner 绝不以其单独证明硬件；即使 `device_record` 且
    `hardware_evidence=confirmed`，也仅表示日志声明来源为 `device_record` 且本日志内
    readback/applied/effective 等执行字段相互一致，不代表真实设备认证、真实传感器/
    寄存器/标定、真实来源或硬件验收；其他非设备来源不会被判为 `confirmed`；报告
    `data_note` 保留该限制。
  - 指标归一化：有效指标必须有限（非有限降级无效并写 `non_finite_value`）；无效指标
    必须有原因（空补 `unspecified`）；非法 role/direction 降级无效；`side_effect_note`
    空值按状态补 `not_measured`/`unspecified`。

## 6. 报告输出

- 仅创建单层输出目录（父目录必须已存在；`out_dir` 是普通文件/无法创建返回 `IO`）；
  不生成 `crops/` 或任何 PPM。
- **拒绝输入覆盖**：输出目录、`summary.txt`、`metrics.csv` 的规范化绝对路径（Windows
  大小写不敏感）若与清单或解析后的 `frames_csv` 相同，立即返回 `INVALID_ARG` 且不写
  任何报告/不修改输入文件。重复输出到同一输出目录（覆盖旧报告）允许。
- **失败清理**：`summary.txt` 写出后 `metrics.csv` 失败时删除 `summary.txt` 与半成品
  `metrics.csv`；若输出目录是本次新建且已空则尝试删除；`summary.txt`/`metrics.csv`
  路径本身是目录时在写任何文件前失败；写失败均返回 `IO`，不留下半套成功报告。
- `summary.txt`（UTF-8、`\n`、无 BOM/时间戳、可复现；自由文本控制字符替换为空格）：

```
trace_schema: 1
module: <token>
trace_id: ...
source: ...
device: ...
scene: ...
provenance: ...
data_note: <见下>
time_basis: relative_ms
sync_tolerance_ms: <u32>
frame_count: <n>
event_count: <n>
reference_count: <n>
log_format: valid|invalid|unverified
log_format_reason: ...
controlled_ab: improved|no_significant_change|worse|unverified
controlled_ab_reason: ...
hardware_evidence: confirmed|not_confirmed|contradicted|unverified
hardware_evidence_reason: ...
side_effect: unmeasured|clean|cost
side_effect_note: ...
references:
reference: <裸名 reference.name> | kind=... | present=... | valid=... | independent=... | source=... | value=<%.6g|n/a> | unit=<...|-> | time_ms=<%.6g|n/a> | missing_reason=<...|->
missing_fields: <聚合缺失字段，空为 ->
frame_reference_missing: <逐帧缺失原因聚合，空为 ->
metrics:
metric: <id> | <label> | role=... | direction=... | unit=... | a=<%.6g|n/a> | b=<%.6g|n/a> | delta=<%.6g|n/a> | valid=<true|false> | reason=<invalid_reason|->
```

  - `data_note` 区分来源且绝不宣称硬件验收：
    - `device_record`：`user-supplied device/log record; local log consistency check only,
      not independent hardware acceptance or real-device quality validation`；
    - `synthetic_selfcheck`：`synthetic self-check only; does not validate a real ISP or
      real-device image quality, and is not hardware acceptance or a real device record`；
    - 其他显式 provenance：`custom/unspecified provenance; local log consistency check
      only, not hardware acceptance or real-device quality validation`。
  - 三类结论始终分开成行，不合并为单一 `verdict`；`references:` 保留全部参考声明状态
    （含 `present=no`/`valid=no`/`independent=no`/非空 `missing_reason`），
    `missing_fields` 与 `frame_reference_missing` 保留逐帧缺失信息。
- `metrics.csv`（UTF-8 无 BOM、`\n`、小数点为 `.`）：沿用 image 报告列
  `module,metric_id,label,role,direction,unit,a_value,b_value,delta,valid,invalid_reason`；
  `module` 写 trace token；数值 `%.6g`，`delta=b-a`；有效指标数值列填写且
  `invalid_reason` 空，无效指标三数值列为空、`valid=false`、`invalid_reason` 填原因；
  文本字段按 RFC4180 规则转义（含 `,`/`"`/CR/LF 时加引号，内部 `"` 双写），不输出
  百分比列。测试对含逗号/引号/CR/LF 的字段做逐字节比对。

## 7. 测试覆盖（`tests/trace_io/`）

`tests/trace_io/CMakeLists.txt` 构建两个层次：

- `isp_eval_trace_io_testlib`：用同一产品源码 + 测试专用 `fake_modules.c` 且 15 个
  `ISP_EVAL_TRACE_IO_HAVE_*=1`，仅供 `isp_eval_trace_io_test` 覆盖解析/分派/报告；
- 真实产品库测试：`isp_eval_trace_io_missing_test` 链接未含任何模块目标的
  `isp_eval_trace_io`，逐一验证 15 个 token 都诚实报缺 `isp_eval_trace_<token>` 库且
  不创建输出目录/报告；`isp_eval_trace_io_cli_missing_test` 调用真实 CLI 验证退出 `3`、
  stderr 明确、无报告目录。假源从不链接进产品/CLI。

CTest 名称前缀 `trace_io.`；全量集成构建下共 14 项（13 个主题 + 真实 CLI 集成）：

| CTest | 覆盖 |
|---|---|
| `manifest_valid` | 正常解析/分派/三类结论/摘要与 CSV 内容、`synthetic_selfcheck` 强制 `hardware_evidence=unverified`（原因 `synthetic_selfcheck_hardware_evidence_unverified`）而 `controlled_ab` 独立判断、`device_record`/自定义 provenance 的 `data_note` 与 evidence 行为、快照核对清单/CSV 字段、无 `crops/`、无 `verdict` |
| `manifest_errors` | 缺清单、坏行、未知/重复键、缺必需键、空必需值（含 arm 配置）、非法枚举/模块/schema/time_basis、容忍度负数/溢出、事件 NaN/inf/1e309/非法 kind/arm、重复事件/段、缺段/无事件、超 16 事件、参考条件必填/unit/NaN、`[values]` 计数/重复/覆盖核心列/非法名/尾逗号、超长行、NUL、非法 UTF-8：均带行号且无报告 |
| `manifest_paths` | 绝对/盘符/UNC/`..`/`.`/反斜杠/双斜杠/尾斜杠/冒号/空/尾点拒绝，安全子目录解析，跨工作目录相对清单与相对输出目录，`document.frames_csv` 保留相对值 |
| `csv_errors` | 缺 CSV/空文件/表头错序或缺列/多列/少列、行 schema≠1、frame_index 负数/溢出/文本、time_ms NaN/inf/1e309/hex、arm 非法/空、effective 非法、event_time NaN、空行、超长行、非法 UTF-8、CSV 路径为目录：均带行号/列名且无报告 |
| `csv_semantics` | source/device/scene 空或不一致、重复 `(arm,frame_index)`、同臂时间回退、缺时间戳（`log_format=unverified`）、未知事件/kind/time 不一致/字段无 ID、行配置与清单冲突、参考声明/逐帧参考矛盾、允许配置细化、事件字段全空仍按时间对齐、空 CSV 数据行：写报告且求值器不被调用、`controlled_ab`/`hardware_evidence` 恒 `unverified` |
| `missing_alignment` | 空/非法（NaN/inf/hex）观测列记为缺失、空 `config_applied`/`effective`、清单 `readback_ok=unknown`、参考缺失/非独立/非空 `missing_reason`/无参考段/逐帧参考空、时间窗未对齐、帧号相同但时间远离事件、`stable=yes` 自证失败、副作用未测；`device_record` 对照用独立 `hardware_evidence` 验证 `controlled_ab` 分离，`synthetic_selfcheck` 保持 `hardware_evidence=unverified` |
| `hardware_audit` | `device_record` 下明确 `readback_ok=no`/`effective=no` -> `not_confirmed`；readback/applied 冲突与 effective+readback_ok=no 组合 -> `contradicted`（覆盖评估器 confirmed）；评估器 unverified 不被升级、contradicted 保留；`synthetic_selfcheck` 下评估器 confirmed/contradicted 及审计矛盾均强制 `hardware_evidence=unverified`（原因边界）；非有限指标值降级无效且不写 NaN |
| `report_format` | 三类结论分开、合成 `data_note` 不称硬件验收、含逗号/双引号/CR/LF 的指标字段在 `metrics.csv` 中 RFC4180 逐字节转义、摘要控制字符净化、无 BOM/CR |
| `output_guards` | 缺输出目录创建、尾斜杠、重复运行覆盖旧报告且不改输入、输出为普通文件、父目录缺失、`summary.txt`/`metrics.csv` 为目录、只读 metrics 导致摘要清理（平台允许时）、拒绝以清单/帧 CSV 为输出路径及输入内容不变 |
| `io_errors` | 清单为目录、空参数、求值器 INTERNAL/NO_MEMORY/其他错误均不写报告 |
| `dispatch_all` | 15 个 token 全部正确分派到对应函数；DUMMY/RGBIR/S01 的 `controlled_ab` 红线（不判 improved）；S02 bypass 可报 `no_significant_change`；其余受控模块的 `controlled_ab` 独立判断；全部合成 fixture 的 `hardware_evidence=unverified` 边界 |
| `reference_names` | 合法 `[reference.<name>]` 只剥一次 `reference.` 前缀并存裸名；多参考（A09 near/far 与带点名称）；空名、双前缀/`reference` 混淆名、坏点号/非法字符、重复裸名拒绝且无报告；大小写/无关参考不做模糊匹配（`missing_reference:target_luma`） |
| `extrema_bounds` | `frame_index=UINT64_MAX`、`sync_tolerance_ms=UINT32_MAX`、有限极值 `±1e308` 与格式输出 |
| `cli_integration` | 全量构建下用真实 `isp_eval_synth_trace` 生成 45 例并逐个调用真实 CLI：45/45 退出 0、`log_format=valid`、`hardware_evidence=unverified`、结果矩阵（controlled_ab/side_effect）与冻结期望一致、无 runner 门控降级、参考行裸名、metrics 行有效；真实 docs A02 示例锁定 `log_format=valid`、`controlled_ab=improved`、`side_effect=clean`、`hardware_evidence=unverified` 与文档指标一致（settle 120→40ms、luma error 11.8333→6.66667、oscillation 0→0），并保留超 100ms 事件引用为 `alignment_unverified:event_time_out_of_tolerance` 负例；A09 两相 near/far 事件与双参考（裸名 `af_target`）真实 CLI 结果匹配直接求值器 |
| `missing_dependency` | 仅在真实产品库无任何模块目标的**部分构建**中启用：15 个 token 均明确缺库、无目录/报告；缺清单仍先报 IO（全量构建自动跳过） |
| `cli_missing_module` | 同部分构建前提：真实 CLI 有效 `trace` 参数退出 `3`、错误明确、无报告目录 |

## 8. 当前状态与最终验证

- 当前版本已合入 15 族纯内存分析器、`tools/synth_trace` 生成器与 `src/trace_io`；15 个 `ISP_EVAL_TRACE_IO_HAVE_*` 自动置 `1` 并链接真实族库，真实 `isp_eval trace` 可用。本实现仅在 `src/trace_io`、`tests/trace_io`、`docs/trace_io.md` 修改：修复参考裸名解析（只剥一次 `reference.` 前缀存裸名、拒绝空名/重复/混淆项、精确匹配不做模糊），并修正 runner 事件相位窗对齐（支持 A09 near/far `[event, next_event)` 窗口，仍保留时间对齐与防帧号巧合门禁）；未改生成器、判据、冻结期望或 15 族模块。
- 干净构建（GNU 8.1.0 + Ninja，`-Wall -Wextra -Wpedantic`）零告警；最终 v0.5.0 集成 CTest **242/242 通过、0 failed、0 skipped**（本实现 14 项：13 个 `trace_io.*` 主题 + 全量 `trace_io.cli_integration`）。真实 CLI 证据：生成器 45 例全部 exit 0、`log_format=valid`、`hardware_evidence=unverified`，controlled_ab/side_effect 与冻结矩阵 45/45 一致，138 条输出指标行全部有效且 A/B/delta 与 `docs/synth_trace.md` 期望一致（45 例结果分布：22 improved、12 no_significant_change、11 unverified；副作用 28 clean、14 cost、3 unmeasured）；`synth_trace.evaluator_match` 直接求值器 45/45、1026 checks 通过；`synth_trace.selfcheck` 52382 checks 通过；A02 生成例真实 CLI `improved/clean` 且 `reference: target_luma`，A09 生成例 near/far 两相事件与 `reference.af_target` 真实 CLI 结果 `improved/clean`、`improved/cost`、`no_significant_change/clean`，与直接求值器一致。
- **最终 v0.5.0 示例与限制**：
  1. 公共示例 `docs/trace_example.ini`/`_frames.csv` 已更新为真实逐帧 `ae_control_luma`（并含 `light_step@1000`、`settle_check@1160` 满足事件引用窗）；真实 CLI 结果 `log_format=valid`、`controlled_ab=improved`（settle 120→40ms、luma error 11.833→6.667）、`side_effect=clean`、`hardware_evidence=unverified`。
  2. 最终集成已完成结构化 RGBIR（移除自由文本/缺列回退）、独立 QA 原始观测列适配与参考名/相位窗修复；干净构建零告警、CTest **242/242 通过、0 skipped**，15 族全部实际启用；45 日志场景 + 340 QA 负例全部通过，旧 77 图像场景 + 161 旧负例无回归。
  3. **保留限制**：`provenance`/`device`/`source`/`scene` 是未签名自由文本，`device_record` 只是日志证据门槛，`hardware_evidence` 不代表真实硬件/来源验证；`synthetic_selfcheck` 由 runner 强制 `unverified`，报告 `data_note` 明确 not hardware acceptance；帧级只有一组 `reference_*` 字段，A09 多参考额外状态仅清单级；S04 DUMMY 仅占位，无画质收益；所有 trace 样本/报告仅本地日志/合成自检，不代表真实 ISP、RAW 内部处理、寄存器/标定、真机画质或硬件验收；25 图像 + 15 日志族不是 40 项实机画质验收；v0.5.0 已通过集成与独立 QA 验收，验收范围仅限本仓库日志/合成文件自检。
