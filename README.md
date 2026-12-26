# isp-eval

轻量、文件版的 ISP 模块 A/B 效果对比评估套件（纯 C11 + CMake/CTest，零第三方运行时依赖）。

它比较**同一份源 RAW 经外部 ISP 跑出的 OFF/ON 两组输出**，输出每项指标 A/B 值、单位、方向、有效性及原因、一项明显副作用、五类结论、同帧 OFF/ON 局部并排图/差异图、CSV 与可读摘要。它**不实现 ISP、不读取 RAW、不驱动或控制 ISP 设备**。

当前版本：`0.3.0`，契约版本 `ISP_EVAL_CONTRACT_VERSION = 1`，清单 schema `1`。完整契约见 [`docs/contract.md`](docs/contract.md)，40 族覆盖清单与分批路线见 [`docs/next.md`](docs/next.md)。

## v0.3.0 变更摘要

- 新增五个**输出域**离线评估模块：`obc`（黑电平/暗部）、`lsc`（输出均匀性）、`crosstalk`（格纹/串扰伪影）、`false_color`（假彩/彩边）、`pfc`（紫边）；连同既有的 11 个模块共 **16 个模块**，继续沿用 `isp_eval_eval_3dnr` 同签名 `isp_eval_eval_<id>`、原分析 API、schema 1、报告格式与 CLI 契约。
- 新增第三个独立合成样本生成器 `isp_eval_synth_optics`（目标 `isp_eval_synth_optics`）：生成 `obc`、`lsc`、`crosstalk`、`false_color`、`pfc` 共 **16 个** v0.3 合成自检用例（15 个标准正例/副作用反例/不变例 + `obc` 第 16 例 `synthetic_obc_crushed`，48 个文件、314,276 字节）。
- 新增独立 QA optics 验收（`tests/qa_optics`）：真实 CLI 实跑 16 个正常例 + 29 个负例运行；原 v0.2 QA detail（15 正常例 + 25 负例）与 v0.1 QA（19 例 + 13 负例）继续回归。历史差异已解决：OBC 严重截黑独立为 `synthetic_obc_crushed`（预期 `worse/cost`）、`synthetic_obc_sidefx` 改为局部暗阶压缩（`improved_with_cost`）；`false_color`/`pfc` 的边缘几何/色度支撑修复后 6 例恢复预期判定，未放宽阈值或改预期。
- 当前完整回归：**CTest 122/122 通过、0 skipped**，干净构建零告警；实际 CLI 实跑 **50 个合成样本**（19 个 v0.1 历史 + 15 个 v0.2 + 16 个 v0.3）与 **67 个负例**（13 + 25 + 29），核实 **16 个模块**、每例预期、报告/CSV 与 **124 个 ROI 局部图集 / 496 个 PPM 文件**。v0.1 的 19 例与 v0.2 的 15 例共 34 个历史样本均冻结保留。

> **重要边界**：本仓库所有样本、测试与报告均为**合成自检（`provenance = synthetic_selfcheck`）或契约/自动化测试**，只用于验证工具链路、指标与判定规则，**不代表真实 ISP 或真机画质改善**，也不认证 RAW 内部处理/寄存器/标定。仓库不包含真实数据集、第三方素材或预置媒体。

## 快速开始（源码构建后的真实命令行入口）

在源码根目录执行（要求 CMake ≥ 3.16、CTest、C11 编译器如 MinGW-w64 GCC，以及 Ninja 或 MinGW Makefiles）：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -Clean

# 查看版本与 CLI 用法（版本应为 isp-eval 0.3.0+git.<commit>，contract 1）
.\build\dev\src\cli\isp_eval.exe --version
.\build\dev\src\cli\isp_eval.exe --help

# 生成 v0.3 五个光学/前级模块的 16 个合成自检样本（输出目录在 build/ 内）
.\build\dev\tools\synth_optics\isp_eval_synth_optics.exe --out build\generated_optics

