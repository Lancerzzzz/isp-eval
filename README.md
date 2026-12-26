# isp-eval

轻量、文件版的 ISP 模块 A/B 效果对比评估套件（纯 C11 + CMake/CTest，零第三方运行时依赖）。

它比较**同一份源 RAW 经外部 ISP 跑出的 OFF/ON 两组输出**，输出每项指标 A/B 值、单位、方向、有效性及原因、一项明显副作用、五类结论、同帧 OFF/ON 局部并排图/差异图、CSV 与可读摘要。它**不实现 ISP、不读取 RAW、不驱动或控制 ISP 设备**。

当前版本：`0.2.0`，契约版本 `ISP_EVAL_CONTRACT_VERSION = 1`，清单 schema `1`。完整契约见 [`docs/contract.md`](docs/contract.md)，40 族覆盖清单与下阶段路线见 [`docs/next.md`](docs/next.md)。

## v0.2.0 变更摘要

- 新增五个单帧 NV12 离线评估模块：`luma_nr`（亮度降噪）、`chroma_nr`（色度降噪）、`sharpness`（锐化）、`dpc`（坏点/坏点簇）、`despike`（脉冲噪点去除）；沿用原有 `isp_eval_eval_input` / `isp_eval_module_result`、清单 schema 1、报告与 CLI 契约。
- 新增独立合成样本生成器 `isp_eval_synth_detail`（目标 `isp_eval_synth_detail`）：生成 `luma_nr`、`chroma_nr`、`sharpness`、`dpc`、`despike` 各 3 例、共 15 个合成自检用例；原 `v0.1.0` 的 19 个合成自检用例与旧 `isp_eval_synth` 冻结保留，仅具历史回归/兼容意义。
- 新增独立 QA detail 验收（`tests/qa_detail`）：逐模块验证 15 个正常例与 25 个负例运行（每模块 5 项），并保留原有 QA 19 例与 13 个负例回归。
- 当前完整回归：**CTest 93/93 通过、0 skipped**；34 个合成自检样本（15 个 v0.2 新例 + 19 个 v0.1.0 历史例）全部实际经 CLI 运行核对，模块名、判定、有效指标、局部图与合成声明均符合预期。

> **重要边界**：本仓库所有样本、测试与报告均为**合成自检（`provenance = synthetic_selfcheck`）或契约/自动化测试**，只用于验证工具链路、指标与判定规则，**不代表真实 ISP 或真机画质改善**。仓库不包含真实数据集、第三方素材或预置媒体。

## 快速开始（源码构建后的真实命令行入口）

在源码根目录执行（要求 CMake ≥ 3.16、CTest、C11 编译器如 MinGW-w64 GCC，以及 Ninja 或 MinGW Makefiles）：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -Clean

# 查看版本与 CLI 用法（版本应为 isp-eval 0.2.0+git.<commit>，contract 1）
.\build\dev\src\cli\isp_eval.exe --version
.\build\dev\src\cli\isp_eval.exe --help

# 生成 v0.2 五个细节模块的 15 个合成自检样本（45 个文件，输出目录在 build/ 内）
.\build\dev\tools\synth_detail\isp_eval_synth_detail.exe --out build\generated_detail

