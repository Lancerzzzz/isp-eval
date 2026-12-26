# v0.7.0 交付、40 族覆盖清单与能力边界

本文档记录 `isp-eval` 在 `v0.1.0`（公开基线，contract = 1 / 清单 schema = 1）之后的兼容扩展、当前 **v0.7.0** 交付状态、25 个图像模块与 15 个日志族的覆盖清单及能力边界。产品版本 `0.7.0`，`ISP_EVAL_CONTRACT_VERSION = 1`、图像清单 schema `1`、trace schema `1` 均保持不变。版本历史：**v0.6.0 新增**从现有 `run`/`trace` 报告目录生成单文件离线 HTML 的 `report` 子命令（`docs/html_report.md`）；**v0.7.0 只新增 `false_color` 的 A 侧假彩色度来源证据门控有限修复**（`docs/false_color.md` §3.3/§4.2.1、`docs/validation/false-color.md`），不改其他模块判分、指标、阈值、报告格式或输入格式；降噪 `luma_nr`/`chroma_nr` 保持 v0.6.0 行为，验证记录与未改动理由见 `docs/validation/noise.md`。

## 1. 当前交付状态（v0.7.0）

- **25 个图像模块**（`run` 子命令，schema 1）：v0.1.0 6 个 + v0.2.0 5 个 + v0.3.0 5 个 + v0.4.0 9 个，均为同源外部 OFF/ON 输出的**输出域文件级 A/B 评估**，不读取 RAW、不认证 RAW 内部处理、寄存器或标定。
- **15 个日志族**（`trace` 子命令，trace schema 1）：`I07 RGBIR`、`A01–A04 AE`、`A05–A06 AWB`、`A07–A09 AF`、`S01–S05`，均为纯 C11 本地日志/逐帧 CSV 证据评估，不读 RAW、不控制设备、不依赖 ISP SDK 或真实硬件。
- **离线 HTML 视觉报告**（`report` 子命令，v0.6.0）：读取现有 `run`/`trace` 报告目录的 `summary.txt`、`metrics.csv` 与 `crops/` 引用，输出单文件离线 HTML（内容含首屏结论/有数据的一句话解释、合成标识、主收益与代价、方向/单位/前后值/差量、同 ROI 局部图与比例说明、trace 三轴/代价/缺失证据分列、可折叠长表、暗色/小屏/打印样式）；内联 CSS、无 JavaScript、无外链/网络请求；缺图/坏图诚实占位、不重算分数、不读取原图/清单、`--out` 拒绝覆盖已有文件。分享前请自行审查 HTML 内嵌的截图与文本。
- **40 族覆盖不等于 40 项实机画质/硬件验收**：25 个图像模块只评估输出域文件级现象，15 个日志族只评估本地日志声明/证据与受控参考；仓库不包含真实数据集、第三方媒体或真实设备日志，所有内置样本与 QA 均为 `synthetic_selfcheck` 合成自检，不代表真实 ISP、真机画质、寄存器/标定或设备闭环收益。v0.6.0 已通过集成与独立 QA 验收（273/273），验收范围仅限本仓库文件/日志/呈现证据自检。
- **v0.7.0 伪彩有限修复**：仅 `src/false_color/false_color.c`、`tests/false_color/test_false_color.c`、`docs/false_color.md` 及验证文档变化；A 侧来源证据三条均不成立时不再提前退出，而是保留 9 项已测指标与已测 `side_effect`（`clean`/`cost`/`unmeasured` 与 guard 损失明细），仅把原会声称的目标改善抑制为 `unverified` / `scene_not_triggered:ambiguous_primary_chroma`。该修复不消除同构真实彩纹/真实近中性局部去色残留，无物理中性 GT 与真机验证；原预注册完整目标未达。详见 [`validation/false-color.md`](validation/false-color.md)。
- **降噪未改**：`luma_nr` / `chroma_nr` 的评估器、门限与旧测试保持 v0.6.0 行为；仅色度降级、亮度试验、二次色度证据试验的实测与放弃理由记录在 [`validation/noise.md`](validation/noise.md)，实验代码未合入，不把实验代称当作 v0.7.0 正式行为。
- **版本与测试**：最终 v0.7.0 干净构建零告警、CTest **273/273 通过、0 failed、0 skipped**（v0.5.0 历史 242 项全部保留通过 + `html_report.*` 7 + `cli.report` 1 + `html_parse.*` 7 + `html_image.*` 7 + `html_qa.*` 9）；`false_color.analysis` 含 874 项检查。15 个 trace 族目标在 CMake 中全部 `enabled` / `ISP_EVAL_TRACE_IO_HAVE_*=1`。真实 CLI 复核：trace 45 正例 + 340 负例全部通过；图像 77 场景（19+15+16+27）+ 161 旧负例全部通过；77 图像 + 45 日志报告全部经真实 `isp_eval report` 转为 HTML 并核对；全部 `synthetic_selfcheck` trace 报告 `hardware_evidence=unverified`，`controlled_ab` 与 `side_effect` 分列。
- **历史冻结**：v0.2.0/v0.3.0/v0.4.0/v0.5.0 的既有历史内容保持冻结不改；v0.4.0 的 25 个图像模块与 77 例、161 负例回归继续通过；v0.5.0 独立 QA 记录见 `docs/qa_trace.md`、图像/日志报告见 `docs/report.md`、`docs/trace_io.md`；v0.6.0 HTML 报告见 `docs/html_report.md`、独立 QA 见 `docs/qa_html.md`；外部数据集元数据索引见 `docs/datasets/README.md` 与 `datasets/catalog/`（仅公开元数据，不含媒体，不是同源 OFF/ON 开关对）。