# 对任一用例运行实际 CLI（示例：false_color 正例；可替换为 synthetic_obc_crushed 等）
.\build\dev\src\cli\isp_eval.exe run --manifest build\generated_optics\synthetic_false_color\manifest.ini --out build\reports\synthetic_false_color
Get-Content build\reports\synthetic_false_color\summary.txt
Get-Content build\reports\synthetic_false_color\metrics.csv
# 局部图：build\reports\synthetic_false_color\crops\<roi>_{off,on,ab,diff}.ppm
```

另外两个冻结生成器（历史/回归样本）：

```powershell
# v0.2 五个细节模块的 15 个合成样本
.\build\dev\tools\synth_detail\isp_eval_synth_detail.exe --out build\generated_detail
# v0.1.0 原 6 模块的 19 个历史合成样本（冻结，仅历史/回归意义）
.\build\dev\tools\synth\isp_eval_synth.exe --out build\generated_legacy19
```

CLI 用法：

```
isp_eval run --manifest <path> --out <dir> [--crop-frame <offset>]
isp_eval --version
isp_eval --help
```

- `run`：加载 schema 1 清单 → 检查模块库是否可用 → 打开 A/B 臂与 `present && valid` 的参考源 → 按模块表调度求值器 → 写报告（`evaluator_version` 形如 `isp-eval 0.3.0+git.<commit>`；`--crop-frame` 默认 0）→ 关闭全部源。
- 选项支持 `--manifest <path>` / `--manifest=<path>` 等写法；重复选项、缺值、空值、未知选项、非十进制或超出 u32 范围的 `--crop-frame` 返回用法错误 `2`。
- 退出码：`0` 报告已写出（无论结论为 improved / no_significant_change / improved_with_cost / worse / unverified）；`2` 用法错误；`3` 清单/文件/源打开/报告写入错误；`4` 求值器硬错误。错误信息写 stderr。
- 可选模块库目标缺失时，CLI 对该模块明确报 `is not available in this build` 并退出 `3`，不写报告，也不影响其他已实现模块；绝不写假成功报告。

## 从源码构建与测试

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -Clean
```

- 脚本只在本进程内设置 PATH 与 `TMP/TEMP`（`build/<dir>/tmp`），不修改全局设置，所有构建/测试/临时文件写入项目 `build/` 内。
- 脚本自动查找 CMake、Ninja 与 GCC；非默认位置可设置 `ISP_EVAL_CMAKE`、`ISP_EVAL_CC`；`-BuildDir build/dev` 可指定项目内构建目录。
- 等价手动步骤示例：`cmake -S . -B build/dev -G Ninja -DCMAKE_C_COMPILER=gcc -DCMAKE_BUILD_TYPE=RelWithDebInfo` → `cmake --build build/dev --parallel` → `ctest --test-dir build/dev --output-on-failure`。
- 当前回归（v0.3.0 集成）：**CTest 122/122 通过，0 skipped**，配置/编译零告警；包含原 v0.1 的 71 项及后续公共契约/CLI/模块/样本/QA 测试（含 `synth_optics` 10 项、`qa_optics` 6 项：expected_table + 5 模块套件）。`qa_optics` 实际执行 16 正常例 + 29 负例运行；`qa_detail` 执行 15 正常例 + 25 负例运行；原 QA 19 例与 13 个负例继续通过。
- 交付可执行文件为静态链接的 Windows 可执行（MinGW 下 `-static`，无需额外 DLL）。所有产品与测试保持纯 C11、CMake、零第三方运行依赖。

## 新增模块（v0.3.0：输出域）