# 对任一用例运行实际 CLI（示例：luma_nr 正例；可替换为 synthetic_chroma_nr 等）
.\build\dev\src\cli\isp_eval.exe run --manifest build\generated_detail\synthetic_luma_nr\manifest.ini --out build\reports\synthetic_luma_nr
Get-Content build\reports\synthetic_luma_nr\summary.txt
Get-Content build\reports\synthetic_luma_nr\metrics.csv
# 局部图：build\reports\synthetic_luma_nr\crops\<roi>_{off,on,ab,diff}.ppm
```

CLI 用法：

```
isp_eval run --manifest <path> --out <dir> [--crop-frame <offset>]
isp_eval --version
isp_eval --help
```

- `run`：加载 schema 1 清单 → 检查模块库是否可用 → 打开 A/B 臂与 `present && valid` 的参考源 → 按模块表调度求值器 → 写报告（`evaluator_version` 形如 `isp-eval 0.2.0+git.<commit>`；`--crop-frame` 默认 0）→ 关闭全部源。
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
- 当前回归（v0.2.0 集成）：**CTest 93/93 通过，0 skipped**，配置/编译零告警；包含原 71 项测试、公共接口新增 2 项、5 个新模块自有分析测试、`synth_detail` 9 项、`qa_detail` 1 项表校验 + 5 个模块 CLI 套件组合。`qa_detail` 每模块套件实际执行 3 个正常例 + 5 个负例运行（15 正常例 + 25 负例运行）；原有 QA 19 例与 13 个负例继续通过。
- 交付可执行文件为静态链接的 Windows 可执行（MinGW 下 `-static`，无需额外 DLL）。所有产品与测试保持纯 C11、CMake、零第三方运行依赖。

## 五个新增模块（v0.2.0）

| 模块标识 | 枚举 | 求值函数 | 静态库目标 | 最低输入 | ROI | 参考 | 说明文档 |
|---|---|---|---|---|---|---|---|
| `luma_nr` | `ISP_EVAL_MODULE_LUMA_NR` (7) | `isp_eval_eval_luma_nr` | `isp_eval_luma_nr` | NV12 单帧 | ≥1 `primary` + ≥1 `guard` | 无 | `docs/luma_nr.md` |
| `chroma_nr` | `ISP_EVAL_MODULE_CHROMA_NR` (8) | `isp_eval_eval_chroma_nr` | `isp_eval_chroma_nr` | NV12 单帧 | ≥1 `primary` + ≥1 `guard` | 无 | `docs/chroma_nr.md` |
| `sharpness` | `ISP_EVAL_MODULE_SHARPNESS` (9) | `isp_eval_eval_sharpness` | `isp_eval_sharpness` | NV12 单帧 | ≥1 `primary` + ≥1 `guard` | 无 | `docs/sharpness.md` |
| `dpc` | `ISP_EVAL_MODULE_DPC` (10) | `isp_eval_eval_dpc` | `isp_eval_dpc` | NV12 单帧 | ≥1 `primary` + ≥1 `guard` | 无 | `docs/dpc.md` |
| `despike` | `ISP_EVAL_MODULE_DESPIKE` (11) | `isp_eval_eval_despike` | `isp_eval_despike` | NV12 单帧 | ≥1 `primary` + ≥1 `guard` | 无 | `docs/despike.md` |

共同约定（详见 `docs/contract.md` §3、§10）：

- 不新增清单字段、参考类型、ROI role、报告字段或 schema 版本；继续使用既有 `primary`/`guard` 与 `isp_eval_module_result_finalize` 五类结论规则。
- 仅支持最小 NV12 单帧（`frame_count = 1, warmup_frames = 0`）；非 NV12 或未实现的多帧输入返回 `UNVERIFIED` 并写明原因；缺 `guard` 时副作用 `UNMEASURED`（不得报 `clean`，目标改善最终被拦为 `unverified`）；缺有效信息不得用空实现、占位常数、复制帧或强行成功。
- 各模块指标定义、方向、经验阈值与限制由各自 `docs/<id>.md` 冻结，均为项目经验值，不是行业标准或真机验收门限。

## 合成自检样本：v0.2 主自检 15 例（`isp_eval_synth_detail`）

`isp_eval_synth_detail --out <dir>` 生成 15 个用例（5 个模块 × 3 种行为，共 45 个文件、293,521 字节；单帧 96×64 NV12 limited BT.709，schema 1，`provenance = synthetic_selfcheck`，`switch_confirmed = yes`，无 `[ref.*]`）：

| 模块 | 正例（预期 `improved`） | 副作用反例（预期 `improved_with_cost`） | 不变例（预期 `no_significant_change`） |
|---|---|---|---|
| `luma_nr` | `synthetic_luma_nr` | `synthetic_luma_nr_sidefx` | `synthetic_luma_nr_nochange` |
| `chroma_nr` | `synthetic_chroma_nr` | `synthetic_chroma_nr_sidefx` | `synthetic_chroma_nr_nochange` |
| `sharpness` | `synthetic_sharpness` | `synthetic_sharpness_sidefx` | `synthetic_sharpness_nochange` |
| `dpc` | `synthetic_dpc` | `synthetic_dpc_sidefx` | `synthetic_dpc_nochange` |
| `despike` | `synthetic_despike` | `synthetic_despike_sidefx` | `synthetic_despike_nochange` |

- 预期分布：5 × `improved`、5 × `improved_with_cost`、5 × `no_significant_change`。实测 15 个正常例的模块名、判定/原因/副作用、全部有效指标、`metrics.csv` 一致性、双 ROI 共 120 个 PPM 局部图（`off/on/ab/diff`）与 `provenance`/冻结 `data_note` 均通过独立 QA 核对。
- 15 个用例仅用于验证工具链路与判定规则；生成器是独立目录 `tools/synth_detail`，与原 `tools/synth` 互不覆盖；详细像素模型见 `docs/synth_detail.md`。

## 历史：v0.1.0 的 19 个原合成自检用例（冻结，仅历史/回归意义）

原 `isp_eval_synth`（版本保持 `0.1.0`，目录 `tools/synth/`）生成的 **19 个合成自检用例、63 个文件（704,255 字节）**与 `docs/synth.md` 在 v0.2.0 中逐字节冻结保留，仅用于历史兼容与既有回归；**不再作为 v0.2 当前版本的主要示例入口，也不代表真实设备效果或画质改善**。如确需复跑历史用例：

```powershell
.\build\dev\tools\synth\isp_eval_synth.exe --out build\generated_legacy19
.\build\dev\src\cli\isp_eval.exe run --manifest build\generated_legacy19\synthetic_3dnr\manifest.ini --out build\reports\legacy_3dnr
```

历史 19 例覆盖原 6 个模块：3DNR（3 例）、HDR（3 例）、WDR（3 例）、ALSC（4 例）、CCM（3 例）、Demosaic（3 例）；结论分布为 6 improved、5 improved_with_cost、1 worse、6 no_significant_change、1 unverified（饱和守卫 `unverified`）。原有 13 个负例（缺开关确认/缺 ROI/序列越界/A-B 矩阵不一致/ROI 越界/缺媒体/截断媒体/缺参考/无效参考/参考缺媒体/裁剪帧越界）仍由 QA 回归验证。完整历史说明见 `docs/synth.md`，历史联调记录见各模块文档与 `docs/qa.md`。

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
- 模块最低 ROI/参考约定（详见 `docs/contract.md` §3）：3DNR 需要静止 primary + 运动/文字 guard；HDR/WDR 需要 `bright`、`dark` primary（HDR 可选 `ref.dark`/`ref.bright`/`ref.motion`）；ALSC 需要 `center` 与四角 `corner_tl/tr/bl/br`；CCM 需要 `chart` ROI 与有效的 `[ref.color_chart]`（PPM 单帧、`chart_cols/rows/inset`）；Demosaic 需要 PPM 单帧、`ref.full_color`（PPM 单帧）及 guard ROI（如 `fine_lines`）；v0.2 新增 `luma_nr`/`chroma_nr`/`sharpness`/`dpc`/`despike` 需要单帧 NV12 及至少一个 `primary` 与一个 `guard` ROI，无需参考段。
- PPM 单帧模块的替换：把 `[arm_a]/[arm_b]` 改为 `format = ppm`、`frames = 1`（不写 stride/range/matrix），并按需提供 `[ref.color_chart]` 或 `[ref.full_color]`（`valid = yes` + PPM 源字段；`valid = no` 时必须写 `reason`）。未知键、缺字段、尺寸/文件大小不符、A/B 不对齐、缺必需 ROI/参考或开关未确认都会报错或得到 `unverified`，不会默认通过。
- 报告文件：`summary.txt`（冻结 18 行头 + 指标表 + crops 列表，含 `provenance`/`data_note`）、`metrics.csv`（每指标一行：A/B 值、绝对差 delta、单位、方向、有效性与原因）、`crops/<roi>_{off,on,ab,diff}.ppm`（同帧 OFF/ON 单图、中间 4px 灰条并排图、逐通道绝对差图）。**出现 `crop_error` 即视为局部图未生成，不应作为通过依据**。

## 限制与注意

- **格式限制**：仅支持 NV12 8-bit（显式 stride、帧数、range、matrix）与 PPM P6 RGB8 单帧；不支持 RAW/Bayer、10-bit/12-bit、其他 YUV 布局或直接读取 RAW 文件。
- **不驱动 ISP**：本工具是文件级评估器，不调用 ISP SDK/寄存器、不控制 3A/AE/AWB、不采集帧，也不验证设备端是否实际生效；真实结论依赖外部提供的同源 OFF/ON 输出与显式 `switch_confirmed`。`provenance = real_device` 仅表示输入按真机输出登记，工具本身不能证明采集来源。
- **合成与真机分离**：`provenance = synthetic_selfcheck` 仅用于工具自检，不等同真机画质验收；本仓库当前 34 个合成样本（v0.2 新 15 例 + v0.1.0 历史 19 例）全部为合成自检，**不得宣称实机改善或真实图像质量提升**。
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
src/luma_nr/ src/chroma_nr/ src/sharpness/ src/dpc/ src/despike/  v0.2 新增五个模块求值器
src/report/           summary.txt / metrics.csv / 同帧局部图
src/cli/              纯 C11 CLI（参数、模块表调度、错误处理、清理、退出码）
tools/synth/          v0.1.0 原 19 例历史合成样本生成器（冻结）
tools/synth_detail/   v0.2 独立 15 例合成样本生成器（isp_eval_synth_detail）
tests/                契约、CLI、io、模块、report、synth、synth_detail、qa、qa_detail（CTest）
docs/contract.md      冻结契约（输入格式、清单 schema、ROI/模块约定、报告格式、构建边界、CLI）
docs/next.md          40 族覆盖清单、分批路线与 v0.2 进度
docs/synth_detail.md  v0.2 15 例样本说明；docs/synth.md 为 v0.1.0 历史样本说明
docs/qa_detail.md     v0.2 独立 QA detail 验收说明；各模块 docs/<id>.md 冻结指标与阈值
scripts/build.ps1     本机构建+CTest 脚本
```

模块目录列表由顶层 `ISP_EVAL_MODULE_STREAMS` 单一表驱动，仅当目录含 `CMakeLists.txt` 时纳入；`tools/synth_detail`、`tests/synth_detail` 为可选目录自动发现。构建/测试均不修改全局设置，产物留在项目 `build/` 内。
