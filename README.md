# isp-eval

轻量、文件版的 ISP 模块 A/B 效果对比评估套件（C11 + CMake/CTest，零第三方运行时依赖）。
它比较**同一份源 RAW 经外部 ISP 跑出的 OFF/ON 两组输出**：首版支持 NV12 8-bit 视频序列与
PPM P6 RGB8 单帧（色卡、全色参考、单帧），输出指标 A/B 值、明显副作用检查、五类结论、同帧
OFF/ON 局部并排图/差异图、CSV 和可读摘要。它不实现 ISP，也不直接读取 RAW 或调用设备 SDK。

**当前状态（W1 首批交付）**：已冻结 contract = 1 / manifest schema = 1 的公共头、核心实现、
清单/输入格式与报告契约、目录与测试边界，并带 1 个真实契约单测。六个评估模块、文件读取与清单
解析、报告实现、合成样本生成与独立 QA 由下一批各路并行实现；本批没有写任何占位模块结果。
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

- Configure：GNU 8.1.0，Ninja generator，C11 无扩展，`-Wall -Wextra -Wpedantic` 零告警。
- Build：`isp_eval_core` 静态库 + `isp_eval_contract_test.exe` 全部成功。
- CTest：`1/1 Test #1: contract_core ... Passed`；直接运行测试输出 `contract test: 222 checks passed`。

## 目录结构与分工（只读/独占边界见 docs/contract.md §7）

```
CMakeLists.txt          顶层构建（W1 独占；按固定列表自动 add_subdirectory 已存在的子目录）
include/isp_eval/       冻结公共头（W1 独占，各路只读）
  types.h  error.h  frame.h  roi.h  manifest.h  source.h  metric.h  analysis.h  report.h  isp_eval.h
src/core/               isp_eval_core 实现（W1）：类型/错误/帧与ROI校验/NV12→RGB/结果判定/pair reader/ref 检查
tests/contract/         核心契约单测（W1）
scripts/build.ps1       本机一键构建+CTest 脚本（W1）
docs/contract.md        冻结契约（W1）
```

下一批并行独占目录 / 目标（详见 `docs/contract.md` §7–§8）：

- W2：`src/io/**`、`tests/io/**`、`docs/io.md` → `isp_eval_io`（清单解析、NV12/PPM 流式文件源）
- W3：`src/3dnr/**`、`tests/3dnr/**`、`docs/3dnr.md` → `isp_eval_3dnr`
- W4：`src/hdrwdr/**`、`tests/hdrwdr/**`、`docs/hdrwdr.md` → `isp_eval_hdrwdr`（HDR/WDR）
- W5：`src/alsc/**`、`tests/alsc/**`、`docs/alsc.md` → `isp_eval_alsc`
- W6：`src/ccm/**`、`tests/ccm/**`、`docs/ccm.md` → `isp_eval_ccm`
- W7：`src/demosaic/**`、`tests/demosaic/**`、`docs/demosaic.md` → `isp_eval_demosaic`
- W8：`src/report/**`、`tests/report/**`、`docs/report.md` → `isp_eval_report`
- W9：`tools/synth/**`、`tests/synth/**`、`docs/synth.md`、`samples/**` → `isp_eval_synth`
- W10：`tests/qa/**`、`docs/qa.md` → 跨模块独立 QA
- W1（后续）：`src/cli/**`、`tests/cli/**` → `isp_eval` CLI 与最终集成

各路在自己目录放 `CMakeLists.txt` 即会被顶层自动纳入；独立测试用 `add_test` 挂到 CTest 即可，
无需改顶层 `CMakeLists.txt` 或公共头。

## 契约要点（详见 docs/contract.md）

- 输入：NV12 8-bit（显式宽高、`stride_y/stride_uv`、`frames`、`range=limited|full`、`matrix=bt601|bt709`，无默认值，文件大小精确匹配）与 PPM P6 RGB8 单帧（`maxval=255`，尺寸与清单一致，RGB8 sRGB 编码假设）。
- 清单：schema 1 的严格 `key = value` 文本；场景/模块/来源标识/源帧/曝光组/两臂配置/开关确认/序列边界/ROI/可选参考（`color_chart`、`full_color`、`dark`、`bright`、`motion`、`texture`，带显式 `valid` 与原因）；未知键/缺字段即报错，不默认通过。
- 序列：`start_frame`、`frame_count`、`warmup_frames` 显式；pair reader 流式逐帧对（预热帧 `is_warmup=true`，随后计分帧），不整段驻留内存；A/B 格式/尺寸/帧数/range/matrix 或 ROI/开关不一致 → `UNVERIFIED`。
- 结果：每项指标有 A/B 值、单位、方向、有效性与原因；每模块一项明显副作用（`unmeasured`/`clean`/`cost` + 说明）；五类结论 `improved` / `no_significant_change` / `improved_with_cost` / `worse` / `unverified`；**目标改善但副作用未测 → `unverified`，不写全面改善**。
- 报告（W8）：`summary.txt`（冻结键值行 + 指标表 + 局部图列表，含 `provenance` 与 `data_note` 区分真机与合成自检）、`metrics.csv`（每指标一行 A/B/delta/单位/方向/有效性/原因）及 `crops/<roi>_{off,on,ab,diff}.ppm`（同帧 OFF/ON 局部并排、差异图）。
- 公共头/顶层/契约文档冻结；若需变更由 W1 统一处理并升契约版本。

## 遗留与后续

- 本批未实现：W2 文件读取/清单解析、W3–W7 六个评估模块、W8 报告、W9 合成样本、W10 QA、W1 CLI（`isp_eval`）。当前 `isp_eval_manifest_load_file`、`isp_eval_file_source_open`、`isp_eval_report_write` 与六个 `isp_eval_eval_*` 只有公共声明，链接它们需等对应路交付。
- 本机缺 Windows SDK，MSVC 工具链当前不可链接；若后续需要 MSVC 构建，需先具备 Windows SDK（本次未安装）。
- 真实数据集/素材未下载、未入 Git；合成样本由 W9 生成器运行时产生。
