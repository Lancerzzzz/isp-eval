# isp-eval 文档导航

本页按**任务**与**模块**整理仓库内现有说明文档；新用户建议先看根目录 [`README.md`](../README.md) 的快速入门，再按需查阅以下专题。

> **路径说明**：本仓库只提供源代码，不随附预编译的 Windows 便携包，也不依赖 GitHub Release 资产或厂商 SDK。本页及所链文档中的 `.\build\dev\...` 均指源码树经 `scripts\build.ps1` 构建后的路径；若你自行把构建产物打包成便携目录，请以该目录中的实际文件布局为准。

> 通用边界：`run` 的图像模式是输出域文件级 A/B 评估，`trace` 的 15 个日志族是本地日志证据评估，**覆盖不等于实机画质/硬件验收**。仓库内样本均为 `synthetic_selfcheck`；`real_device` / `device_record` 只是输入来源声明。`S04 dummy` 仅占位能力标记；`synthetic_selfcheck` 的最终 CLI 日志报告由 runner 无条件强制 `hardware_evidence=unverified`、原因 `synthetic_selfcheck_hardware_evidence_unverified`（`S04 dummy` 恒为 `capability_only_unverified`），模块直调内部原因以各模块文档为准；若 `log_format` 非 `valid`，runner 提前门控，`controlled_ab_reason` 与 `hardware_evidence_reason` 均为 `log_format_not_valid:<log_format_reason>`（优先于上述合成/DUMMY 原因）。关键输入口径：LSC 沿用 ALSC 的 5 个具名 `primary`（`center`、`corner_tl`、`corner_tr`、`corner_bl`、`corner_br`），额外 `guard` 非必需且不参与计分；`dehaze` 目标参考除整帧逐像素相同外，`haze_region` 四项平均误差均 `<= 0.25 code8` 也判 `scene_not_triggered:arm_a_matches_target_reference`（不是 `reference_equals_input:*`），例如局部与 A 相同或仅差 1 像素/通道；`I07` 三列结构化 flag 的首选观测列名与兼容别名以实际实现为准（见 [`trace_rgbir.md`](trace_rgbir.md) §1.2）。v0.6.0 的 `report` 只把现有 `run`/`trace` 报告目录呈现为单文件离线 HTML，不读取原图/清单、不重算分数、不改变判据；对外分享前请自行审查 HTML 中内嵌的截图与文本。详见 [`next.md`](next.md)、[`contract.md`](contract.md) 与 [`html_report.md`](html_report.md)。

## 1. 入门、任务与边界

| 文档 | 用途 |
|---|---|
| [`../README.md`](../README.md) | 项目概览（v0.8.0 双模块范围）、本地构建与验证、run/trace/report 入门 |
| [`next.md`](next.md) | v0.8.0 功能范围（25 个既有图像模块 + 2 个增强、15 个日志族与离线 HTML），历史复验及证据边界 |
| [`contract.md`](contract.md) | 完整公共契约：图像 schema 1、模块输入约定、报告格式、构建/目标约定、trace schema 1（§13）、v0.6 HTML 报告（§14）、v0.7 兼容说明（§15） |
| [`trace_example.md`](trace_example.md) | trace v1 短示例说明（A02 `ae_control` 原始逐帧观测列；A06/A09/S05/I07 字段要点） |
| [`trace_example.ini`](trace_example.ini)、[`trace_example_frames.csv`](trace_example_frames.csv) | 可直接由 CLI 运行的 trace 短示例文件（`synthetic_selfcheck`，非真实设备记录） |

## 2. 输入、输出与结果

| 文档 | 用途 |
|---|---|
| [`image-input.md`](image-input.md) | 图像输入与 schema 1 清单接入说明（NV12/PPM、ROI、目标参考与开关确认） |
| [`p0-examples.md`](p0-examples.md) · [`p0-evaluators.md`](p0-evaluators.md) | **两种增强模式**：已知标板和实验性多帧亮度、反向恶化与短窗对照；多帧色度未链接 |
| [`p0-limitations.md`](p0-limitations.md) | **判断误差与人工复核**：标板 AC/偏色、几何归因、实验性亮度的时间/空间支撑、结论与有效位 |
| [`trace-input.md`](trace-input.md) | 日志输入接入说明（trace schema 1 清单、22 核心列 CSV、`[values]` 原始观测列、参考与事件） |
| [`results.md`](results.md) | 结果文件说明：`summary.txt`、`metrics.csv`、图像 `crops/`、trace 无 crops 与结论字段判读 |
| [`io.md`](io.md) | `isp_eval_io` 实现说明：图像清单解析、相对路径解析、NV12/PPM 文件源边界与错误语义 |
| [`report.md`](report.md) | 图像报告实现说明：`summary.txt` 固定头、`metrics.csv` 列、同帧局部图与 `crop_error` 规则 |
| [`html_report.md`](html_report.md) | v0.6 离线 HTML 视觉报告契约、呈现/解析/嵌图/QA 实现、`report` 子命令、缺图与拒绝覆盖、分享审查与边界（公共头 `html_report.h`） |
| [`trace_io.md`](trace_io.md) | trace 解析/分派/报告实现说明：清单/CSV 校验、三类结论门控、报告输出与保留限制 |

