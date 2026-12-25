# isp-eval

轻量、文件版的 ISP 模块 A/B 效果对比评估套件（纯 C11 + CMake/CTest，零第三方运行时依赖）。

它比较**同一份源 RAW 经外部 ISP 跑出的 OFF/ON 两组输出**，输出每项指标 A/B 值、单位、方向、有效性及原因、一项明显副作用、五类结论、同帧 OFF/ON 局部并排图/差异图、CSV 与可读摘要。它**不实现 ISP、不读取 RAW、不驱动或控制 ISP 设备**。

当前版本：`0.1.0`，契约版本 `ISP_EVAL_CONTRACT_VERSION = 1`，清单 schema `1`。完整契约见 [`docs/contract.md`](docs/contract.md)。

## 快速入门（便携 Windows CLI）

解压便携包 `isp-eval-0.1.0-win64-portable.zip` 后，在该目录打开 PowerShell 或终端（命令均为相对路径）：

```powershell
.\isp_eval.exe --version
.\isp_eval.exe --help
# 直接查看包内已生成并实跑好的 19 例报告：
#   reports\<case_id>\summary.txt、metrics.csv、crops\<roi>_{off,on,ab,diff}.ppm
# 重新生成 19 个合成自检样本（可选）：
.\isp_eval_synth.exe --out samples
# 对任一用例运行实际 CLI：
.\isp_eval.exe run --manifest samples\synthetic_3dnr\manifest.ini --out reports\synthetic_3dnr
Get-Content reports\synthetic_3dnr\summary.txt
Get-Content reports\synthetic_3dnr\metrics.csv
```

CLI 用法：

```
isp_eval run --manifest <path> --out <dir> [--crop-frame <offset>]
isp_eval --version
isp_eval --help
```

- `run`：加载 schema 1 清单 → 打开 A/B 臂与 `present && valid` 的参考源 → 按模块调度求值器 → 写报告（`evaluator_version` 形如 `isp-eval 0.1.0+git.<commit>`；`--crop-frame` 默认 0）→ 关闭全部源。
- 选项支持 `--manifest <path>` / `--manifest=<path>` 等写法；重复选项、缺值、空值、未知选项、非十进制或超出 u32 范围的 `--crop-frame` 返回用法错误 `2`。
- 退出码：`0` 报告已写出（无论结论为 improved / no_significant_change / improved_with_cost / worse / unverified）；`2` 用法错误；`3` 清单/文件/源打开/报告写入错误；`4` 求值器硬错误。错误信息写 stderr。

## 从源码构建与测试

