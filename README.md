# isp-eval 0.5.0

轻量、文件版的 ISP 模块 A/B 效果对比与设备日志证据评估套件（纯 C11 + CMake/CTest，零第三方运行时依赖）。

`isp-eval` 有两条相互独立的评估路径：

- `run`（图像 schema 1）：比较同一源输入经外部 ISP/处理链输出的 OFF/ON 两组文件（NV12 或 PPM），覆盖 **25 个图像模块**，只做输出域文件级现象与目标参考评估。
- `trace`（trace schema 1）：读取本地设备日志清单、固定 22 核心列逐帧 CSV、真实原始观测列与独立参考/场景事件，覆盖 **15 个设备/日志族**，只做本地日志证据与受控参考评估。

它**不实现 ISP、不读取 RAW、不驱动或控制 ISP 设备、不依赖 SDK 或真实硬件**。25 个图像模块 + 15 个日志族合计 40 族覆盖，但**不是 40 项实机画质或硬件验收**；仓库内全部样本、测试与报告均为 `synthetic_selfcheck` 合成/契约自检，不代表真实 ISP、RAW 内部处理、寄存器/标定、真机画质或设备闭环收益。

当前版本：`0.5.0`（`ISP_EVAL_VERSION_STRING = "0.5.0"`），`ISP_EVAL_CONTRACT_VERSION = 1`，图像清单 schema `1`，trace schema `1`。完整契约见 [`docs/contract.md`](docs/contract.md)，40 族覆盖与边界见 [`docs/next.md`](docs/next.md)，trace 短示例见 [`docs/trace_example.md`](docs/trace_example.md)，v0.5 QA 记录见 [`docs/qa_trace.md`](docs/qa_trace.md)，trace 解析/报告见 [`docs/trace_io.md`](docs/trace_io.md)。

> **验证状态声明**：本文档记录干净构建、CTest、自动化 QA 与实际 CLI 验证结果（v0.5.0 集成与独立 QA 均 242/242 通过）；所有合成样本与报告均不代表真实 ISP、RAW 内部处理或真机画质改善。

## 0.5.0 变更摘要

- 产品版本更新为 `0.5.0`；契约版本 `1`、图像 schema `1`、trace schema `1` 保持不变。
- 完成 15 个设备/日志族：`I07 RGBIR`、`A01–A04 AE`、`A05–A06 AWB`、`A07–A09 AF`、`S01–S05`，新增独立 `isp_eval trace` 子命令、固定 trace manifest/逐帧 CSV 解析、分派与报告输出。
- 新增第五个独立合成生成器 `isp_eval_synth_trace`（45 例 = 15 族 × 正例/副作用/不变例）；五套生成器共 **77 个图像 + 45 个日志 = 122 个合成自检场景**。
- 独立 QA `tests/qa_trace` 覆盖 15 族 **45 正例 + 340 负例 = 385 次真实 CLI 运行**；旧图像 QA 为 **77 场景 + 161 负例**。
- 最终 trace IO/结构化 RGBIR/QA 改进已合入：参考名裸名解析/相位窗、RGBIR 结构化三 flag 无文本推断、I07 整臂一致、S05 双匹配 nochange、A09 双相位、所有合成样本 `hardware_evidence=unverified`。
- 当前干净构建零告警，CTest **242/242 通过、0 failed、0 skipped**；真实 CLI trace 45/45 与 QA 340 负例、旧图像 77/161 全部通过；v0.4 既有发布内容保持冻结不改。

## 25 个图像模块（`run`）

### v0.1.0 基线（6）

| 族 | token | 能力与边界 |
|---|---|---|
| I05 | `alsc` | ALSC 均匀性/偏色（NV12/PPM 单帧，center+四角 primary、guard）；仅输出域，真机未验证 |
| I06 | `demosaic` | Demosaic（PPM 单帧，primary/guard + `ref.full_color`）；合成自检 |
| I08 | `ccm` | CCM 色彩校正（单帧 color_chart + `ref.color_chart` 网格）；缺可靠色卡参考不宣称绝对色准 |
| I18 | `3dnr` | 3DNR 时域降噪（NV12 序列，static primary + motion guard）；完整帧/真机未验证 |
| I23 | `wdr` | WDR（NV12 单帧，dark/bright primary + guard）；真机未验证 |
| I24 | `hdr` | HDR（NV12 单帧，bright/dark primary + guard，可选长短曝参考）；真机未验证 |

### v0.2.0 细节模块（5）