| 模块标识 | 枚举 | 求值函数 | 静态库目标 | 最低输入 | ROI | 参考 | 说明文档 |
|---|---|---|---|---|---|---|---|
| `obc` | `ISP_EVAL_MODULE_OBC` (12) | `isp_eval_eval_obc` | `isp_eval_obc` | NV12 单帧 | ≥1 `primary` + ≥1 `guard` | 无 | `docs/obc.md` |
| `lsc` | `ISP_EVAL_MODULE_LSC` (13) | `isp_eval_eval_lsc` | `isp_eval_lsc` | NV12 单帧 | 5 个 `primary`（`center` + 四角，ALSC 约定） | 无 | `docs/lsc.md` |
| `crosstalk` | `ISP_EVAL_MODULE_CROSSTALK` (14) | `isp_eval_eval_crosstalk` | `isp_eval_crosstalk` | NV12 单帧 | ≥1 `primary` + ≥1 `guard` | 无 | `docs/crosstalk.md` |
| `false_color` | `ISP_EVAL_MODULE_FALSE_COLOR` (15) | `isp_eval_eval_false_color` | `isp_eval_false_color` | NV12 单帧 | ≥1 `primary` + ≥1 `guard` | 无 | `docs/false_color.md` |
| `pfc` | `ISP_EVAL_MODULE_PFC` (16) | `isp_eval_eval_pfc` | `isp_eval_pfc` | NV12 单帧 | ≥1 `primary` + ≥1 `guard` | 无 | `docs/pfc.md` |

共同约定（详见 `docs/contract.md` §3、§11）：

- 不新增清单字段、参考类型或报告字段；继续使用既有 `primary`/`guard`（`lsc` 沿用 ALSC 五 primary 布局）与 `isp_eval_module_result_finalize` 五类结论规则。
- 仅支持最小 NV12 单帧（`frame_count = 1, warmup_frames = 0`）；非 NV12 或未实现的多帧输入返回 `UNVERIFIED` 并写明原因；缺有效信息、ROI 不合法、开关未确认或 A/B 不匹配不得当作成功。
- **仅输出域**：五模块只评估 OFF/ON 输出帧上可观测的症状与副作用（黑位、均匀性、格纹伪影、假彩/彩边、紫边及 guard 保留区），**不能认证 RAW 内部 OBC/LSC/串扰/去伪彩/PFC 处理、寄存器、通道标定或增益变化**。
- 各模块指标定义、方向、经验阈值与限制由各自 `docs/<id>.md` 冻结，均为项目经验值，不是行业标准或真机验收门限。既有 v0.2 五模块（`luma_nr`/`chroma_nr`/`sharpness`/`dpc`/`despike`）与原 v0.1 六模块继续兼容。

## 合成自检样本：v0.3 主自检 16 例（`isp_eval_synth_optics`）

`isp_eval_synth_optics --out <dir>` 生成 16 个用例（48 个文件、314,276 字节；单帧 96×64 NV12 limited BT.709，schema 1，`provenance = synthetic_selfcheck`，`switch_confirmed = yes`，无 `[ref.*]`）：

| 模块 | 正例（预期 `improved`/`clean`） | 副作用反例（预期 `improved_with_cost`/`cost`） | 不变例（预期 `no_significant_change`/`clean`） |
|---|---|---|---|
| `obc` | `synthetic_obc` | `synthetic_obc_sidefx`（局部暗阶压缩；另有 `synthetic_obc_crushed` 预期 `worse`/`cost`） | `synthetic_obc_nochange` |
| `lsc` | `synthetic_lsc` | `synthetic_lsc_sidefx` | `synthetic_lsc_nochange` |
| `crosstalk` | `synthetic_crosstalk` | `synthetic_crosstalk_sidefx` | `synthetic_crosstalk_nochange` |
| `false_color` | `synthetic_false_color` | `synthetic_false_color_sidefx` | `synthetic_false_color_nochange` |
| `pfc` | `synthetic_pfc` | `synthetic_pfc_sidefx` | `synthetic_pfc_nochange` |

