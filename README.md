# isp-eval

轻量、文件版的 ISP 模块 A/B 效果对比评估套件（C11 + CMake/CTest，零第三方运行时依赖）。
它比较**同一份源 RAW 经外部 ISP 跑出的 OFF/ON 两组输出**：首版支持 NV12 8-bit 视频序列与
PPM P6 RGB8 单帧（色卡、全色参考、单帧），输出指标 A/B 值、明显副作用检查、五类结论、同帧
OFF/ON 局部并排图/差异图、CSV 和可读摘要。它不实现 ISP，也不直接读取 RAW 或调用设备 SDK。

**当前状态（W1 集成交付）**：contract = 1 / manifest schema = 1 保持冻结。主仓已合入 W3 3DNR
（`329c243`）、W4 HDR/WDR（`4197ef0`）、W2 文件读取/清单解析（`d674acb`）、W9 合成样本生成器
（`3c775ce`）、W5 ALSC（`5b12429`）、W7 Demosaic（`fe32429`）、W8 报告（`e248a4e`）、W6 CCM
（`acf1c47`，经协调者明确给出后合入）以及 W1 纯 C11 CLI（`src/cli/`、`tests/cli/`）。当前为
**完整构建（full build）**：六个模块目标齐全，`isp_eval` 真实链接 `isp_eval_io` 与
`isp_eval_report`（无假源）；CTest `30/30` 通过；18 个合成自检用例均用实际 CLI 运行并生成
summary/CSV/局部图，其中 15 个 verdict 与样本预期一致、3 个存在模块与样本预期差异（见下文
“已知联调问题”，待原作者确认，W1 未改模块/样本/判定）。W10 独立 QA 尚未合入。
完整契约见 [`docs/contract.md`](docs/contract.md)，公共 API 见 `include/isp_eval/`。

## 本机工具链（嗅探结果，未安装、未改全局设置）

| 项 | 结果 |
|---|---|
| Git | 2.54.0.windows.1；本次未改任何 Git 配置 |
| CMake / CTest | 系统 PATH 无；使用 VS 2022 自带 CMake/CTest（3.22.22040401-MSVC_2） |
| Ninja | VS 2022 自带 Ninja |
| C 编译器 | 系统 PATH 无；使用 CodeBlocks 自带 MinGW-w64 GCC 8.1.0（同目录有 `mingw32-make.exe`） |
| MSVC | VS 2022 Community 含 cl 19.32.31328，但本机缺 Windows SDK（无 Windows Kits/`kernel32.lib`，链接失败），故不用于构建 |
| 其它 | 另有旧 Dev-Cpp GCC 4.8.1（32 位）、Vitis 2019.2 自带 CMake 3.3.2（过旧）、Xilinx/Xilinx Vitis clang；均未采用 |

MinGW 目标以 `-static` 链接，生成的测试/工具可执行不依赖额外 DLL；core 不使用 libm。
Python 3.12、PowerShell 5.1 可用，但构建不需要 Python。

注意：本机 MinGW-w64 GCC 8.1.0 的 `snprintf` 在截断时不保证写入结尾 NUL（实测返回 -1 且可能写满缓冲）；
core 与 CLI 已在所有可能截断的缓冲上显式补 NUL，后续新增 C 代码建议同样处理。

## 构建与测试

