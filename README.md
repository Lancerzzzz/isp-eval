# isp-eval

轻量、文件版的 ISP 模块 A/B 效果对比评估套件（C11 + CMake/CTest，零第三方运行时依赖）。
它比较**同一份源 RAW 经外部 ISP 跑出的 OFF/ON 两组输出**：首版支持 NV12 8-bit 视频序列与
PPM P6 RGB8 单帧（色卡、全色参考、单帧），输出指标 A/B 值、明显副作用检查、五类结论、同帧
OFF/ON 局部并排图/差异图、CSV 和可读摘要。它不实现 ISP，也不直接读取 RAW 或调用设备 SDK。

**当前状态（W1 后续批次）**：contract = 1 / manifest schema = 1 保持冻结；已合入 W3 3DNR
（提交 `329c243`，目标 `isp_eval_3dnr`）与 W4 HDR/WDR（提交 `4197ef0`，目标 `isp_eval_hdrwdr`）
并复跑测试通过；W1 纯 C11 CLI（`src/cli/`、`tests/cli/`）已交付：入参解析、调度、错误处理、
资源清理、退出码、最小测试与 README 用法。W2 文件读取/清单解析、W5 ALSC、W6 CCM、W7 Demosaic、
W8 报告、W9 合成样本与 W10 QA 尚未合入，因此 CLI 当前是**部分构建（partial build）**：
`--version`/`--help`/用法错误可用，`run` 在缺依赖时明确报错退出 3、不写假报告；缺项合入后
CMake 自动启用完整流程。完整契约见 [`docs/contract.md`](docs/contract.md)，公共 API 见 `include/isp_eval/`。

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
  `isp_eval CLI: partial build; missing target(s): isp_eval_io;isp_eval_alsc;isp_eval_ccm;isp_eval_demosaic;isp_eval_report`。
- Build：`isp_eval_core`、`isp_eval_3dnr`、`isp_eval_hdrwdr`、`isp_eval_cli_args` 静态库，`isp_eval.exe`
  与各测试可执行全部成功。
- CTest：`6/6` 通过：`contract_core`（227 checks）、`cli.args`（98 checks）、`cli.process`（57 checks）、
  `3dnr.analysis`（270 checks）、`hdrwdr.hdr`（155 checks）、`hdrwdr.wdr`（133 checks）。
- 另对完整 CLI 源码（全部 `ISP_EVAL_CLI_HAVE_*` 置 1）做过 `-std=c11 -Wall -Wextra -Wpedantic -Werror`
  编译检查（仅编译到目标文件，不链接），无告警；真实全链路运行验收待 W2/W5/W6/W7/W8 合入后完成。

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
- 当前部分构建行为：`--version`、`--help`、用法错误正常可用；`run` 检测到 `isp_eval_io` /
  `isp_eval_report` / 模块目标缺失时直接退出 3 且不创建输出目录、不写报告；待 W2/W5/W6/W7/W8
  目标到齐后同一命令自动走完整流程（CMake 根据目标存在性切换编译分支）。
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
scripts/build.ps1       本机一键构建+CTest 脚本（W1）
docs/contract.md        冻结契约（W1）
```

尚未合入的并行独占目录 / 目标（详见 `docs/contract.md` §7–§8）：

- W2：`src/io/**`、`tests/io/**`、`docs/io.md` → `isp_eval_io`（清单解析、NV12/PPM 流式文件源）
- W5：`src/alsc/**`、`tests/alsc/**`、`docs/alsc.md` → `isp_eval_alsc`
- W6：`src/ccm/**`、`tests/ccm/**`、`docs/ccm.md` → `isp_eval_ccm`
- W7：`src/demosaic/**`、`tests/demosaic/**`、`docs/demosaic.md` → `isp_eval_demosaic`
- W8：`src/report/**`、`tests/report/**`、`docs/report.md` → `isp_eval_report`
- W9：`tools/synth/**`、`tests/synth/**`、`docs/synth.md`、`samples/**` → `isp_eval_synth`
- W10：`tests/qa/**`、`docs/qa.md` → 跨模块独立 QA
- W1（后续）：依赖合入后的 CLI 全链路联调与最终集成（`isp_eval` 仍由 W1 独占维护）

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

- 仍需合入/联调：W2 `src/io`（清单解析、NV12/PPM 文件源）、W5 `src/alsc`、W6 `src/ccm`、W7 `src/demosaic`、W8 `src/report`、W9 `tools/synth`、W10 `tests/qa`。这些合入后 `isp_eval` 会自动从 partial build 切到 full build；真实全链路验收（清单加载、源打开/关闭、A/B 对齐、调度、报告/局部图写出与退出码 0/3/4、异常路径资源清理）在后续任务完成。
- 当前仍只有公共声明、尚不能链接的符号：`isp_eval_manifest_load_file`、`isp_eval_file_source_open`、`isp_eval_report_write`、`isp_eval_eval_alsc/ccm/demosaic`；`isp_eval_eval_3dnr/hdr/wdr` 已由 W3/W4 提供。
- 本机缺 Windows SDK，MSVC 工具链当前不可链接；若后续需要 MSVC 构建，需先具备 Windows SDK（本次未安装）。
- 真实数据集/素材未下载、未入 Git；合成样本由 W9 生成器运行时产生。