- 预期分布：15 个标准例 = 5 improved + 5 improved_with_cost + 5 no_significant_change，外加 `synthetic_obc_crushed`（worse/cost）；实测 16 例的模块名、判定/原因/副作用、全部有效指标、`metrics.csv` 一致性、41 个 ROI 共 164 个 PPM 局部图与合成声明均通过独立 QA/集成核对。
- 历史差异已解决：`synthetic_obc_sidefx` 曾因整组 guard 截黑被判 worse，现拆分为 `synthetic_obc_crushed`（worse）与局部暗阶压缩的 `synthetic_obc_sidefx`（improved_with_cost）；`false_color`/`pfc` 曾因 2×2 块内边缘几何漏检 scene_not_triggered，修复后 6 例均恢复预期。未放宽阈值或改预期凑结果。
- 16 个用例仅用于验证工具链路与判定规则；生成器是独立目录 `tools/synth_optics`，与 `tools/synth_detail`、`tools/synth` 互不覆盖；详细像素模型见 `docs/synth_optics.md`，独立 QA 记录见 `docs/qa_optics.md`。

## 历史：v0.2 的 15 例与 v0.1.0 的 19 例（冻结，仅历史/回归意义）

- **v0.2 细节模块 15 例**：由冻结的 `isp_eval_synth_detail`（`tools/synth_detail/`，版本 0.2.0）生成，覆盖 `luma_nr`、`chroma_nr`、`sharpness`、`dpc`、`despike`（各正例/副作用/不变例，45 文件/293,521 字节）。仍由 `tests/synth_detail`、各 `tests/<id>` 模块测试与 `tests/qa_detail`（15 正常例 + 25 负例）回归；仅保留历史回归/兼容意义，不再作为当前版本主要示例入口。
- **v0.1.0 原 19 例**：由冻结的 `isp_eval_synth`（`tools/synth/`，版本 0.1.0）生成，覆盖原 6 模块（3DNR 3 例、HDR 3 例、WDR 3 例、ALSC 4 例、CCM 3 例、Demosaic 3 例；63 文件、704,255 字节；结论分布 6 improved、5 improved_with_cost、1 worse、6 no_significant_change、1 unverified）。仍由 `tests/synth` 与 `tests/qa` 的 19 例 + 13 个负例回归；仅用于历史兼容与冻结回归，完整旧说明见 `docs/synth.md`。
- 以上 15 + 19 = **34 个历史样本**均保持未改动；连同 v0.3 的 16 例共 **50 个合成样本**全部为合成自检，不代表真实设备效果或画质改善。

## 真实同源 YUV 替换示例

把合成样本替换成真实素材时，核心要求是：**A/B 两臂输出必须来自同一份源 RAW/同一时序，由外部 ISP 跑出，保持相同格式、宽高、帧数、range、matrix、ROI 对齐和相同帧范围**；两臂配置差异、来源、曝光组与开关确认状态必须如实记录。当前仓库未随附真机素材，`provenance = real_device` 只是输入登记，**本仓库当前的自动化结果不构成真机画质改善结论**。

1. 准备同源 OFF/ON 输出（当前支持）：
   - **NV12 8-bit**：无文件头的原始帧序列，显式宽高（偶数）、`stride_y/stride_uv`、`frames`、`range=limited|full`、`matrix=bt601|bt709`；单帧字节数 = `stride_y*height + stride_uv*(height/2)`，文件大小必须精确等于 `frames * 单帧字节数`。
   - **PPM P6 RGB8 单帧**：`maxval=255`，尺寸与清单一致，`frames=1`，清单不写 stride/range/matrix 键（用于色卡/全色参考及单帧模块）。
2. 新建目录（例如 `real_case\media\`），放入 `off.nv12` 与 `on.nv12`，并按实际参数写 `real_case\manifest.ini`（以下为 3DNR 示例，**请替换为真实宽高、stride、帧数与 ROI 坐标**）：

```ini
[manifest]
schema = 1
provenance = real_device
case_id = real_3dnr_night_shelf

[case]
module = 3dnr
scene = night_shelf
source_id = rawset/night_shelf_01
source_frames = raw frames 100-159
exposure_group = single
arm_a_config = 3dnr=off
arm_b_config = 3dnr=on
switch_confirmed = yes
start_frame = 4
frame_count = 30
warmup_frames = 4
description = real same-source OFF/ON NV12 pair