## 2. 25 个图像模块能力（`run`，输出域文件级）

| 版本 | 族与模块 token | 能力与边界 |
|---|---|---|
| v0.1.0 | I05 `alsc`、I06 `demosaic`、I08 `ccm`、I18 `3dnr`、I23 `wdr`、I24 `hdr` | 既有 6 个输出域模块：均匀性/偏色、Demosaic、CCM 色卡、3DNR 时序、WDR/HDR 亮暗区与 guard；仅输出文件级现象，真机/RAW 内部未验证 |
| v0.2.0 | I02 `dpc`、I19 `despike`、I20 `luma_nr`、I21 `chroma_nr`、I22 `sharpness` | 5 个细节模块：坏点/坏点簇、脉冲、亮度/色度降噪、锐化；每例含 primary/guard 保留区与副作用，合成自检 |
| v0.3.0 | I01 `obc`、I03 `crosstalk`、I04 `lsc`、I10 `false_color`、I11 `pfc` | 5 个光学/前级输出域模块：黑位、串扰、均匀性、假彩、紫边；其中 **LSC 沿用 ALSC 的 5 个具名 `primary`**（`center`、`corner_tl`、`corner_tr`、`corner_bl`、`corner_br`），保护区复用这 5 个区域，额外 `guard` 非必需且不参与计分；不能认证 RAW 内部 OBC/LSC/串扰/去伪彩/PFC 或标定 |
| v0.4.0 | I09 `color_to_gray`、I12 `hsv`、I13 `saturation`、I14 `contrast_brightness`、I15 `gamma`、I16 `adaptive_gamma`、I17 `color_transform`、I25 `dehaze`、I26 `temperature_compensation` | 9 个目标参考离线模块：色卡/全帧/双目标 PPM 参考、单帧/时序、guard 副作用；仅输出域，目标参考匹配不能反推来源，真实同源素材与真机未验证 |

- 输入为同源、同场景、同帧范围的 OFF/ON 外部输出文件（NV12/PPM）；v0.4 九模块另需独立 PPM 目标参考。`provenance` 为 `real_device` 或 `synthetic_selfcheck`；仓库内置全部为 `synthetic_selfcheck`。
- 目标参考规则与保守自证排除见 `docs/contract.md` §12.2/§12.2.1：公共规则只保守排除按声明转换后与 arm A 计分帧**整帧逐像素完全相同**的参考（色卡为全网格均值相同），不能凭像素断定参考来源；对公共规则本身，高度相似但不同/局部相同/合法独立尺寸色卡不误杀。**`dehaze` 是明确例外**：整帧与 A 相同，或 `haze_region` 内 A 相对目标的 RGB MAE、luma MAE、contrast error、chroma error 四项均 `<= 0.25 code8`（例如局部与 A 相同、局部仅差 1 像素/通道或近似相同）时，判 `unverified`，原因 `scene_not_triggered:arm_a_matches_target_reference`（全部指标无效、`side_effect=unmeasured`），不是 `reference_equals_input:*`；详见 `docs/contract.md` §12.2.1 与 `docs/dehaze.md`。

## 3. 15 个日志族能力（`trace`，本地日志证据）