在源码根目录执行：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -Clean
```

- 要求：CMake ≥ 3.16、CTest、C11 编译器（MinGW-w64 GCC 等）和 Ninja 或 MinGW Makefiles；脚本只在本进程内设置 PATH 与 `TMP/TEMP`（`build/<dir>/tmp`），不会修改全局设置，所有构建/测试写入留在项目 `build/` 内。
- 脚本会查找本机已有的 CMake、Ninja 与 GCC；如工具在非默认位置，可设置环境变量 `ISP_EVAL_CMAKE`（指向 `cmake.exe`）、`ISP_EVAL_CC`（指向 `gcc.exe`）。Powershell 中运行 `powershell -File scripts\build.ps1 -BuildDir build/dev -Clean` 可指定项目内构建目录。
- 等价手动步骤示例：`cmake -S . -B build/dev -G Ninja -DCMAKE_C_COMPILER=gcc -DCMAKE_BUILD_TYPE=RelWithDebInfo` → `cmake --build build/dev --parallel` → `ctest --test-dir build/dev --output-on-failure`。
- 当前主仓回归：**CTest 71/71 通过，0 skipped**；覆盖契约、CLI、io、3dnr、hdrwdr、alsc、ccm、demosaic、report、synth 与 W10 独立 QA（19 例正例 + 13 个负例 + 文件链/链式检查）。`docs/qa.md` 中记录的 69/2 是 W3 修复提交 `6068c61` 合入前的历史结果，合入后 71 项全部通过。
- 交付包中便携 `isp_eval.exe` / `isp_eval_synth.exe` 为静态链接的 Windows 可执行（无需额外 DLL）。

## 19 个合成自检用例（`synthetic_selfcheck`）

`isp_eval_synth --out <dir>` 生成 19 个用例（共 6 个模块，63 个文件），均带 `provenance = synthetic_selfcheck` 与 `switch_confirmed = yes`；结论分布与预期一致：

| 模块 | 用例（预期结论） |
|---|---|
| 3dnr | `synthetic_3dnr`（improved）、`synthetic_3dnr_ghost`（improved_with_cost，滞后残差代价）、`synthetic_3dnr_nochange`（no_significant_change） |
| hdr | `synthetic_hdr`（improved）、`synthetic_hdr_sidefx`（improved_with_cost）、`synthetic_hdr_nochange`（no_significant_change） |
| wdr | `synthetic_wdr`（improved）、`synthetic_wdr_halo`（improved_with_cost）、`synthetic_wdr_nochange`（no_significant_change） |
| alsc | `synthetic_alsc`（improved）、`synthetic_alsc_overcorr`（worse）、`synthetic_alsc_overcorr_saturated`（unverified：饱和守卫）、`synthetic_alsc_nochange`（no_significant_change） |
| ccm | `synthetic_ccm`（improved）、`synthetic_ccm_neutral_cast`（improved_with_cost）、`synthetic_ccm_nochange`（no_significant_change） |
| demosaic | `synthetic_demosaic`（improved）、`synthetic_demosaic_blur`（improved_with_cost）、`synthetic_demosaic_nochange`（no_significant_change） |

汇总：6 × improved、5 × improved_with_cost、1 × worse、6 × no_significant_change、1 × unverified；13 个负例（缺开关确认/缺 ROI/序列越界/A-B 矩阵不一致/ROI 越界/缺媒体/截断媒体/缺参考/无效参考/参考缺媒体/裁剪帧越界）均由 QA 验证。**这些是合成自检，用于验证工具链路和判定规则，不代表真实 ISP 或真机画质**；报告同时保留 `provenance: synthetic_selfcheck` 与冻结 `data_note` 以示区分。

3DNR 正反例已复核：`synthetic_3dnr` 目标 `temporal_std` 6.44957→0、`side_effect=clean`、`guard_lag_residual_coeff=-0.00644 (<0.15)`；`synthetic_3dnr_ghost` 目标同样下降，但 `guard_lag_residual_coeff=0.454691 (>=0.15)` 触发 `cost` → `improved_with_cost`；`synthetic_3dnr_nochange` 所有指标 delta=0、`no_significant_change`。注意 `guard_ghost_ratio` 是运动区绝对差异代理、`guard_lag_residual_coeff` 是滞后残差投影系数，**都不是实际鬼影率/拖影率**（见下文限制）。

## 真实同源 YUV 替换示例

把合成样本替换成真实素材时，核心要求是：**A/B 两臂输出必须来自同一份源 RAW/同一时序，由外部 ISP 跑出，保持相同格式、宽高、帧数、range、matrix、ROI 对齐和相同帧范围**；两臂配置差异、来源、曝光组与开关确认状态必须如实记录。

1. 准备同源 OFF/ON 输出（首版支持）：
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
.\isp_eval.exe run --manifest real_case\manifest.ini --out real_case_out
Get-Content real_case_out\summary.txt
Get-Content real_case_out\metrics.csv
# 局部图：real_case_out\crops\<roi>_{off,on,ab,diff}.ppm
```

说明与约束：