[arm_a]
path = media/off.nv12
format = nv12
width = 1280
height = 720
frames = 60
stride_y = 1280
stride_uv = 1280
range = limited
matrix = bt709

[arm_b]
path = media/on.nv12
format = nv12
width = 1280
height = 720
frames = 60
stride_y = 1280
stride_uv = 1280
range = limited
matrix = bt709

[roi.wall]
x = 100
y = 120
width = 400
height = 240
role = primary

[roi.moving]
x = 700
y = 120
width = 300
height = 240
role = guard
```

3. 运行并查看报告：

```powershell
.\build\dev\src\cli\isp_eval.exe run --manifest real_case\manifest.ini --out real_case_out
Get-Content real_case_out\summary.txt
Get-Content real_case_out\metrics.csv
# 局部图：real_case_out\crops\<roi>_{off,on,ab,diff}.ppm
```

说明与约束：

- `arm_a_config` / `arm_b_config` 记录关/开或基线/候选差异；`switch_confirmed = yes` 表示已实际确认两臂开关生效（未确认会被判 `unverified`）。`source_id`、`source_frames`、`exposure_group` 用于追溯素材和曝光组。
- 模块最低 ROI/参考约定（详见 `docs/contract.md` §3）：3DNR 需要静止 primary + 运动/文字 guard；HDR/WDR 需要 `bright`、`dark` primary（HDR 可选 `ref.dark`/`ref.bright`/`ref.motion`）；ALSC/LSC 需要 `center` 与四角 `corner_tl/tr/bl/br`；CCM 需要 `chart` ROI 与有效的 `[ref.color_chart]`；Demosaic 需要 PPM 单帧、`ref.full_color` 及 guard ROI；v0.2 的 `luma_nr`/`chroma_nr`/`sharpness`/`dpc`/`despike` 与 v0.3 的 `obc`/`crosstalk`/`false_color`/`pfc` 需要单帧 NV12 及至少一个 `primary` 与一个 `guard` ROI，无需参考段。
- PPM 单帧模块的替换：把 `[arm_a]/[arm_b]` 改为 `format = ppm`、`frames = 1`（不写 stride/range/matrix），并按需提供 `[ref.color_chart]` 或 `[ref.full_color]`（`valid = yes` + PPM 源字段；`valid = no` 时必须写 `reason`）。未知键、缺字段、尺寸/文件大小不符、A/B 不对齐、缺必需 ROI/参考或开关未确认都会报错或得到 `unverified`，不会默认通过。
- 报告文件：`summary.txt`（冻结 18 行头 + 指标表 + crops 列表，含 `provenance`/`data_note`）、`metrics.csv`（每指标一行：A/B 值、绝对差 delta、单位、方向、有效性与原因）、`crops/<roi>_{off,on,ab,diff}.ppm`（同帧 OFF/ON 单图、中间 4px 灰条并排图、逐通道绝对差图）。**出现 `crop_error` 即视为局部图未生成，不应作为通过依据**。

## 限制与注意

- **格式限制**：仅支持 NV12 8-bit（显式 stride、帧数、range、matrix）与 PPM P6 RGB8 单帧；不支持 RAW/Bayer、10-bit/12-bit、其他 YUV 布局或直接读取 RAW 文件。
- **不驱动 ISP**：本工具是文件级评估器，不调用 ISP SDK/寄存器、不控制 3A/AE/AWB、不采集帧，也不验证设备端是否实际生效；真实结论依赖外部提供的同源 OFF/ON 输出与显式 `switch_confirmed`。`provenance = real_device` 仅表示输入按真机输出登记，工具本身不能证明采集来源。
- **合成与真机分离**：`provenance = synthetic_selfcheck` 仅用于工具自检，不等同真机画质验收；本仓库当前 50 个合成样本（v0.3 新 16 例 + v0.2 15 例 + v0.1.0 历史 19 例）全部为合成自检，**不得宣称实机改善或真实图像质量提升**。
- **v0.3 输出域边界**：`obc`/`lsc`/`crosstalk`/`false_color`/`pfc` 只观察输出帧症状，不能证明 RAW 内部处理/寄存器/标定；4:2:0 原生 UV 不能证明去马赛克或传感器根因；阈值均为项目经验值，不是行业标准或真机验收门限；真实设备上需用真实同源素材复核阈值与素材覆盖。
- **3DNR 指标含义**：`guard_ghost_ratio` 是运动区绝对差异代理，`guard_lag_residual_coeff` 是滞后残差投影系数；二者都不是实际鬼影率/拖影率，阈值是项目经验值，不是行业标准。
- **判定边界**：结论为轻量 A/B 判断（improved / no_significant_change / improved_with_cost / worse / unverified），不是正式统计置信区间或综合评分；目标改善但副作用未测、对比失效、缺输入/参考或开关未确认时只能是 `unverified`；A 侧为 0 时只报绝对差，不报百分比。`--crop-frame` 超出比较帧范围等错误不会生成报告。
- **颜色/数值约定**：NV12→RGB 使用 `docs/contract.md` §1.3 的限幅/全幅 BT.601/709 公式与最近邻色度；PPM 与转换结果按 8-bit sRGB 编码 RGB 处理；缺少可靠色卡参考时不得宣称绝对色准。详细指标定义由各模块 `docs/*.md` 冻结。
- 本仓库不包含真实数据集、第三方数据或预置媒体；`samples/` 仅保留说明，自检样本由生成器在 `build/` 内产生（已 gitignore）；不要提交生成媒体。

## 目录结构

```
include/isp_eval/     冻结公共头（types/error/frame/roi/manifest/source/metric/analysis/report/isp_eval.h）
src/core/             帧/ROI 校验、NV12→RGB、结果判定、pair reader、引用检查、模块名称表
src/io/               清单解析与 NV12/PPM 流式文件源
src/3dnr/ src/hdrwdr/ src/alsc/ src/ccm/ src/demosaic/  原六个模块求值器
src/luma_nr/ src/chroma_nr/ src/sharpness/ src/dpc/ src/despike/  v0.2 五个模块求值器
src/obc/ src/lsc/ src/crosstalk/ src/false_color/ src/pfc/  v0.3 五个输出域模块求值器
src/report/           summary.txt / metrics.csv / 同帧局部图
src/cli/              纯 C11 CLI（参数、模块表调度、错误处理、清理、退出码）
tools/synth/          v0.1.0 原 19 例历史合成样本生成器（冻结）
tools/synth_detail/   v0.2 独立 15 例合成样本生成器（isp_eval_synth_detail）
tools/synth_optics/   v0.3 独立 16 例光学样本生成器（isp_eval_synth_optics）
tests/                契约、CLI、io、16 模块、report、synth、synth_detail、synth_optics、qa、qa_detail、qa_optics
docs/contract.md      冻结契约（输入格式、清单 schema、ROI/模块约定、报告格式、构建边界、CLI、v0.3 接口）
docs/next.md          40 族覆盖清单、分批路线与 v0.3.0 进度
docs/synth.md         v0.1.0 历史 19 例样本说明；docs/synth_detail.md v0.2 15 例；docs/synth_optics.md v0.3 16 例
docs/qa.md / qa_detail.md / qa_optics.md  历史与当前独立 QA 记录
docs/<id>.md          各模块指标/阈值/边界（含 v0.3 obc/lsc/crosstalk/false_color/pfc）
scripts/build.ps1     本机构建+CTest 脚本
```

模块目录列表由顶层 `ISP_EVAL_MODULE_STREAMS` 单一表驱动，仅当目录含 `CMakeLists.txt` 时纳入；`tools/synth_detail`、`tools/synth_optics`、`tests/synth_detail`、`tests/synth_optics`、`tests/qa_optics` 均为可选目录自动发现。构建/测试均不修改全局设置，产物留在项目 `build/` 内。