| 族 / token | 功能 | 必需要素与边界 |
|---|---|---|
| I07 `rgbir` | RGBIR 能力/硬件证据 | 三列结构化 flag（能力/照明读回/普通模式污染，整臂一致）；独立 `reference.hardware_spec`、capability 事件与 B 对齐帧；无自由文本/缺列回退；`controlled_ab` 恒 `unverified` |
| A01 `ae_stats` | AE 统计 | 原始 reported/observed luma、latency、clip 列；`reference.target_luma`；相对事件时间 post 配对≥3；报告 luma error、latency、clip |
| A02 `ae_control` | AE 控制 | 逐帧 `ae_control_luma`；`reference.target_luma`；post 配对≥3 且双臂连续 2 对进入目标带≤8；报告 settle、luma error、振荡 |
| A03 `ae_flicker` | AE 抗频闪 | 四列频闪带/条带/延迟/欠曝；`reference.flicker_source`（Hz、时间对齐）；post≥4 对且覆盖≥2 周期；报告幅度、延迟、欠曝 |
| A04 `ae_policy` | AE 策略/HDR/稳定器 | 主体/高光 luma 与 clip 列；`reference.target_luma`；post≥3 且双臂收敛；报告主体误差、策略 settle、高光 clip |
| A05 `awb_stats` | AWB 统计 | 三列独立 chroma/latency/cast；`reference.neutral_target`；前后锚窗与后测量窗；报告色度误差、延迟、残留偏色 |
| A06 `awb_control` | AWB 控制 | 仅逐帧 `awb_chroma_error` 序列；前/后锚窗与 `[E,E+5000]` 截断窗；settle≤3.0 尾部保持、振荡由序列方向反转推导；输出 settle/均值/振荡数 |
| A07 `af_query` | AF 查询 | 四列 request/response 时间与上报/马达位置；`reference.af_target`；query 事件对齐、位置锁 ±2 steps；输出延迟、报告误差、意外移动 |
| A08 `af_window` | AF 窗口/滤波统计 | 六列窗口起止与内/外峰值/能量；`reference.af_target`；唯一共享扰动事件后响应行；输出峰值比、延迟、漏能量 |
| A09 `af_search` | AF 搜索/跟踪 | 逐帧 `af_motor_position_steps`；**两个独立 near/far 相位事件**与参考值；每相位末段连续锁定 ±2 steps；输出两相位最坏焦点时间/残差、拉风箱与失锁次数 |
| S01 `init_gain` | 初始化/版本/增益索引 | 4 列准备时间/版本/增益/复位计数；`reference.expected_state`；`controlled_ab` 恒 `unverified`，只作状态/执行证据 |
| S02 `bypass` | 旁路 | 4 列读回确认/恢复误差/恢复延迟/伪影；`reference.restore_reference`；旁路成功不算提升，按恢复误差/延迟和副作用判定 |
| S03 `iq_load` | IQ/标定加载 | 4 列加载/校验/敏感靶误差/伪影；`reference.calibration_expected`；加载成功不直接算改善，结合敏感靶与副作用 |
| S04 `dummy` | DUMMY 占位 | **仅能力/接口占位标记** `dummy_interface_flag`；`controlled_ab`/`hardware_evidence` 恒 `unverified`、`side_effect=unmeasured`；不产生质量收益，不验证真实设备行为 |
| S05 `day_night` | 日夜检测 | 3 列切换延迟/状态匹配/抖动；`reference.day_night_scene`；两臂均未达目标（0/0）判 `unverified` 不算无变化；B=0/A=1 判 worse；抖动独立 cost |

- 输入为固定 `trace_schema=1` 清单 + 22 核心列逐帧 CSV 加 `[values]` 扩展**原始逐帧观测列**，按场景事件相对时间对齐；详细列/单位/参考/事件/最小序列/缺证据原因见 `docs/contract.md` §13.5.2。**不要拿模块输出指标冒充 CSV 观测列**（A01–A04、A06 输出派生、A07–A09 必须给原始查询/马达/窗口列；A05/S01–S05/I07 的同名指标即逐帧原始观测）。
- 三类结论 `log_format` / `controlled_ab` / `hardware_evidence` 与 `side_effect` 分列；`hardware_evidence` 是日志声明证据，**不验证硬件来源/身份**。
- `synthetic_selfcheck` 的最终 CLI 报告由 runner 无条件强制 `hardware_evidence=unverified`，原因固定为 `synthetic_selfcheck_hardware_evidence_unverified`；`S04 dummy` 恒为 `capability_only_unverified`。即使日志存在 readback/applied 矛盾或 `effective=no`/`readback_ok=no`，合成来源也不会升级为 `contradicted`/`not_confirmed`；非 `synthetic_selfcheck` 声明（如 `device_record` 或自定义 provenance）的矛盾/未生效可由 runner 审计得出负向结论。各模块**直调**内部原因码（如 `synthetic_selfcheck_not_hardware_evidence`、`synthetic_selfcheck:cannot_confirm_hardware`）与最终 CLI 报告不同，判读以报告 `hardware_evidence_reason` 为准。