在项目根目录执行：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1
# 清理后重建：
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -Clean
```

脚本只在当前进程内设置 PATH 与 `TMP/TEMP`（临时目录指向 `build/dev/tmp`），不会改系统/用户环境变量；
构建与测试写入全部在项目 `build\dev\` 内。构建目录可用 `-BuildDir build/xxx` 指定（必须在项目内）。

等价的手动步骤（PowerShell，按本机路径）：

```powershell
$vs = '<VS 2022 安装目录>'
$cmake = "$vs\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
$ctest = "$vs\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\ctest.exe"
$ninja = "$vs\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe"
$gccDir = '<MinGW bin 目录>'
$root = '<项目根目录>'
$build = "$root\build\dev"
New-Item -ItemType Directory -Force -Path "$build\tmp" | Out-Null
$env:TMP = "$build\tmp"; $env:TEMP = "$build\tmp"
$env:PATH = "$(Split-Path $ninja);$gccDir;$env:PATH"
& $cmake -S $root -B $build -G Ninja -DCMAKE_MAKE_PROGRAM="$($ninja.Replace('\','/'))" -DCMAKE_C_COMPILER="$($gccDir.Replace('\','/'))/gcc.exe" -DCMAKE_BUILD_TYPE=RelWithDebInfo
& $cmake --build $build --parallel
& $ctest --test-dir $build --output-on-failure
```

注意：给 CMake 传 Windows 绝对路径时建议用 `/`（脚本已处理），否则本机 CMake 3.22 可能把反斜杠写进
编译器检测文件导致解析错误。

### 本次构建/CTest 结果（提交时）

- Configure：GNU 8.1.0，Ninja generator，C11 无扩展，`-Wall -Wextra -Wpedantic` 零告警；CMake 提示
  `isp_eval CLI: all dependency targets available (full build)`。
- Build：`isp_eval_core`、`isp_eval_io`、`isp_eval_3dnr`、`isp_eval_hdrwdr`、`isp_eval_alsc`、
  `isp_eval_ccm`、`isp_eval_demosaic`、`isp_eval_report`、`isp_eval_cli_args` 静态库，`isp_eval.exe`、
  `isp_eval_synth.exe` 与全部测试可执行构建成功。
- CTest：`30/30` 通过（含 `ccm.color_math`、`ccm.evaluation`），覆盖合同、CLI、io、3dnr、hdrwdr、
  alsc、ccm、demosaic、report 7 项与 synth 6 项。
- 链接核对：`isp_eval.exe` 与 `tests/report/isp_eval_test_report.exe` 的链接命令均真实包含
  `src/io/libisp_eval_io.a`；构建目录无 `fake_file_source` / `isp_eval_report_test_fake_io` 产物，未使用假源。
- 合成样本端到端（生成到 `build/dev/cli_e2e/samples`，报告在 `build/dev/cli_e2e/reports`）：18 个用例
  全部生成成功并经 `isp_eval run` 退出 0，生成 18 份 `summary.txt`、18 份 `metrics.csv`、48 个 ROI 的
  192 个 crop PPM；summary 冻结 18 行与 `synthetic_selfcheck` data_note、CSV 表头与数值/delta/有效性、
  crop PPM 尺寸与 AB 并排/差值像素一致性均核对通过，全部 summary 无 `crop_error`。CCM 三例实际
  verdict 为 `improved`/`improved_with_cost`/`no_significant_change`，与预期一致；18 例中 15 例
  verdict 与样本清单 `# expected_verdict` 一致，3 例不一致如下。

### 已知联调问题（W3/W5/W7 vs W9 样本预期，待原作者确认；W1 未改模块/样本/判定）

实际与预期结论不一致的 3 个用例（其余 15 个用例 verdict 与样本清单 `# expected_verdict` 一致）：

| case_id | 预期 | 实际 | 实际关键信息 |
|---|---|---|---|
| `synthetic_3dnr_ghost` | `improved_with_cost` | `improved` | `side_effect=clean`；`guard_ghost_ratio(B)=0.283615 < 0.30`，detail_loss=18.6% < 20%；注意 ghost_ratio 是运动区差异代理而非直接鬼影率 |
| `synthetic_alsc_overcorr` | `worse` | `unverified` | `verdict_reason=saturated_roi:corner_tl:arm_b`；全部 7 项指标 invalid，副作用 unmeasured |
| `synthetic_demosaic` | `improved` | `improved_with_cost` | `side_effect=cost`：`cost: guard_zipper_increase guard_edge_error_increase`；guard_zipper A=0→B=0.90555，guard_edge_error A=0→B=0.683654 |