- `arm_a_config` / `arm_b_config` 记录关/开或基线/候选差异；`switch_confirmed = yes` 表示已实际确认两臂开关生效（未确认会被判 `unverified`）。`source_id`、`source_frames`、`exposure_group` 用于追溯素材和曝光组。
- 模块最低 ROI/参考约定（详见 `docs/contract.md` §3）：3DNR 需要静止 primary + 运动/文字 guard；HDR/WDR 需要 `bright`、`dark` primary（HDR 可选 `ref.dark`/`ref.bright`/`ref.motion`）；ALSC 需要 `center` 与四角 `corner_tl/tr/bl/br`；CCM 需要 `chart` ROI 与有效的 `[ref.color_chart]`（PPM 单帧、`chart_cols/rows/inset`）；Demosaic 需要 PPM 单帧、`ref.full_color`（PPM 单帧）及 guard ROI（如 `fine_lines`）。
- PPM 单帧模块的替换：把 `[arm_a]/[arm_b]` 改为 `format = ppm`、`frames = 1`（不写 stride/range/matrix），并按需提供 `[ref.color_chart]` 或 `[ref.full_color]`（`valid = yes` + PPM 源字段；`valid = no` 时必须写 `reason`）。未知键、缺字段、尺寸/文件大小不符、A/B 不对齐、缺必需 ROI/参考或开关未确认都会报错或得到 `unverified`，不会默认通过。
- 报告文件：`summary.txt`（冻结 18 行头 + 指标表 + crops 列表，含 `provenance`/`data_note`）、`metrics.csv`（每指标一行：A/B 值、绝对差 delta、单位、方向、有效性与原因）、`crops/<roi>_{off,on,ab,diff}.ppm`（同帧 OFF/ON 单图、中间 4px 灰条并排图、逐通道绝对差图）。**出现 `crop_error` 即视为局部图未生成，不应作为通过依据**。

## 限制与注意

- **格式限制**：首版仅支持 NV12 8-bit（显式 stride、帧数、range、matrix）与 PPM P6 RGB8 单帧；不支持 RAW/Bayer、10-bit/12-bit、其他 YUV 布局或直接读取 RAW 文件。
- **不驱动 ISP**：本工具是文件级评估器，不调用 ISP SDK/寄存器、不控制 3A/AE/AWB、不采集帧，也不验证设备端是否实际生效；真实结论依赖外部提供的同源 OFF/ON 输出与显式 `switch_confirmed`。`provenance = real_device` 仅表示输入按真机输出登记，工具本身不能证明采集来源；合成样本 `provenance = synthetic_selfcheck` 仅用于自检，不等同真机画质验收。
- **3DNR 指标含义**：`guard_ghost_ratio` 是运动区绝对差异代理，`guard_lag_residual_coeff` 是滞后残差投影系数；二者都不是实际鬼影率/拖影率，阈值是项目经验值，不是行业标准。
- **判定边界**：结论为轻量 A/B 判断（improved / no_significant_change / improved_with_cost / worse / unverified），不是正式统计置信区间或综合评分；目标改善但副作用未测、对比失效、缺输入/参考或开关未确认时只能是 `unverified`；A 侧为 0 时只报绝对差，不报百分比。`--crop-frame` 超出比较帧范围等错误不会生成报告。
- **颜色/数值约定**：NV12→RGB 使用 `docs/contract.md` §1.3 的限幅/全幅 BT.601/709 公式与最近邻色度；PPM 与转换结果按 8-bit sRGB 编码 RGB 处理；缺少可靠色卡参考时不得宣称绝对色准。详细指标定义由各模块 `docs/*.md` 冻结。
- 本仓库不包含真实数据集、第三方数据或预置媒体；`samples/` 仅生成自检样本，实际输出与运行目录位于 `build/`（已 gitignore）。

## 目录结构

```
include/isp_eval/     冻结公共头（types/error/frame/roi/manifest/source/metric/analysis/report/isp_eval.h）
src/core/             帧/ROI 校验、NV12→RGB、结果判定、pair reader、引用检查
src/io/               清单解析与 NV12/PPM 流式文件源
src/3dnr/ src/hdrwdr/ src/alsc/ src/ccm/ src/demosaic/  六个模块求值器
src/report/           summary.txt / metrics.csv / 同帧局部图
src/cli/              纯 C11 CLI（参数、调度、错误处理、清理、退出码）
tools/synth/          合成自检样本生成器
tests/                契约、CLI、io、模块、report、synth、qa 测试（CTest）
docs/contract.md      冻结契约（输入格式、清单 schema、ROI/模块约定、报告格式、构建边界、CLI）
docs/*.md             各模块阈值/指标定义与 QA 记录
scripts/build.ps1     本机构建+CTest 脚本
```

构建系统会按固定目录列表自动纳入已有 `CMakeLists.txt` 的子目录；新增实现无需修改顶层或公共头。