| 族 | token | 能力与边界 |
|---|---|---|
| I02 | `dpc` | 静态/动态坏点、坏点簇（NV12 单帧，primary 坏点区 + guard 保留区） |
| I19 | `despike` | DeSpike 脉冲去除（primary 脉冲区 + guard 小亮点保留区） |
| I20 | `luma_nr` | 亮度降噪（primary 暗处平坦/文字区 + guard 细节区） |
| I21 | `chroma_nr` | 色度降噪（primary 色度平坦区 + guard 彩色边缘区） |
| I22 | `sharpness` | 锐化（primary 文字/斜边区 + guard 白边/噪声/平坦区） |

### v0.3.0 光学/前级输出域模块（5）

| 族 | token | 能力与边界 |
|---|---|---|
| I01 | `obc` | 黑电平 OBC/P1（NV12 单帧，primary 暗部黑位 + guard）；仅输出域，不认证 RAW 内部 OBC/P1 |
| I03 | `crosstalk` | 串扰（primary 高频格纹 + guard 真纹理）；仅输出域 |
| I04 | `lsc` | LSC 均匀性（primary 均匀性 + guard）；与 I05 ALSC 分开登记；不认证 RAW 内部 LSC 标定 |
| I10 | `false_color` | 去伪彩（primary 假彩/彩边 + guard 真彩细纹）；仅输出域 |
| I11 | `pfc` | 去紫边 PFC（primary 紫边 + guard 真色/边缘）；仅输出域 |

### v0.4.0 目标参考离线模块（9）

| 族 | token | 能力、必需输入/目标参考与边界 |
|---|---|---|
| I09 | `color_to_gray` | NV12 单帧；`color_bars`/`gray_steps` + `ref.full_color` 中性灰目标 |
| I12 | `hsv` | NV12 单帧；`color_chart`/`neutral_guard` + `ref.color_chart` 目标色卡+网格 |
| I13 | `saturation` | NV12 单帧；`color_patches`/`neutral_guard` + `ref.color_chart`；盲增饱和不奖励 |
| I14 | `contrast_brightness` | NV12 单帧；`tone_steps`/`detail_guard` + `ref.full_color`；盲提亮/拉对比不奖励 |
| I15 | `gamma` | NV12 单帧；`gray_ramp`/`color_guard` + `ref.full_color` 目标 Gamma 参考 |
| I16 | `adaptive_gamma` | NV12 时序 `frame_count>=2`；`scene_target`/`flicker_guard` + `ref.dark`+`ref.bright` |
| I17 | `color_transform` | NV12 单帧；`color_bars`/`range_guard` + `ref.full_color` 目标 RGB8 |
| I25 | `dehaze` | NV12 单帧；`haze_region`/`detail_guard` + `ref.full_color` 无雾目标 |
| I26 | `temperature_compensation` | NV12 时序冷→热；`scene_target`/`color_guard` + `ref.full_color` 稳定目标；温度码不作摄氏度、无设备闭环 |

- 图像模块只评估同源外部 OFF/ON 输出文件；不读 RAW、不认证 RAW 内部/寄存器/标定或真机画质；目标参考匹配与保守自证排除规则见 `docs/contract.md` §12.2/§12.2.1，不能凭像素反推参考来源。

## 15 个日志族（`trace`）

`trace` 读取 `trace_schema=1` 清单 + 22 核心列逐帧 CSV + `[values]` 声明的真实逐帧原始观测列 + 独立参考/场景事件。**原始观测列不是输出指标**：详细字段/单位/事件/参考/最小有效序列/缺证据原因见 `docs/contract.md` §13.5.1–§13.5.3；每个族的短格式示例见 `docs/trace_example.md`。