## 4. 实际可用示例命令

```powershell
# 源码构建与完整测试（需 CMake ≥3.16 + CTest、C11 编译器与 Ninja 或 MinGW Makefiles；全部产物在 build/）
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -Clean

# 版本（应为 isp-eval 0.7.0+git.<commit> (contract 1)）
.\build\dev\src\cli\isp_eval.exe --version

# 日志 trace 示例：真实 CLI 运行 docs/trace_example.ini（synthetic_selfcheck，不是真机记录）
.\build\dev\src\cli\isp_eval.exe trace --manifest docs\trace_example.ini --out build\trace_example_out
Get-Content build\trace_example_out\summary.txt
Get-Content build\trace_example_out\metrics.csv

# 五套合成样本生成器（合计 77 图像 + 45 日志 = 122 例）
.\build\dev\tools\synth\isp_eval_synth.exe --out build\generated_legacy19
.\build\dev\tools\synth_detail\isp_eval_synth_detail.exe --out build\generated_detail15
.\build\dev\tools\synth_optics\isp_eval_synth_optics.exe --out build\generated_optics16
.\build\dev\tools\synth_render\isp_eval_synth_render.exe --out build\generated_render27
.\build\dev\tools\synth_trace\isp_eval_synth_trace.exe --out build\generated_trace45

# 图像 run 示例（目标参考 v0.4 模块；--out 只创建一层输出目录，父目录 build 已存在）
.\build\dev\src\cli\isp_eval.exe run --manifest build\generated_render27\synthetic_color_transform\manifest.ini --out build\synthetic_color_transform_out
Get-Content build\synthetic_color_transform_out\summary.txt

# 从现有 run/trace 报告目录生成离线单文件 HTML（--out 必须是新文件，已存在则拒绝覆盖）
.\build\dev\src\cli\isp_eval.exe report --input build\trace_example_out --out build\trace_example_out.html
.\build\dev\src\cli\isp_eval.exe report --input build\synthetic_color_transform_out --out build\synthetic_color_transform_out.html
```

- 以上命令均在项目根目录执行；生成器必须先运行，`build\generated_render27` 等样本不会预先存在。`run`/`trace` 的 `--out` 只创建单层目录，若改用 `build\reports\<case>` 等路径，需先确保父目录已存在（例如 `New-Item -ItemType Directory -Force -Path build\reports | Out-Null`）；核对复现结果时建议使用新输出目录（重复使用同一目录会覆盖旧报告）。
- `docs/trace_example.ini` 已验证真实 CLI 结果：`log_format=valid`、`controlled_ab=improved`（`ae_settle_time_ms 120→40 ms`、`ae_luma_error 11.833→6.667`）、`side_effect=clean`、`hardware_evidence=unverified`（合成来源），3 项指标有效。
- 完整测试：`ctest --test-dir build\dev --output-on-failure`；最终 v0.7.0 为 273/273 通过、0 skipped；trace QA 实际执行 45 正常 + 340 负例，旧 QA 为 77 图像场景 + 161 负例；HTML 独立 QA 覆盖 77 图像 + 45 日志与缺图/覆盖/转义/不一致等负例。

## 5. 真实同源数据接入与限制