复现：先 `powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -Clean`，再
`build\dev\tools\synth\isp_eval_synth.exe --out build\dev\cli_e2e\samples`，然后
`build\dev\src\cli\isp_eval.exe run --manifest build\dev\cli_e2e\samples\<case_id>\manifest.ini --out build\dev\cli_e2e\reports\<case_id>`。
样本与报告输出目录：`build\dev\cli_e2e\`（build 忽略目录，不提交）。

## CLI 用法（`isp_eval`）

```
isp_eval run --manifest <path> --out <dir> [--crop-frame <offset>]
isp_eval --version
isp_eval --help
```

- `run`：加载 schema-1 清单 → 用 `isp_eval_file_source_open` 打开 `arm_a`、`arm_b` 及每个
  `present && valid` 的参考（`valid=no` 或缺失保持 NULL）→ 按 `manifest.module` 调度对应求值器 →
  `isp_eval_report_write`（`evaluator_version` 由构建注入为 `isp-eval 0.1.0+git.<commit>`；
  `--crop-frame` 默认 0）→ 无论成功或失败路径都关闭所有已打开源。
- 选项顺序任意，支持 `--manifest <path>` / `--manifest=<path>` 形式；重复选项、缺值、空值、
  未知选项/位置参数、非十进制或超过 u32 范围的 `--crop-frame` 都返回用法错误 2。
- 退出码：`0` 报告已写出（结论可为 improved/no_significant_change/improved_with_cost/worse/unverified）；
  `2` 用法错误；`3` 清单/文件/源打开/报告写入错误（部分构建缺依赖时也退出 3 并说明缺哪项）；
  `4` 求值器硬错误。错误信息写 stderr。
- 当前为 full build：六个模块均可执行并写出报告/局部图。若后续环境缺少某依赖目标，CMake 仍按目标
  存在性条件构建，缺依赖时 `run` 会退出 3 并说明缺哪项（不写假报告）；当前无此缺项。
- 示例：

```powershell
build\dev\src\cli\isp_eval.exe --version
build\dev\src\cli\isp_eval.exe --help
build\dev\src\cli\isp_eval.exe run --manifest samples\case\manifest.ini --out build\report --crop-frame 0
```

## 目录结构与分工（只读/独占边界见 docs/contract.md §7）

```
CMakeLists.txt          顶层构建（W1 独占；按固定列表自动 add_subdirectory 已存在的子目录）
include/isp_eval/       冻结公共头（W1 独占，各路只读）
  types.h  error.h  frame.h  roi.h  manifest.h  source.h  metric.h  analysis.h  report.h  isp_eval.h
src/core/               isp_eval_core 实现（W1）：类型/错误/帧与ROI校验/NV12→RGB/结果判定/pair reader/ref 检查
src/cli/                isp_eval CLI（W1）：cli_args.{h,c} 纯 C11 入参/帮助/版本；cli_main.c 调度/错误/清理/退出码；
                        CMakeLists.txt 按可用目标条件构建（当前 partial build 自动跳过缺失依赖）