| 族 | token | 能力、参考/输入要点与边界 |
|---|---|---|
| I07 | `rgbir` | RGBIR 能力/硬件证据；三列结构化 flag（能力、照明读回、普通模式污染，整臂一致），独立 `reference.hardware_spec` + capability 事件+B 对齐帧；无文本推断/缺列回退；`controlled_ab` 恒 `unverified` |
| A01 | `ae_stats` | AE 统计；原始 reported/observed luma、latency、clip 列；`reference.target_luma`；post 配对≥3；输出 luma 误差/延迟/clip |
| A02 | `ae_control` | AE 控制；逐帧 `ae_control_luma`；`reference.target_luma`；post≥3 对且双臂连续 2 对进入±8；输出 settle/luma 误差/振荡 |
| A03 | `ae_flicker` | AE 抗频闪；频闪带/条带/延迟/欠曝四列；`reference.flicker_source`（Hz+时间对齐）；post≥4 对且覆盖≥2 周期 |
| A04 | `ae_policy` | AE 策略/HDR/稳定器；主体/高光 luma 与 clip；`reference.target_luma`；post≥3 且双臂收敛 |
| A05 | `awb_stats` | AWB 统计；三列独立 chroma/latency/cast；`reference.neutral_target`；前/后锚窗+后测量窗 |
| A06 | `awb_control` | AWB 控制；**仅逐帧 `awb_chroma_error` 序列**；settle≤3.0 尾部保持、振荡由序列方向反转推导；输出 settle/均值/振荡数 |
| A07 | `af_query` | AF 查询；request/response 时间与上报/马达位置；`reference.af_target`；query 对齐、位置锁±2 steps |
| A08 | `af_window` | AF 窗口/滤波统计；窗口起止与内/外峰值/能量六列；`reference.af_target`；唯一共享扰动事件后响应行 |
| A09 | `af_search` | AF 搜索/跟踪；逐帧 `af_motor_position_steps`；**两个独立 near/far 相位事件**+参考值；每相位末段锁定±2 steps；输出最坏焦点时间/残差/拉风箱与失锁 |
| S01 | `init_gain` | 初始化/版本/增益索引；4 列 + `reference.expected_state`；`controlled_ab` 恒 `unverified`，仅状态/执行证据 |
| S02 | `bypass` | 旁路；读回确认/恢复误差/延迟/伪影 + `reference.restore_reference`；旁路成功本身不算提升 |
| S03 | `iq_load` | IQ/标定加载；加载/校验/敏感靶误差/伪影 + `reference.calibration_expected`；加载成功不直接算改善 |
| S04 | `dummy` | **仅占位能力标记** `dummy_interface_flag`；`controlled_ab`/`hardware_evidence` 恒 `unverified`、`side_effect=unmeasured`；无质量收益，不验证真实设备行为 |
| S05 | `day_night` | 日夜检测；切换延迟/状态匹配/抖动 + `reference.day_night_scene`；两臂均未达目标（0/0）判 `unverified` 不算无变化 |

- 三类结论 `log_format` / `controlled_ab` / `hardware_evidence` 与 `side_effect` 始终分列；`synthetic_selfcheck` 全部强制 `hardware_evidence=unverified`。
- **硬件声明仅为日志证据，不验证来源**：`provenance=device_record`、`source`/`device`/`scene` 是自由文本声明，`hardware_evidence=confirmed` 只证明日志字段/事件/参考/观测内部一致，不证明真实设备、真实传感器或数据来源；真实来源核验需设备签名/采集链路或设备桥，超出本工具。
- **帧级多参考限制**：每帧只有一组 `reference_present/valid/independent/reference_missing`；A09 多参考（`af_target`+`af_target_near`/`af_target_far`）的额外参考状态只在清单级检查，帧级不能逐帧分别表达每个参考的缺失状态。

## 快速开始（真实命令）

要求 CMake ≥ 3.16、CTest、C11 编译器（如 MinGW-w64 GCC）与 Ninja/MinGW Makefiles；脚本只在本进程设置 PATH/TMP，产物全部写入项目 `build/`：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -Clean

# 版本应为 isp-eval 0.5.0+git.<commit> (contract 1)
.\build\dev\src\cli\isp_eval.exe --version
.\build\dev\src\cli\isp_eval.exe --help

# 日志 trace 示例（docs/trace_example.ini；真实 CLI 验证结果：
# log_format=valid, controlled_ab=improved, side_effect=clean, hardware_evidence=unverified）
.\build\dev\src\cli\isp_eval.exe trace --manifest docs\trace_example.ini --out build\trace_example_out
Get-Content build\trace_example_out\summary.txt
Get-Content build\trace_example_out\metrics.csv

# 五套生成器（77 图像 + 45 日志 = 122 个合成自检场景，输出目录在 build/ 内）
.\build\dev\tools\synth\isp_eval_synth.exe --out build\generated_legacy19
.\build\dev\tools\synth_detail\isp_eval_synth_detail.exe --out build\generated_detail15
.\build\dev\tools\synth_optics\isp_eval_synth_optics.exe --out build\generated_optics16
.\build\dev\tools\synth_render\isp_eval_synth_render.exe --out build\generated_render27
.\build\dev\tools\synth_trace\isp_eval_synth_trace.exe --out build\generated_trace45

# 图像 run 示例（v0.4 目标参考模块：B 臂正确命中目标参考，应 improved/clean）
.\build\dev\src\cli\isp_eval.exe run --manifest build\generated_render27\synthetic_color_transform\manifest.ini --out build\reports\synthetic_color_transform
Get-Content build\reports\synthetic_color_transform\summary.txt
Get-Content build\reports\synthetic_color_transform\metrics.csv
# 局部图：build\reports\synthetic_color_transform\crops\<roi>_{off,on,ab,diff}.ppm