### 外部数据集元数据（不随附媒体）

| 文档/目录 | 用途 |
|---|---|
| [`datasets/README.md`](datasets/README.md) | 外部数据统一索引、逐文件许可/署名/校验元数据与边界；**不是同源 ISP OFF/ON 开关对**，不构成运行依赖 |
| [`datasets/noise.md`](datasets/noise.md)、[`datasets/color.md`](datasets/color.md)、[`datasets/hdr.md`](datasets/hdr.md)、[`datasets/motion.md`](datasets/motion.md) | 噪声/低光、色彩/纹理、HDR/去雾/夜景、运动/时序分域调研 |
| [`../datasets/catalog/samples.csv`](../datasets/catalog/samples.csv) | 统一逐文件元数据（许可、来源 URL、校验值、用途限制）；同目录另有 `noise/color/hdr/motion.csv` |

## 3. 图像模块（`run`，25 个）

每个模块文档说明输入/ROI 要求、固定指标与方向、经验判定规则、边界和测试说明；命令行统一为 `isp_eval run --manifest <清单> --out <报告目录>`。

### v0.1.0 基线（6）

| 族 | token | 文档 |
|---|---|---|
| I05 | `alsc` | [`alsc.md`](alsc.md) |
| I06 | `demosaic` | [`demosaic.md`](demosaic.md) |
| I08 | `ccm` | [`ccm.md`](ccm.md) |
| I18 | `3dnr` | [`3dnr.md`](3dnr.md) |
| I23 / I24 | `wdr` / `hdr` | [`hdrwdr.md`](hdrwdr.md) |

### v0.2.0 细节模块（5）

| 族 | token | 文档 |
|---|---|---|
| I02 | `dpc` | [`dpc.md`](dpc.md) |
| I19 | `despike` | [`despike.md`](despike.md) |
| I20 | `luma_nr` | [`luma_nr.md`](luma_nr.md) |
| I21 | `chroma_nr` | [`chroma_nr.md`](chroma_nr.md) |
| I22 | `sharpness` | [`sharpness.md`](sharpness.md) |

另见实验性候选 [`luma_nr_multiframe`](luma_nr_multiframe.md)：短窗需额外的时空支撑，
只描述输出窗口，不证明 FPN 有无、真实纹理保留或处理历史。不替代原 `luma_nr`。

### v0.3.0 光学/前级输出域模块（5）

| 族 | token | 文档 |
|---|---|---|
| I01 | `obc` | [`obc.md`](obc.md) |
| I03 | `crosstalk` | [`crosstalk.md`](crosstalk.md) |
| I04 | `lsc`（5 个具名 `primary`，无必需 `guard`；见 [`contract.md`](contract.md) §3/§11） | [`lsc.md`](lsc.md) |
| I10 | `false_color` | [`false_color.md`](false_color.md) |
| I11 | `pfc` | [`pfc.md`](pfc.md) |

另见候选模式 [`false_color_chart`](false_color_chart.md)：单帧、已知标板材料与同色细线/宽带，不能用来推断自然图的中性真值；不替代原 `false_color`。

### v0.4.0 目标参考离线模块（9）

这 9 个模块还需要独立的 PPM 目标参考（`ref.full_color` / `ref.color_chart` / `ref.dark` / `ref.bright` 等）；目标参考匹配与自证排除规则见 [`contract.md`](contract.md) §12.2/§12.2.1。

| 族 | token | 文档 |
|---|---|---|
| I09 | `color_to_gray` | [`color_to_gray.md`](color_to_gray.md) |
| I12 | `hsv` | [`hsv.md`](hsv.md) |
| I13 | `saturation` | [`saturation.md`](saturation.md) |
| I14 | `contrast_brightness` | [`contrast_brightness.md`](contrast_brightness.md) |
| I15 | `gamma` | [`gamma.md`](gamma.md) |
| I16 | `adaptive_gamma` | [`adaptive_gamma.md`](adaptive_gamma.md) |
| I17 | `color_transform` | [`color_transform.md`](color_transform.md) |
| I25 | `dehaze`（目标参考局部近似例外见 [`contract.md`](contract.md) §12.2.1） | [`dehaze.md`](dehaze.md) |
| I26 | `temperature_compensation` | [`temperature_compensation.md`](temperature_compensation.md) |

## 4. 日志族（`trace`，15 个）

命令行统一为 `isp_eval trace --manifest <清单> --out <报告目录>`；所有族都读取 trace schema 1 清单、22 核心列逐帧 CSV 与 `[values]` 原始逐帧观测列，按事件相对时间对齐并输出三类分列结论与 `side_effect`。总览与字段约束见 [`next.md`](next.md) §3、[`contract.md`](contract.md) §13 与 [`trace_example.md`](trace_example.md)。