- **图像端（`run`）**：用户自行准备同一源/场景/帧范围经外部 ISP 处理的 OFF/ON 输出（NV12 或 PPM），按 `docs/contract.md` schema 1 清单提供模块所需 ROI、格式/开关确认与 v0.4 独立目标参考 PPM；真实同源素材可用 `provenance=real_device` 声明，仓库不附带真实素材。输出仍是文件级 A/B 现象与参考符合度，不认证 RAW 内部处理/寄存器/标定/真机画质。
- **日志端（`trace`）**：用户按 `docs/contract.md` §13.2–§13.5 提供 `trace_schema=1` 清单、22 核心列逐帧 CSV、真实逐帧原始观测扩展列、独立参考与场景事件相对时刻；`provenance=device_record` 用于真实设备日志声明。仓库不提供真实设备日志或 SDK/设备访问。
- **硬件声明仅为日志证据，不验证来源（保留限制）**：`provenance`/`source`/`device`/`scene` 是无签名自由文本，`device_record` 只是进入硬件证据判定的声明门槛；`hardware_evidence=confirmed` 仅表示日志执行字段/事件/参考/观测自洽，不证明真实设备运行、真实传感器存在或数据来源；`synthetic_selfcheck` 被强制 `unverified`（最终 CLI 报告原因 `synthetic_selfcheck_hardware_evidence_unverified`，S04 DUMMY 为 `capability_only_unverified`；模块直调内部原因以各模块文档为准）。真实硬件/来源核验需设备签名、采集链路认证或设备桥，超出纯文件 C11 层。
- **B4 帧级多参考限制（保留限制）**：帧级只有一组 `reference_present/valid/independent/reference_missing`；A09 可使用主参考 `af_target` 与额外 `af_target_near`/`af_target_far`，但每帧只能表达主/总体参考状态，额外参考状态只在清单级检查，不能逐帧分别标记每个参考的缺失；若未来需要需扩展公共 API/采集约定。
- **S04 DUMMY 仅占位**：只作能力/接口标记 `dummy_interface_flag`，`controlled_ab`/`hardware_evidence` 恒 `unverified`、`side_effect=unmeasured`，不产生质量收益，也不验证真实设备行为。
- **目标参考匹配限制**：v0.4 图像目标参考由用户提供，公共自证规则仅保守排除完整像素相同参考（色卡为全网格均值相同），不能反推来源；`dehaze` 另有 `haze_region` 四项平均误差均 `<= 0.25 code8` 即判 `scene_not_triggered:arm_a_matches_target_reference` 的局部例外（见 §2 与 `docs/contract.md` §12.2.1）；真实参考对齐/场合同源性由实验设计保证。
- **离线 HTML 报告限制**：`report` 只呈现既有报告目录，不证明数据来源、不重算指标、不改变判定；缺失/损坏 crop 以占位展示（不造图），`crop_error` 不阻断 HTML；`--out` 不能覆盖任何已有文件；HTML 内嵌局部图与报告文本，分享前须自行审查；trace 报告不生成任何图片，`hardware_evidence` 仍仅为本地日志字段一致性分类。
- **外部数据集元数据边界**：`docs/datasets/` 与 `datasets/catalog/` 只记录公开来源、许可与校验元数据/CSV，不随仓库分发任何媒体、派生样本或 build/external 文件；元数据中的多 ISO、立体左右目、曝光组等**不是同源 ISP OFF/ON 开关对**，不能直接作为 `isp_eval run` 的 A/B 输出；许可状态与署名义务按各分域文档为准，不构成法律意见，也不增加运行依赖。
- **验收边界**：25 个图像模块 + 15 个日志族共 40 族覆盖，但**不是 40 项实机画质/硬件验收**；所有内置样本/测试/报告均为 `synthetic_selfcheck` 或本地契约/QA 自检，不代表真实 ISP、RAW 内部、真机画质或设备闭环收益；验收范围仅限本仓库文件/日志证据自检。

## 6. 版本与提交记录

- 当前产品版本 `0.7.0`（`CMakeLists.txt` 与 `ISP_EVAL_VERSION_STRING` 一致，CLI 输出 `isp-eval 0.7.0+git.<commit>`）；`ISP_EVAL_CONTRACT_VERSION=1`、图像 schema `1`、trace schema `1` 不变。五个生成器内部版本保持历史 `0.1.0`/`0.2.0`/`0.3.0`/`0.4.0`/`0.5.0`。
- v0.7.0 仅新增 `false_color` 来源证据门控有限修复与版本/文档/验证记录更新；不改其他判定、指标、阈值、旧测试期望、报告格式、样本或运行依赖。v0.6.0 历史：新增离线 HTML 报告公共头/呈现层/解析流/图像嵌入流/`report` 子命令、独立 HTML QA、产品版本与文档更新及公开数据集元数据索引。历史 v0.5.0 集成包含 trace_io 裸参考名/相位窗修复、原始观测列生成器、结构化 RGBIR 与 QA 原始观测列适配（242/242）。
- 历史版本：v0.2.0（93 测试/34 样本）、v0.3.0（122 测试/50 样本/16 optics）、v0.4.0（168 测试/77 样本/27 render）、v0.5.0（242 测试/25 图像模块 + 15 日志族）与既有发布内容保持冻结；当前 273 项 CTest 覆盖既有全部测试、v0.6 HTML 报告链路与独立 QA。