# 完整测试（应为 242/242 通过，0 skipped）
ctest --test-dir build\dev --output-on-failure
```

CLI 用法：

```
isp_eval run --manifest <path> --out <dir> [--crop-frame <offset>]
isp_eval trace --manifest <path> --out <dir>
isp_eval --version
isp_eval --help
```

- `run`：加载图像 schema 1 清单 → 检查模块库 → 打开 A/B 源与 `present && valid` 参考 → 调度图像求值器 → 写 `summary.txt`、`metrics.csv`、`crops/`。退出码 `0` 已写报告（结论可为 improved/improved_with_cost/no_significant_change/worse/unverified）；`2` 用法错误；`3` 清单/文件/源/报告错误；`4` 求值器硬错误；缺失可选模块库明确报 `is not available in this build`、退出 3、不写报告。
- `trace`：解析 trace schema 1 清单与逐帧 CSV → 检查格式/来源/事件时间/参考与执行证据 → 执行对应日志求值器（15 族真实分派）→ 写 `summary.txt`（三类结论+side_effect 分列）与 `metrics.csv`（无 crops）。退出码同上；缺 `trace_io`/模块/输入结构错误退出 3 不写报告；可解析语义缺证据在报告中为 `unverified`/`unmeasured`，绝不假提升。
- 选项支持 `--manifest <path>`/`--manifest=<path>`、`--out <dir>`/`--out=<dir>`，重复/缺值/空值/未知选项/额外参数为用法错误 2；`--crop-frame` 仅 `run` 支持。

## 真实同源数据接入与限制

- **图像 `run`**：用户自行准备**同一源 RAW/场景、同一帧范围**经外部 ISP 得到的 OFF/ON 输出文件（NV12 或 PPM），按 `docs/contract.md` §2–§11 的 schema 1 清单接入；v0.4 九模块还需独立 PPM 目标参考（`ref.full_color`/`ref.color_chart`/`ref.dark`/`ref.bright`）。真实素材可用 `provenance=real_device` 声明；仓库不附带真实数据集。输出只是文件级现象/参考符合度，不能认证 RAW 内部、寄存器、标定或真机画质。
- **日志 `trace`**：用户按 `docs/contract.md` §13.2–§13.5 提供 `trace_schema=1` 清单、22 核心列逐帧 CSV、每族真实原始观测扩展列、独立参考与场景事件相对时间；真实设备日志可声明 `provenance=device_record`，仓库不包含真实日志/硬件/SDK。
- **硬件声明不等同硬件验证**：`provenance=device_record` 只是日志声明；`hardware_evidence` 是日志执行字段/事件/参考/观测一致性的本地证据分类，不验证设备身份/数据来源/物理硬件执行；`synthetic_selfcheck` 强制 `unverified`。
- **帧级多参考限制**：帧级只有一组 `reference_*` 字段，A09 多参考额外状态仅在清单级；不能逐帧分别标记多参考缺失。
- **S04 DUMMY 仅占位**：`dummy` 不产生质量收益，不验证真实设备接口/行为。
- **能力边界**：25 个图像模块（输出域文件级）与 15 个日志族（本地日志证据）共 40 族覆盖，**不是 40 项实机画质/硬件验收**；所有合成样本/报告均为 `synthetic_selfcheck` 或契约/QA 自检；目标参考匹配规则不能凭像素反推参考来源；没有真实数据集或第三方素材随仓库分发；v0.5.0 已通过集成与独立 QA 验收，验收范围仅限本仓库文件/日志证据自检。

## 目录结构（摘要）

```
include/isp_eval/      公共头（types/error/frame/roi/manifest/source/metric/analysis/report/trace）
src/core/              公共校验、结果判定、ROI/帧转换、目标参考独立性校验、trace 模块表/结果辅助
src/io/                图像清单解析与 NV12/PPM 文件源
src/report/            图像报告（summary.txt / metrics.csv / crops）
src/cli/               CLI（run / trace / --version / --help）与图像模块表
src/<id>/              25 个图像模块实现
src/trace_<token>/     15 个日志族纯内存评估实现
src/trace_io/          trace manifest/CSV 解析、分派、证据审核与报告输出
tools/synth*/          五套独立合成样本生成器（19+15+16+27+45 例）
tests/                 契约/CLI/io/report/25 图像模块/15 日志族/生成器/旧 QA（qa/qa_detail/qa_optics/qa_render）/独立 QA trace
docs/contract.md       完整契约（图像 schema 1 + trace schema 1 §13）
docs/next.md           40 族覆盖、能力边界与真实数据接入
docs/trace_example.*   trace 短示例（ini/csv/md，真实 CLI 可运行）
docs/qa_trace.md       v0.5 独立 QA 记录
docs/qa_render.md 等   v0.4/v0.3/v0.2 历史 QA 记录
scripts/build.ps1      构建+CTest 脚本
```

> 所有合成自检、契约、自动化测试与验收结果仅用于工具链路与判定规则验证，不能替代真实同源数据、真实 ISP 输出、真机画质或设备闭环验收。
