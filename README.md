# isp-eval：离线对比 ISP 输出

给 `isp-eval` 一对外部 ISP 已导出的同源 OFF/ON 图像，或一份带逐帧观测和独立参考的设备日志，它帮你回答：**目标现象有没有改善？代价是什么？哪些证据还不够？** 例如测标板伪彩，除了看中性细线上的彩纹有没有减弱，还要看真彩细线有没有被一起抹掉。

**[v0.8.1 发布页](https://github.com/Lancerzzzz/isp-eval/releases/tag/v0.8.1)** · [Windows x64 ZIP](https://github.com/Lancerzzzz/isp-eval/releases/download/v0.8.1/isp-eval-v0.8.1-windows-x86_64.zip) · [Linux x86_64](https://github.com/Lancerzzzz/isp-eval/releases/download/v0.8.1/isp-eval-v0.8.1-linux-x86_64.tar.gz) · [Linux i686](https://github.com/Lancerzzzz/isp-eval/releases/download/v0.8.1/isp-eval-v0.8.1-linux-i686.tar.gz)

核对发布页的 SHA-256，完整解压，按[快速开始](#快速开始)跑一组标板合成例。先看 `summary.txt` 的结论、原因和代价，再看 `metrics.csv` 的数值、方向和有效位；也可以用浏览器打开单文件离线报告。**未验证不等于没变化，未测量不等于没有副作用。** 工具不调 ISP 参数、不驱动设备、不采集帧，也不接收 RAW/Bayer 或视频容器。

## 能评估什么

### 图像输出：`run`

v0.8.1 发布包有 **25 个既有图像模式和 2 个显式选用的增强模式**。图像清单和契约版本都是 `1`。按模块读取 **8-bit NV12** 或 **单帧 PPM P6 RGB8**，不是每个模块都支持两种；不支持 10/12-bit 或其他 YUV 布局。清单指定目标区（`primary`）和相应保护区（`guard` 或约定的复用区域）；选区及格式不满足要求时，缺失的证据不能用全图均值补上。

| 用途 | 清单 `module` | 输入要点 |
| --- | --- | --- |
| 基线画质：镜头校正、去马赛克、色彩、时域降噪、动态范围 | `alsc`、`demosaic`、`ccm`、`3dnr`、`wdr`、`hdr` | 依模块选择平场、边缘、色卡、静态/运动、亮暗等区域。`ccm` 需要独立色块目标；`3dnr` 需要连续 NV12 帧，HDR/WDR 比较同曝光组的输出，不做曝光融合。 |
| 细节 | `dpc`、`despike`、`luma_nr`、`chroma_nr`、`sharpness` | 依模块选缺陷区、平区或边缘，另保留有细节的保护区。原 `chroma_nr` 是**单帧**原生 UV 空间分析，不测帧间色噪。 |
| 光学与前级输出域 | `obc`、`crosstalk`、`lsc`、`false_color`、`pfc` | 选暗场、平场或指定边缘等。[`lsc`](docs/lsc.md) 与 `alsc` 都要中心和四角；`lsc` 复用这五个区测保护，额外 `guard` 不参与计分。 |
| 与独立目标比较 | `color_to_gray`、`hsv`、`saturation`、`contrast_brightness`、`gamma`、`adaptive_gamma`、`color_transform`、`dehaze`、`temperature_compensation` | 还须提供该模块规定的独立 PPM 目标，如 `ref.color_chart`、`ref.full_color` 或 `ref.dark` / `ref.bright`；不能直接拿 OFF 当目标。 |
| 已知标板伪彩 | `false_color_chart` | 只测一对 NV12 帧。需已知中性细线、真彩细线及同色均匀宽带，可另设中性平窗；不需要独立 PPM。 |
| 实验性多帧亮度降噪 | `luma_nr_multiframe` | 静态同源 NV12，允许输入 4–64 对连续计分帧，优先用 16–64 对；指定真平区与可辨纹理保护区，核对曝光、帧序和预热；不需要独立 PPM。 |

**去马赛克（[`demosaic`](docs/demosaic.md)）需要三张图：** A、B 是同源输出，各为一张单帧 PPM P6 RGB8 图像；另在 `[ref.full_color]` 中指定一张同尺寸的独立全彩参考（也是单帧 PPM P6 RGB8，`valid = yes`）。如果其他输入有效但清单未声明这个参考，`run` 仍写出报告并返回 `0`，目标指标无效，判定为 `unverified`（`missing_reference:full_color`）、副作用为 `unmeasured`。如果声明了有效参考但文件打不开，`run` 退出 `3`，不写报告。

原 [`false_color`](docs/false_color.md) 可用于自然图的中性边缘候选：在 A 臂亮度边缘掩码上测离中性色度，需要 A 侧的假彩来源线索和真彩保护，不会证明灰色外观就是真中性。[`false_color_chart`](docs/false_color_chart.md) 则依赖操作者已知的标板材料，分测交流彩纹、直流偏色和真彩细节；二者不互相替代。输入和保护区要求见[图像输入指南](docs/image-input.md)和[完整契约](docs/contract.md) §3、§11–12；公共目标独立性检查及 [`dehaze`](docs/dehaze.md) 的局部近似目标拒判例外见 §12.2.1。

### 时序与设备日志：`trace`

支持 **15 个日志族**：AE（`ae_stats`、`ae_control`、`ae_flicker`、`ae_policy`）、AWB（`awb_stats`、`awb_control`）、AF（`af_query`、`af_window`、`af_search`）、状态（`init_gain`、`bypass`、`iq_load`、`dummy`、`day_night`）及 `rgbir`。输入是 `trace_schema = 1` 清单、固定 22 个核心列的逐帧 CSV、`[values]` 声明的原始观测列，以及各族要求的独立参考和场景事件。

分别读 `log_format`（日志格式）、`controlled_ab`（受控对比）、`hardware_evidence`（日志内执行证据）和 `side_effect`（代价），不要合并成一次通过。按场景相对时间检查事件和帧；同帧号或 `stable=yes` 不能证明同步或执行。即使 `device_record` 得到 `confirmed`，也只表示日志内部证据一致，不认证设备身份、来源、寄存器、标定或真机画质。合成日志的硬件项恒为 `unverified`。`rgbir` 不给受控 A/B 改善结论；`dummy` 仅为接口占位，受控 A/B 和硬件项恒 `unverified`、代价 `unmeasured`。多参考的帧级字段限制和 CLI 原因码优先级见[完整契约](docs/contract.md) §13 和[日志 I/O](docs/trace_io.md)。

### 合成样本与离线报告

- **合成例**：发布包的 `isp_eval_synth_p0` 可生成 9 例输入；其中标板与多帧亮度各 3 例可评估。`chroma_nr_multiframe` 的 3 例**仅供准备输入**，发布包未链接该求值器，`run` 退出 `3` 且无报告；原单帧 `chroma_nr` 可用，包里的 `isp_eval_synth_detail` 可生成对应例。源码还可构建[基线](docs/synth.md)、[细节](docs/synth_detail.md)、[光学](docs/synth_optics.md)、[目标参考](docs/synth_render.md)及[日志](docs/synth_trace.md)五套生成器，共 77 个图像、45 个日志自检场景（不含上述 9 例）。见[增强示例](docs/p0-examples.md)和[样本说明](samples/README.md)。`synthetic_selfcheck` 不是实机验证；仓库不附真实数据集、设备日志或 SDK。
- **`report`**：只读已有结果的 `summary.txt`、`metrics.csv` 和报告引用的 `crops/`，不读原图、原始日志或清单，不重算或改变判定。局部图内嵌在单个 HTML，不需要 JavaScript、外链或网络；缺图会标原因。支持将既有模块的 v0.5.0 报告目录转成 HTML；原版 v0.7.0 不识别新增增强模式的报告目录。已经生成的 HTML 可独立移动和打开。分享前先检查内嵌局部图和设备、场景、配置等文本。见 [HTML 契约](docs/html_report.md)和 [HTML 验证](docs/qa_html.md)。

## 快速开始

用同一例走完全程：`false_color_chart_benefit`。样本有已知中性细线和真彩对照，只在 B 中减弱中性线上的彩纹；生成的是输入，不是预先写好的结论。

### Windows x64 便携包（PowerShell）

在下载目录运行 `Get-FileHash -Algorithm SHA256 -LiteralPath .\isp-eval-v0.8.1-windows-x86_64.zip`，与[发布页](https://github.com/Lancerzzzz/isp-eval/releases/tag/v0.8.1)核对，**不一致则停止**。包未签名；从可信发布页下载并完整解压。进入解压后的 `isp-eval-v0.8.1-windows-x86_64`（含 `bin`），使用可写、较短的 ASCII 路径；当前系统代码页无法表示的字符可能导致打开失败。发布包在 Windows 10 Pro x64 22H2 上实测，使用 PowerShell 5.1 或更新版，无需安装工具链。

```powershell
& {
    $ErrorActionPreference = 'Stop'
    .\bin\isp_eval.exe --version
    if ($LASTEXITCODE -ne 0) { throw '版本查询失败' }
    New-Item -ItemType Directory -Path demo-input | Out-Null
    .\bin\isp_eval_synth_p0.exe --out demo-input --module false_color_chart
    if ($LASTEXITCODE -ne 0) { throw '样本生成失败' }
    .\bin\isp_eval.exe run --manifest demo-input\p0\false_color_chart_benefit\case.ini --out demo-result
    if ($LASTEXITCODE -ne 0) { throw '图像评估失败' }
    Get-Content demo-result\summary.txt
    Import-Csv demo-result\metrics.csv | Format-Table metric_id,a_value,b_value,delta,valid -AutoSize
    .\bin\isp_eval.exe report --input demo-result --out demo.html
    if ($LASTEXITCODE -ne 0) { throw 'HTML 生成失败' }
}
```

### Linux x86 便携包（Bash）

常规 64 位 x86 Linux 选 `x86_64`，确需 32 位程序才选 `i686`。在下载目录用 `sha256sum` 核对所选归档与[发布页](https://github.com/Lancerzzzz/isp-eval/releases/tag/v0.8.1)上的摘要；一致后用 `tar -xzf <归档文件>` 完整解压到干净的可写位置，再进入解压后的 `isp-eval-v0.8.1-linux-<架构>`（含 `bin`）。环境以 Ubuntu 22.04 用户态（glibc 2.35）或更新且 ABI 兼容的 GNU/Linux 为准；不承诺 musl/Alpine。i686 需要 32 位加载器与 glibc，在 x86_64 内核上还需 IA32 兼容，单个输入文件上限为 2,147,483,647 字节。详见 [Linux 包须知](docs/linux-package.md)和包内 `RUNTIME.txt`。

```bash
(
  set -e
  sha256sum --strict -c SHA256SUMS
  ./bin/isp_eval --version
  mkdir demo-input
  ./bin/isp_eval_synth_p0 --out demo-input --module false_color_chart
  ./bin/isp_eval run --manifest demo-input/p0/false_color_chart_benefit/case.ini --out demo-result
  cat demo-result/summary.txt demo-result/metrics.csv
  ./bin/isp_eval report --input demo-result --out demo.html
)
```

在浏览器里打开 `demo.html`。如果已有 `demo-result`，只需要上面的 `report` 一行，换一个尚不存在的 HTML 文件名即可；可不保留 `demo-input`。`--out` 的父目录须已存在。生成器要求空目录；`run` / `trace` 请用新目录以免覆盖旧结果，`report` 拒绝覆盖已有文件。CLI 的退出码 `0` 只表示报告已写出；`2` 是用法错误，`3` 是输入、文件、输出或缺少模块等错误，`4` 是内部或求值硬错误。

### 从源码构建

源码仓库不含预编译程序；GitHub 的 “Source code” 归档也不是便携包。项目用 C11 与 CMake/CTest（CMake ≥ 3.16）。Windows 在**源码根目录**用源码自带的 [构建脚本](scripts/build.ps1)（不会安装工具），或按 [Linux 构建与验收指南](docs/linux-package.md)了解 Linux 工具链。在源码根目录用 Ninja 构建时，可执行文件位于 `build/dev/src/cli/` 和 `build/dev/tools/<生成器目录>/`，不是 `bin/`。

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -Clean
.\build\dev\src\cli\isp_eval.exe --help
.\build\dev\src\cli\isp_eval.exe trace --manifest docs\trace_example.ini --out build\trace-example
Get-Content build\trace-example\summary.txt
Import-Csv build\trace-example\metrics.csv | Format-Table metric_id,a_value,b_value,delta,valid -AutoSize
.\build\dev\src\cli\isp_eval.exe report --input build\trace-example --out build\trace-example.html
```

脚本默认构建到 `build/dev` 并运行 CTest；工具未被找到时可设置 `ISP_EVAL_CMAKE`、`ISP_EVAL_CC` 分别指向已安装的 CMake 和 MinGW-w64 GCC。手动构建可用 `cmake -S . -B build/dev -G Ninja`（可加 `-DCMAKE_C_COMPILER=<编译器>`；Windows 也可选 `-G "MinGW Makefiles"`）、`cmake --build build/dev --parallel`、`ctest --test-dir build/dev --output-on-failure`。标板例在源码树用 `build/dev/tools/synth_p0/isp_eval_synth_p0` 与 `build/dev/src/cli/isp_eval` 替换便携路径，Windows 加 `.exe`。发布包也能跑日志例：把 [`trace_example.ini`](docs/trace_example.ini) 和 [`trace_example_frames.csv`](docs/trace_example_frames.csv) 原样保存到同一目录，并给 `bin` 下的 CLI 传入该 INI 路径；它们不在包内。

## 指标怎样设计，结果怎样读

**先确认可比，再算差值。** 图像 A 是 OFF，B 是 ON。用同一上游帧、同一曝光组和相同处理条件，除待测设置外保持一致；核对裁切、采样相位、尺寸、量程、矩阵、帧序和预热。同一机位的两次独立拍摄不是同源。日志要对照同类扰动和独立参考，按相对时间与容差配对，并核对请求、读回、实际应用等执行证据。

### 用标板例读懂收益、代价与拒判

在已知中性细线区，取 NV12 的原生 UV 向量 `C = (U−128, V−128)`，每臂减去本区的平均向量，算 `sqrt(mean(||C−mean(C)||²))`。这是交流彩纹幅度（单位 `C code`，原生 8-bit 色度码值），**不是**平均偏色。只有亮度结构、配对、中性与伪彩归因证据成立才用于 `neutral_false_chroma`；多个合格区按 UV 采样点数合并平方再开根。另一方面，`color_fine_detail` 看真彩细线的去均值 UV RMS，`color_wide_chroma` 看 A 臂选定宽带材料在同一坐标上的平均 UV 向量离中性的距离。再分看亮度结构、DC 偏色与配对相位；只把目标变小可能只是去色。

同一生成命令写出的标板样本实跑如下（A → B，均为 `C code`，取近似值）：

| 样本 | 中性线 `neutral_false_chroma` | 真彩细线 / 宽带 | 应怎样解读 |
| --- | --- | --- | --- |
| `benefit` | 27.911 → 2.607 | 24.235 与 61.717 均不变 | `improved / clean`：目标改善，已测保护项未检出超限损害。 |
| `cost` | 27.911 → 2.607 | 24.235 → 4.728 / 61.717 → 12.042 | `improved_with_cost / cost`：同样的彩纹减弱，但真彩细线与宽带同时掉色。 |
| `identity` | 27.911 → 27.911 | 均不变 | `no_significant_change / clean`：可比但未检出显著变化；不是证据不足。 |
| [缺少基线的合成对照](docs/p0-examples.md#复现目标无效但保护区受损) | 无效；观察值 `neutral_observed_chroma` 为 2.607 → 2.607 | 仍测得细线与宽带损失 | `unverified / cost`：不能确认有可归因的基线伪彩，但不能忽略已测真彩损害。 |

后一个对照只在合成副本中把 `benefit` 的 B 用作 `cost` 的基线 A，见链接中的复现步骤；**不要用拼接来构造真实 OFF/ON**。这些数值是合成数据的实跑结果，不是实机效果或放行门限。

### 两种不同的信号：帧间亮度与 AE 事件

- **实验性多帧亮度**：在可用平区里，每个原生 Y 像素按时间算 `N` 帧的样本方差（先减去该像素的时间均值，平方和除以 `N−1`），对像素平均再开根。有效的 `luma_temporal_noise` 越低表示本窗口的时间波动越小，单位为 `Y code`；`y_window_temporal_rms` 是原始观察量，不自动具备目标资格。时间均值图里的强弱纹理也要分别保护；这个量不能定位噪声来源，和原单帧 `luma_nr` 的空间分析或单帧 `chroma_nr` 的 UV 空间分析不是一回事。见[多帧指标与门控](docs/luma_nr_multiframe.md)。
- **AE 日志例**：[`ae_control`](docs/trace_ae_control.md) 用每帧 `ae_control_luma` 和独立 `target_luma`。按时间容差配对并用两帧时间均值，取扰动之后的配对。`ae_settle_time_ms` 是首次连续两对都进入目标 ±8 `code8` 的第一对时间减事件时间；`ae_luma_error` 是各臂事后配对的平均绝对亮度误差（`code8`）。两项都越低越好。公开合成例的目标为 128、扰动在 1000 ms，A 从 1120 ms、B 从 1040 ms 起满足连续两对，因此收敛耗时 120 → 40 ms，平均误差 11.833 → 6.667 `code8`。还要看 `ae_oscillation_count`：忽略距目标不足 4 `code8` 的点，数目标两侧误差符号的翻转，此例为 0 → 0。更快却多振荡仍有代价。此例 `log_format=valid`、`controlled_ab=improved`、`side_effect=clean`，硬件证据仍是 `unverified`。这些阈值是本模块规则，不是通用画质标准。

### 对照报告字段

`summary.txt` 给图像的 `verdict` / `verdict_reason`，或日志三类结论及原因；另看 `side_effect` / `side_effect_note`，以及 `provenance`、`data_note` 和 `evaluator_version`。`metrics.csv` 的 `role` 区分目标 `target` 与保护/诊断等非目标行，`direction` 指明增减哪个有利（`none` 不按单向解读），`a_value` / `b_value` 和 `delta = B − A` 都按 `unit` 解读。`valid=false` 时数值留空，查 `invalid_reason`；有数值的观察量也不能当合格目标。`unmeasured` 表示保护证据不足，`clean` 不是绝对无损；`unverified` 可以与独立的 `cost` 同时出现。没有覆盖所有模块的总分或通用放行门限。

图像 `crops/` 有同帧的 OFF、ON、并排 AB 与逐通道绝对差异图；`--crop-frame` 改的是展示的计分帧偏移，不改计分。`crop_error` 表示相应局部图缺失；日志不出裁图。指标公式、字段和模块差异见[模块与指标文档](docs/README.md)、[结果指南](docs/results.md)和[报告格式](docs/report.md)。

## 换成自己的输入：先排除常见误判

1. **图像**：复制对应合成例的清单结构，不要沿用它的分辨率或选区。按[图像清单格式](docs/image-input.md)填 `schema = 1`、两臂布局、配对和开关记录、帧窗、ROI，以及所需的独立目标；NV12 要核对行跨度、量程、矩阵和实际文件字节数。增强模式另见[专用输入契约](docs/p0-evaluators.md)，多帧亮度只有确认静态才填 `static_scene_confirmed = yes`。相对媒体路径从清单所在目录解析。只有确认开关才填 `switch_confirmed = yes`；`real_device` 是来源声明，不是工具认证。用 `run --manifest <你的清单> --out <新报告目录>`。
2. **日志**：从[日志输入格式](docs/trace-input.md)和[可运行的日志示例](docs/trace_example.md)开始。准备两臂逐帧原始值、独立参考及事件；按 `[values]` 写观测名和单位，不要把求值器输出的 `ae_settle_time_ms` 等指标放回输入。用 `trace --manifest <你的清单> --out <新报告目录>`。如有多路参考，还要核对清单级和帧级各自能表达的证据。
3. **复核高风险结果**：
   - **细线、真彩和偏色**：近灰不证明中性；真彩错标、宽带不匀、共同色偏、过小平窗或原生 UV 上不可辨的细线会误导比较。核对材料、照明和原生选区，分开查 AC 彩纹、DC 偏色和真彩保护。AC/DC 差值接近预算时，末位浮点舍入可能翻转临界判定，显示的数值也已舍入；在同一原生码值与 ROI 上复核，不用临界结果自动放行。
   - **几何错位**：裁切、位移、UV 采样相位变化可能像去色或失去细节。核对导出记录和原位 Y/UV；不要靠插值或移动 ROI “修”出改善。相位线索不是物理位移证明。
   - **短窗、运动、坡度与纹理**：多帧比较优先取按索引对齐的长静态窗，核对曝光、预热、丢帧或冻结，比较多个真正平坦的区域和分开的强弱纹理区。斜坡、半区渐变、局部微移、重复纹理和相关噪声会错报或漏报。固定图案噪声（FPN）可能和纹理变化混淆；单对裁图不证明时域变化、采集历史或因果。

详见[判断误差与复核](docs/p0-limitations.md)、[伪彩复验](docs/validation/false-color.md)和[降噪验证记录](docs/validation/noise.md)。[外部数据集索引](docs/datasets/README.md)与[元数据 CSV](datasets/catalog/samples.csv)只列来源、许可和校验等信息，不附也不下载媒体；ISO 配对、立体左右目或曝光组不能直接当作 ISP OFF/ON。

## 授权

本仓库项目自有部分采用 [MIT License](LICENSE)。任何个人和组织都可免费商用，无需支付授权费；可修改、闭源集成和再分发，不要求公开修改后的源码。分发软件副本或实质性部分时，须保留版权声明和许可声明；建议随附完整 `LICENSE`。可在文档或分发说明中附上出处，例如：

```text
isp-eval — Lancerzzzz — https://github.com/Lancerzzzz/isp-eval
```

出处链接不能替代许可文本，也不要求在产品界面展示署名。第三方组件、数据集与外部样本按各自许可使用；本项目不替它们授权。已发布的 v0.8.1 包不包含这份项目 `LICENSE`，其第三方声明不变。

<details>
<summary>版本历史（已公开标签）</summary>

| 标签 | 主要变化 |
| --- | --- |
| [v0.8.1](https://github.com/Lancerzzzz/isp-eval/releases/tag/v0.8.1) | 修复跨平台清单路径、trace 目录拒错、离线裁图路径和测试浮点比较；不改评分。提供 Windows x64、Linux x86_64 / i686 便携包；见 [Linux 验收记录](https://github.com/Lancerzzzz/isp-eval/actions/runs/52152166254/attempts/1)。 |
| [v0.8.0](https://github.com/Lancerzzzz/isp-eval/tree/v0.8.0) | 加入标板伪彩与实验性多帧亮度双模式及配套合成例，不替代旧模块；多帧色度只供输入准备。 |
| [v0.7.0](https://github.com/Lancerzzzz/isp-eval/tree/v0.7.0) | 原 `false_color` 加入有限的 A 侧来源证据门控；不改原指标及门限，保留[复验记录](docs/validation/false-color.md)。 |
| [v0.6.0](https://github.com/Lancerzzzz/isp-eval/tree/v0.6.0) | 新增离线 HTML `report`、独立 HTML QA 与外部数据集元数据导航。 |
| [v0.5.0](https://github.com/Lancerzzzz/isp-eval/tree/v0.5.0) | 新增 15 个 `trace` 日志族、45 例合成日志与独立 QA。 |
| [v0.4.0](https://github.com/Lancerzzzz/isp-eval/tree/v0.4.0) | 新增 9 个独立目标参考模块、27 例合成图像及 QA。 |
| [v0.3.0](https://github.com/Lancerzzzz/isp-eval/tree/v0.3.0) | 新增 5 个光学/前级输出域模块、16 例合成图像及 QA。 |
| [v0.2.0](https://github.com/Lancerzzzz/isp-eval/tree/v0.2.0) | 新增 5 个细节模块、15 例合成图像及 QA。 |
| [v0.1.0](https://github.com/Lancerzzzz/isp-eval/tree/v0.1.0) | 6 个基线模块、19 例合成图像、同源 YUV 用法。 |

历史验收和覆盖边界见[验证与能力清单](docs/next.md)，不等同于真实设备验收。

</details>