tests/contract/         核心契约单测（W1）
tests/cli/              CLI 最小测试（W1）：cli.args 解析单测、cli.process 真实进程退出码/输出
src/3dnr/, tests/3dnr/, docs/3dnr.md        W3 3DNR 求值器（已合入 329c243）
src/hdrwdr/, tests/hdrwdr/, docs/hdrwdr.md  W4 HDR/WDR 求值器（已合入 4197ef0）
src/io/, tests/io/, docs/io.md              W2 清单解析与 NV12/PPM 流式文件源（已合入 d674acb）
src/alsc/, tests/alsc/, docs/alsc.md        W5 ALSC 求值器（已合入 5b12429）
src/ccm/, tests/ccm/, docs/ccm.md           W6 CCM 色卡求值器（已合入 acf1c47）
src/demosaic/, tests/demosaic/, docs/demosaic.md  W7 Demosaic 求值器（已合入 fe32429）
src/report/, tests/report/, docs/report.md  W8 summary/CSV/局部图报告（已合入 e248a4e）
tools/synth/, tests/synth/, docs/synth.md, samples/  W9 合成自检样本生成器（已合入 3c775ce）
scripts/build.ps1       本机一键构建+CTest 脚本（W1）
docs/contract.md        冻结契约（W1）
```

尚未合入的并行独占目录 / 目标（详见 `docs/contract.md` §7–§8）：

- W10：`tests/qa/**`、`docs/qa.md` → 跨模块独立 QA
- W1（后续）：与原作者确认上述 3 个模块/样本结论差异，以及 W10 合入后的最终复验

各路在自己目录放 `CMakeLists.txt` 即会被顶层自动纳入；独立测试用 `add_test` 挂到 CTest 即可，
无需改顶层 `CMakeLists.txt` 或公共头。

## 契约要点（详见 docs/contract.md）

- 输入：NV12 8-bit（显式宽高、`stride_y/stride_uv`、`frames`、`range=limited|full`、`matrix=bt601|bt709`，无默认值，文件大小精确匹配）与 PPM P6 RGB8 单帧（`maxval=255`，尺寸与清单一致，RGB8 sRGB 编码假设）。
- 清单：schema 1 的严格 `key = value` 文本；场景/模块/来源标识/源帧/曝光组/两臂配置/开关确认/序列边界/ROI/可选参考（`color_chart`、`full_color`、`dark`、`bright`、`motion`、`texture`，带显式 `valid` 与原因）；未知键/缺字段即报错，不默认通过。
- 序列：`start_frame`、`frame_count`、`warmup_frames` 显式；pair reader 流式逐帧对（预热帧 `is_warmup=true`，随后计分帧），不整段驻留内存；A/B 格式/尺寸/帧数/range/matrix 或 ROI/开关不一致 → `UNVERIFIED`。
- 结果：每项指标有 A/B 值、单位、方向、有效性与原因；每模块一项明显副作用（`unmeasured`/`clean`/`cost` + 说明）；五类结论 `improved` / `no_significant_change` / `improved_with_cost` / `worse` / `unverified`；**目标改善但副作用未测 → `unverified`，不写全面改善**。
- 报告（W8）：`summary.txt`（冻结键值行 + 指标表 + 局部图列表，含 `provenance` 与 `data_note` 区分真机与合成自检）、`metrics.csv`（每指标一行 A/B/delta/单位/方向/有效性/原因）及 `crops/<roi>_{off,on,ab,diff}.ppm`（同帧 OFF/ON 局部并排、差异图）。
- 公共头/顶层/契约文档冻结；若需变更由 W1 统一处理并升契约版本。
- **3DNR `ghost_ratio` 说明**：W3 的 `guard_ghost_ratio`（ghost_ratio）是运动边缘掩码上的**运动区差异代理**指标（`sum|B_t-A_t| / sum|A_t-A_{t-1}|`），**不是直接测得的鬼影率/拖影率**；向用户解读时不得表述为“直接测得鬼影率”。

## 遗留与后续

- 尚未合入：仅 W10 `tests/qa`；六个模块与 CLI 已在 full build 下完成 18 个合成自检用例的实际文件验收。
- 待原作者确认/修正的联调差异：`synthetic_3dnr_ghost`（W3 阈值/ghost_ratio 代理指标 0.2836 < 0.30 判 clean，预期 improved_with_cost）、`synthetic_alsc_overcorr`（W5 将饱和角 ROI 判 `unverified`，预期 worse）、`synthetic_demosaic`（W7 guard_zipper/guard_edge_error 判 cost，预期 improved）；W1 未修改这些模块、样本或判定阈值。
- 已实测项：full build 重建、30/30 CTest、report 真实链接 `isp_eval_io` 且无假源、18 个用例的实际 CLI 运行与 summary/CSV/crop 完整性及像素一致性核对（无 crop_error）、15/18 verdict 与预期一致。未测项：W10 独立 QA、真机数据与真实 ISP 效果（合成自检不等同真机验收）。
- 本机缺 Windows SDK，MSVC 工具链当前不可链接；若后续需要 MSVC 构建，需先具备 Windows SDK（本次未安装）。
- 真实数据集/素材未下载、未入 Git；合成样本由 W9 生成器运行时产生。