| 组 | 族 | token | 文档 |
|---|---|---|---|
| I07 | RGBIR 能力/硬件证据 | `rgbir` | [`trace_rgbir.md`](trace_rgbir.md) |
| A01 | AE 统计 | `ae_stats` | [`trace_ae_stats.md`](trace_ae_stats.md) |
| A02 | AE 控制 | `ae_control` | [`trace_ae_control.md`](trace_ae_control.md) |
| A03 | AE 抗频闪 | `ae_flicker` | [`trace_ae_flicker.md`](trace_ae_flicker.md) |
| A04 | AE 策略/HDR/稳定器 | `ae_policy` | [`trace_ae_policy.md`](trace_ae_policy.md) |
| A05 | AWB 统计 | `awb_stats` | [`trace_awb_stats.md`](trace_awb_stats.md) |
| A06 | AWB 控制 | `awb_control` | [`trace_awb_control.md`](trace_awb_control.md) |
| A07 | AF 查询 | `af_query` | [`trace_af_query.md`](trace_af_query.md) |
| A08 | AF 窗口/滤波统计 | `af_window` | [`trace_af_window.md`](trace_af_window.md) |
| A09 | AF 搜索/跟踪 | `af_search` | [`trace_af_search.md`](trace_af_search.md) |
| S01 | 初始化/版本/增益索引 | `init_gain` | [`trace_init_gain.md`](trace_init_gain.md) |
| S02 | 旁路 | `bypass` | [`trace_bypass.md`](trace_bypass.md) |
| S03 | IQ/标定加载 | `iq_load` | [`trace_iq_load.md`](trace_iq_load.md) |
| S04 | DUMMY 占位能力标记 | `dummy` | [`trace_dummy.md`](trace_dummy.md) |
| S05 | 日夜检测 | `day_night` | [`trace_day_night.md`](trace_day_night.md) |

## 5. 合成样本生成器与自检样本

生成器产物均为 `provenance = synthetic_selfcheck`，不是真实 ISP 输出或真实设备记录。五个既有生成器保留内部版本和 `--out/<case_id>/manifest.ini` 布局，可供 `run`/`trace`。P0 生成器要求已存在的空目录，默认写九例 `p0/<case_id>/case.ini`；双模块版仅标板与亮度共六例可测，其余三例多帧色度只供准备输入。原单帧 `chroma_nr` 仍可用。

| 生成器目标 | 场景数 | 文档 | 样本/说明 |
|---|---:|---|---|
| `isp_eval_synth` | 19 图像 | [`synth.md`](synth.md) | [`../samples/README.md`](../samples/README.md) |
| `isp_eval_synth_detail` | 15 图像 | [`synth_detail.md`](synth_detail.md) | 独立目录，不覆盖其他生成器输出 |
| `isp_eval_synth_optics` | 16 图像 | [`synth_optics.md`](synth_optics.md) | 独立目录，不覆盖其他生成器输出 |
| `isp_eval_synth_render` | 27 图像 | [`synth_render.md`](synth_render.md) | v0.4 九模块 × 正例/副作用/无变化 |
| `isp_eval_synth_trace` | 45 日志 | [`synth_trace.md`](synth_trace.md) | 15 族 × 3 变体，逐帧原始观测列 |
| `isp_eval_synth_p0` | 9 图像输入 | [`p0-examples.md`](p0-examples.md) | 标板 3 例和实验性亮度 3 例可评估；多帧色度 3 例仅供准备输入 |

## 6. 测试、QA 记录与构建

| 文档/路径 | 内容 |
|---|---|
| [`../scripts/build.ps1`](../scripts/build.ps1) | Windows PowerShell 构建 + CTest 脚本（只在本进程设置 PATH/TMP，产物在项目 `build/` 内） |
| [`linux-package.md`](linux-package.md) | Linux x86_64/i686 源码验包流程、i686 文件边界与六个 P0 可测示例；不代表已发布 |
| [`qa.md`](qa.md) | v0.1 基线 19 例独立 QA 记录 |
| [`qa_detail.md`](qa_detail.md) | v0.2 五模块 15 正常例 + 25 负例 QA 记录 |
| [`qa_optics.md`](qa_optics.md) | v0.3 五模块 16 正常例 + 29 负例 QA 记录 |
| [`qa_render.md`](qa_render.md) | v0.4 九模块 27 场景 + 94 负例 QA 记录 |
| [`qa_trace.md`](qa_trace.md) | v0.5 15 日志族 45 正例 + 340 负例 QA 记录 |
| [`qa_html.md`](qa_html.md) | v0.6 离线 HTML 报告 77 图像 + 45 日志、缺图/覆盖/转义等负例与浏览器目视复验记录 |
| [`validation/false-color.md`](validation/false-color.md) | v0.7 `false_color` A 侧来源证据门控有限修复的公开复验：原版误放行、第一方案丢失损害、最终方案对照、分母与残留局限（非新盲测） |
| [`validation/noise.md`](validation/noise.md) | 降噪 `luma_nr`/`chroma_nr` 验证记录与为何 v0.7.0 未改动：仅色度降级、亮度试验、二次色度证据试验的实测、放弃理由与用户注意事项 |
| [`contract.md`](contract.md) §7 | 构建目标、目录挂载与告警约定 |
| [`next.md`](next.md) | 覆盖清单、版本信息与真实数据接入边界 |
