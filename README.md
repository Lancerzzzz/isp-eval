# isp-eval 0.8.1

轻量、文件版的 ISP 模块 A/B 效果对比、设备日志证据评估与离线视觉报告套件（纯 C11 + CMake/CTest，零第三方运行时依赖）。

`isp-eval` 有三条命令：

- `run`（图像 schema 1）：比较同一源输入经外部 ISP/处理链输出的 OFF/ON 文件，完整双模块构建覆盖 **25 个既有图像模块和两种可选增强模式**；既有模式按各自约定读取 NV12 或 PPM，增强模式仅接受 8-bit NV12。不评估 ISP 内部实现。
- `trace`（trace schema 1）：读取本地设备日志清单、固定 22 核心列逐帧 CSV、`[values]` 声明的真实逐帧原始观测列、独立参考与场景事件，覆盖 **15 个设备/日志族**，只做本地日志证据与受控参考评估。
- `report`（v0.6.0 新增）：读取现有 `run`/`trace` 报告目录（`summary.txt`、`metrics.csv` 与 `crops/` 引用），生成单文件离线 HTML 视觉报告；不读取原图/原始媒体/清单、不重算指标、不改变判定、不驱动 ISP。

当前产品版本：`0.8.1`（`ISP_EVAL_VERSION_STRING = "0.8.1"`），契约版本、图像清单及 trace schema 均仍为 `1`。本补丁修复跨平台清单路径、trace 目录拒错和离线裁图路径兼容性，并修正测试的浮点比较；不改变评分或 v0.8.0 的双模块范围：显式选择的 `false_color_chart` 和实验性 `luma_nr_multiframe` 不替代旧模块。v0.6.0 引入离线 `report`，v0.7.0 的原 `false_color` 来源证据有限修复保留。

## 什么时候会误判，怎样复核

| 模式 | 容易拒判、错报或漏测的情况 | 怎么复核 |
| --- | --- | --- |
| `false_color_chart` | A/B 必须同源对齐，图样须有已知中性细线、真彩细线及同色均匀宽带。小平窗、矛盾背景、宽带不均、错标、无可辨重复或双半区边缘支持、共同色偏、裁剪位移、采样相位不明，都可能让目标或代价无法可靠归因。 | 核对材料和原生 Y/UV 坐标；分别看交流彩纹、均值偏色及真彩保护。等界浮点舍入可能造成误判，勿仅凭显示值放行；单区相位线索不等于真的去色。 |
| `luma_nr_multiframe`（实验性） | 仅诊断已有的静态同源 NV12，要求曝光、帧序、预热及布局一致，主区真平，保护区有可辨纹理。短窗、坡度/半区渐变、局部小移、重复纹理、边界换样、重噪、时序相关或纹理消失都可能导致拒判、错定位或漏测。 | 优先长窗；对照多个真实平区与分开的强弱纹理区，复查原始量、选区和帧序。单对裁图不证明时域变化、固定图案噪声（FPN）、采集历史或因果。 |

**先读判定和代价，再看 CSV 有效位。** `improved` 与 `improved_with_cost` 不同；`unverified` 不是改善，也可同时有独立实测的 `cost`。`unmeasured` 表示保护证据不足；无效指标不是零，原始观察量不是合格目标。`clean` 只表示有效的保护项未检出超限损害，不代表绝对无损。请人工看图并用独立记录或其他可比窗口交叉验证。详见[判断误差与复核](docs/p0-limitations.md)和[可复现示例](docs/p0-examples.md)。

## 能做什么、不能做什么

- **能做**：离线比较外部 ISP 输出的 OFF/ON 文件；离线检查设备/日志族字段、事件、参考与逐帧观测的一致性（15 个日志族）；输出可复现的 `summary.txt`、`metrics.csv`，图像路径还会生成同帧 `crops/` PPM 局部图；对已有报告目录生成单文件离线 HTML 视觉报告（内嵌局部图，无 JavaScript/外链/网络请求）。
- **不能做**：不实现 ISP、不读取 RAW/Bayer、不驱动或控制 ISP 设备、不采集帧、不依赖 ISP SDK、不访问网络或真实硬件；`report` 也不读取原图/原始媒体/清单或重算指标。仓库不附带真实数据集、真实设备日志、SDK 或预编译二进制；所有样本均需在本地生成。
- **覆盖不等于实机验收**：完整构建的 27 个图像模式和 15 个日志族只是文件/日志能力，不是实机画质或硬件验收。
- **DUMMY 仅占位**：`S04 dummy` 的 `dummy_interface_flag` 只是能力/接口标记；`controlled_ab` 与 `hardware_evidence` 恒 `unverified`、`side_effect=unmeasured`，不产生质量收益，也不验证真实设备行为。
- **合成与实机分开**：仓库内附带及生成器产出的样本与示例均标记为 `provenance = synthetic_selfcheck`，仅用于验证格式、解析、报告和判定链路（测试中另有用于验证 `real_device`/`device_record` 校验分支的合成夹具，仓库不包含真实数据集或真实设备日志）；`real_device`（图像）或 `device_record`（日志）只是用户对输入来源的声明，工具不签名、不核验来源。`synthetic_selfcheck` 的日志报告强制 `hardware_evidence=unverified`；`device_record` 下的 `hardware_evidence` 也只表示日志字段/事件/参考/观测内部一致，不代表真实设备、真实传感器、RAW 内部处理、寄存器/标定或真机画质。所有报告都不能替代真实同源数据、真实 ISP 输出或设备闭环验收。

## 27 个图像模式（`run`，25 个既有 + 2 个增强）

| 分组 | 数量 | token |
|---|---|---|
| v0.1.0 基线 | 6 | `alsc`、`demosaic`、`ccm`、`3dnr`、`wdr`、`hdr` |
| v0.2.0 细节 | 5 | `dpc`、`despike`、`luma_nr`、`chroma_nr`、`sharpness` |
| v0.3.0 光学/前级输出域 | 5 | `obc`、`crosstalk`、`lsc`、`false_color`、`pfc` |
| v0.4.0 目标参考离线 | 9 | `color_to_gray`、`hsv`、`saturation`、`contrast_brightness`、`gamma`、`adaptive_gamma`、`color_transform`、`dehaze`、`temperature_compensation` |
| v0.8.0 双模块范围 | 2 | `false_color_chart`、`luma_nr_multiframe`（实验性） |

- **增强示例**：`isp_eval_synth_p0` 默认生成九例合成输入；完整双模块 CLI 只可测标板三例和多帧亮度三例。`chroma_nr_multiframe` 三例仅供准备输入，运行会提示缺库、退出 `3` 且不写报告。原单帧 `chroma_nr` 仍可用。先按 [`docs/p0-examples.md`](docs/p0-examples.md) 核对格式、来源、ROI 支撑和配对。

- 输入只接受同源、同场景、同帧范围的 OFF/ON 外部输出文件（NV12 8-bit 或 PPM P6 RGB8）；v0.4 的 9 个模块还需要独立的 PPM 目标参考（`ref.full_color` / `ref.color_chart` / `ref.dark` / `ref.bright` 等，按模块要求）。
- **`lsc` 输入约定**：与 `alsc` 相同，必须同时提供 `center`、`corner_tl`、`corner_tr`、`corner_bl`、`corner_br` 5 个 `primary` ROI；保护区复用这 5 个区域（中心压暗、高光截断、过补偿、角部色偏与角部空间噪声），额外 `guard` 非必需且不参与 LSC 计分（只做越界校验）。详见 [`docs/lsc.md`](docs/lsc.md) 与 [`docs/contract.md`](docs/contract.md) §3/§11。
- **目标参考独立性与去雾例外**：公共规则只保守排除按声明转换后与 arm A 计分帧**整帧逐像素完全相同**的目标参考（色卡为全部网格单元 RGB 均值相同），原因 `reference_equals_input:<kind>[:full_image|:grid]:frame=<n>`；对公共规则本身，只差 1 像素/通道或仅局部相同不拒绝。**`dehaze` 是明确例外**：整帧与 A 相同，或 `haze_region` 内 A 相对目标的 RGB MAE、luma MAE、contrast error、chroma error 四项均 `<= 0.25 code8`（例如局部与 A 相同、局部仅差 1 像素/通道或近似相同）时，判 `unverified`，原因 `scene_not_triggered:arm_a_matches_target_reference`（全部指标无效、`side_effect=unmeasured`），不是 `reference_equals_input:*`。详见 [`docs/contract.md`](docs/contract.md) §12.2.1 与 [`docs/dehaze.md`](docs/dehaze.md)。
- 图像模块只评估输出文件；不认证 RAW 内部处理、寄存器、标定或真机画质。目标参考匹配与保守自证规则见 [`docs/contract.md`](docs/contract.md) §12.2/§12.2.1，各模块输入约定见 §3 与 [`docs/README.md`](docs/README.md)。

## 15 个日志族（`trace`）

| 分组 | 族与 token |
|---|---|
| I07 RGBIR | `rgbir`（能力/硬件证据，`controlled_ab` 恒 `unverified`） |
| A01–A04 AE | `ae_stats`、`ae_control`、`ae_flicker`、`ae_policy` |
| A05–A06 AWB | `awb_stats`、`awb_control` |
| A07–A09 AF | `af_query`、`af_window`、`af_search` |
| S01–S05 状态 | `init_gain`、`bypass`、`iq_load`、`dummy`（仅占位）、`day_night` |

- 输入为固定 `trace_schema=1` 清单 + 22 核心列逐帧 CSV + `[values]` 声明的原始逐帧观测列 + 独立参考/场景事件；CSV 中必须提供真实逐帧原始观测列，不能把分析器输出指标当输入。
- 结论始终按 `log_format` / `controlled_ab` / `hardware_evidence` 三类分列，并与 `side_effect` 分开；事件按场景相对时间对齐，不以帧号相同或 `stable=yes` 作为对齐/执行证明。
- 合成来源原因码：`synthetic_selfcheck` 的最终 CLI 报告由 runner **无条件**强制 `hardware_evidence=unverified`，原因固定为 `synthetic_selfcheck_hardware_evidence_unverified`（`S04 dummy` 恒为 `capability_only_unverified`），即使日志存在 readback/applied 矛盾或 `effective=no`/`readback_ok=no` 也不会升级为 `contradicted`/`not_confirmed`；非 `synthetic_selfcheck` 声明（如 `device_record` 或自定义 provenance）的矛盾/未生效可由 runner 审计得出负向结论。各模块**直调**内部原因码（如 `synthetic_selfcheck_not_hardware_evidence`、`synthetic_selfcheck:cannot_confirm_hardware`）与最终 CLI 报告不同，判读以报告 `hardware_evidence_reason` 为准；`device_record` 等声明仅为日志文本，不验证来源。
- 原因码优先级：若 `log_format` 非 `valid`，runner 提前门控，`controlled_ab_reason` 与 `hardware_evidence_reason` 均为 `log_format_not_valid:<log_format_reason>`（优先于合成/DUMMY/模块审计原因）；`log_format=valid` 时合成来源才固定为上述 `synthetic_selfcheck_hardware_evidence_unverified`/`capability_only_unverified`。`I07` 三列结构化 flag 的首选观测列名与兼容别名以实际实现为准（见 [`docs/trace_rgbir.md`](docs/trace_rgbir.md) §1.2）。
- 保留限制：帧级只有一组 `reference_*` 字段，A09 多参考的额外状态只在清单级检查（B4）；硬件声明仅为日志证据，不验证来源。详见 [`docs/contract.md`](docs/contract.md) §13、[`docs/trace_example.md`](docs/trace_example.md) 与 [`docs/trace_io.md`](docs/trace_io.md)。

## 离线 HTML 视觉报告（`report`，v0.6.0）

```text
isp_eval report --input <现有报告目录> --out <新HTML文件>
isp_eval report --input=<现有报告目录> --out=<新HTML文件>
```

- **只复用现有输出**：读取 `run`/`trace` 报告目录中的 `summary.txt`、`metrics.csv` 与 `crops/<roi>_{off,on,ab,diff}.ppm` 引用；不读取 manifest、原始 ISP 输出、参考图或 trace CSV，不调用求值器，不重算分数/指标，不改变既有判定规则。旧 v0.5.0 报告目录可直接转换。
- **兼容方向**：用本版 `report` 打开已支持模块的旧报告目录，原 evaluator 版本作为报告数据保留；原版 v0.7.0 不识别新增 P0 模块标识，P0 报告目录需用识别该标识的 `report`。已写出的 HTML 可独立打开。
- **单文件离线**：生成一个 UTF-8 HTML 文件，内联 CSS、无 JavaScript、无外链、无网络请求（CSP 限制仅内联样式与 `data:` 图像）；局部图以无损 PNG data URI 内嵌，按同 ROI 展示 OFF/ON/并排 AB/绝对差异图与比例说明，支持暗色、小屏、打印与纯 CSS“查看原尺寸”。
- **缺图与错误诚实处理**：缺少/损坏/超限的局部图显示“该图不可用：原因”占位，不造图、不阻断其余报告；`crop_error` 与无效指标（`—`）原样展示；解析/格式/超限错误退出 `3` 且不写 HTML。
- **拒绝覆盖**：`--out` 必须是**新文件**且父目录已存在；若目标已存在（包括输入目录的 `summary.txt`、`metrics.csv`、`crops/*.ppm` 或任意已有文件）则拒绝覆盖并退出 `3`；失败时删除半成品，不修改输入。
- **保留判定与边界**：合成自检显示明显“合成自检 · 非真机/非硬件验收”徽章/横幅；trace 三轴结论、代价与缺失证据分列展示，`hardware_evidence` 仅为本地日志字段一致性分类，`synthetic_selfcheck` 恒 `unverified`；不把未验证/硬件未核实写成通过。
- **分享前自行审查**：HTML 会内嵌报告的局部图与文本字段（可能包含设备/场景/配置/参考来源等报告内容）；对外分享前请自行审查截图与文本是否适合公开。
- **离线无需原图**：生成后的 HTML 可移动到任意目录离线打开，不依赖原报告目录、原图或任何辅助文件。
- **退出码**：`0` HTML 已写出；`2` 用法错误；`3` 输入/解析/嵌图/输出写入错误或缺少依赖（不写 HTML）；`4` 内部错误/内存不足（不写 HTML）。错误信息写 stderr。
- 详细契约、接口与测试见 [`docs/html_report.md`](docs/html_report.md)、独立 QA 见 [`docs/qa_html.md`](docs/qa_html.md)。

## 支持的平台与实际依赖

- **本地验证环境**：Windows PowerShell 5.1+（`scripts/build.ps1`）+ CMake ≥ 3.16（含 CTest）+ C11 编译器（脚本默认查找 MinGW-w64 GCC）+ Ninja 或 MinGW Makefiles。请为当前源码运行完整 CTest；历史复验数字见 [`docs/next.md`](docs/next.md)。
- **运行依赖**：仅标准 C 运行时，零第三方运行时依赖；MinGW 构建静态链接（`-static`）。可选 Git 仅用于克隆及生成版本串 `+git.<commit>`，不参与运行。
- **脚本不会安装或下载工具**：`scripts/build.ps1` 只在本进程内设置 PATH/TMP，构建与测试产物全部写入项目内 `build/`（已 gitignore），不修改全局配置。脚本会在 PATH 与常见安装位置查找工具；若工具不在 PATH 或未被自动找到，可在运行脚本前设置环境变量 `ISP_EVAL_CMAKE`（指向 `cmake.exe`）和 `ISP_EVAL_CC`（指向 `gcc.exe`），或用下面的手动 CMake 命令并填入工具的实际完整路径。
- **Linux 两架构**：`x86_64` 与 `i686` 分别以公开 `v0.8.1` 标签构建且实际通过原生验收的包为准；本文不声称已有已验收的 Linux 成品。i686 单个输入文件的定位上限为 `2,147,483,647` 字节，另须符合模块/格式约定。见 [`docs/linux-package.md`](docs/linux-package.md)。
- **源码构建路径 vs Windows 便携包**：本仓库只提供源代码，不随附预编译的 Windows 便携包，也不依赖 GitHub Release 资产或厂商 SDK。本文所有可执行文件路径均为源码树经 `scripts\build.ps1` 构建后的 `.\build\dev\...` 路径（例如 `.\build\dev\src\cli\isp_eval.exe`）；若你自行把构建产物打包成便携目录，请以该目录中的实际文件布局为准，不要套用示例中的 `build\dev\...` 路径。项目维护者另行分发的 Windows x64 便携包只含编译产物、示例与说明，不含外部数据，也不改变本仓库的源码定位与运行依赖。

## 从源码目录干净构建与验证

先确认手头的源码是要验证的版本，再在项目根目录用本机已有工具执行（本仓库不下载或安装工具）：

```powershell
# 干净构建 + 完整 CTest（Windows；默认输出到 build\dev）
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -Clean
```

- 可用 `-BuildDir build/<name>` 指定项目内其他构建目录；脚本会拒绝把构建目录写到项目外。脚本会自动执行 `ctest --test-dir <构建目录> --output-on-failure`。
- 等价的**手动步骤**（不使用脚本或需要自定义工具时；以下 `cmake`、`ctest`、`gcc`、`ninja` 必须解析到你的实际工具，若不在 PATH 请改用完整路径）：

```powershell
cmake -S . -B build/dev -G Ninja -DCMAKE_C_COMPILER=gcc -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build/dev --parallel
ctest --test-dir build/dev --output-on-failure
```

  没有 Ninja 时可将生成器改为 `-G "MinGW Makefiles"`。若 `cmake`/`ctest`/`gcc`/`ninja` 不在 PATH 中，请改用实际可执行文件的完整路径；仓库初始状态不包含任何已生成样本，必须先运行生成器再执行 `run`/`trace`。
- 构建后核对版本与帮助（期望退出码 0；版本在 Git 工作区中形如 `isp-eval 0.8.1+git.<commit> (contract 1)`，从无 Git 信息的源码副本构建时省略 `+git.<commit>`）：

```powershell
.\build\dev\src\cli\isp_eval.exe --version
.\build\dev\src\cli\isp_eval.exe --help
```

- CLI 退出码：`0` 已写出报告（结论可为 improved / improved_with_cost / no_significant_change / worse / unverified 等）；`2` 用法错误；`3` 清单/文件/源/报告/缺失模块库错误（不写报告）；`4` 求值器硬错误（不写报告）。错误信息写到 stderr。
- 注意：`run` 与 `trace` 的 `--out` 只会创建**一层**输出目录，其父目录必须已存在；干净构建后 `build\` 已存在，因此下面示例直接输出到 `build\<新目录>`。重复使用同一输出目录会覆盖旧报告；核对复现结果时建议使用新目录。

## 三条最短可复现路径

以下命令均在克隆后的项目根目录、完成干净构建后执行，全部只读取仓库文件或刚生成的合成样本，不依赖未提交文件。

### 路径一：现有 trace 示例（直接可跑）

```powershell
.\build\dev\src\cli\isp_eval.exe trace --manifest docs\trace_example.ini --out build\trace_example_out
Get-Content build\trace_example_out\summary.txt
```

- 实测退出码 `0`，输出 `build\trace_example_out\summary.txt` 与 `metrics.csv`（无 `crops/`）。
- 该示例显式为 `provenance = synthetic_selfcheck`（只是格式/观测列示例，不是真实设备记录）：`log_format: valid`、`controlled_ab: improved`、`side_effect: clean`、`hardware_evidence: unverified`；3 项指标全部有效（`ae_settle_time_ms` 120→40 ms、`ae_luma_error` 11.8333→6.66667 code8、`ae_oscillation_count` 0→0）。
- 说明见 [`docs/trace_example.md`](docs/trace_example.md)。

### 路径二：生成并运行图像评估示例

```powershell
.\build\dev\tools\synth_render\isp_eval_synth_render.exe --out build\generated_render27
.\build\dev\src\cli\isp_eval.exe run --manifest build\generated_render27\synthetic_color_transform\manifest.ini --out build\image_example_out
Get-Content build\image_example_out\summary.txt
```

- 第一条命令生成 27 个 `synthetic_selfcheck` 图像自检用例（退出码 0）；必须先运行生成器，不能假设这些样本已存在。生成器会为每个用例在 `--out` 下创建 `<case_id>` 子目录；若同名用例目录已存在且不是本工具生成的数据（缺少生成器标记或目录非空），生成器会拒绝覆盖该用例并退出非 0。
- 第二条命令实测退出码 `0`：`summary.txt` 中 `verdict: improved`、`side_effect: clean`、`provenance: synthetic_selfcheck`；`metrics.csv` 与 `crops\color_bars_{off,on,ab,diff}.ppm`、`crops\range_guard_{off,on,ab,diff}.ppm` 均已生成。说明见 [`docs/synth_render.md`](docs/synth_render.md) 与 [`docs/color_transform.md`](docs/color_transform.md)。

### 路径三：从现有报告目录生成离线 HTML（`report`）

在完成路径一或路径二后，可直接把已有报告目录转换为单文件 HTML（无需原图、manifest 或重新运行求值器）：

```powershell
.\build\dev\src\cli\isp_eval.exe report --input build\trace_example_out --out build\trace_example_out.html
.\build\dev\src\cli\isp_eval.exe report --input build\image_example_out --out build\image_example_out.html
```

- 两条命令均退出 `0`（`--out` 必须是尚未存在的新文件；重复输出到同一路径会被拒绝，需换新文件名或先自行删除旧文件）；HTML 可复制到任意目录离线用浏览器打开。
- 报告中的缺失局部图会以“该图不可用：原因”诚实占位；合成样本显示合成自检徽章，不代表真机 ISP 效果。

五套生成器（全部为 `synthetic_selfcheck`，合计 **77 个图像 + 45 个日志 = 122 个合成自检场景**，可执行文件位于 `build\dev\tools\<目录>\`）：

| 生成器 | 场景数 | 输出目录示例 | 说明 |
|---|---:|---|---|
| `isp_eval_synth` | 19 图像 | `--out build\generated_legacy19` | [`docs/synth.md`](docs/synth.md) |
| `isp_eval_synth_detail` | 15 图像 | `--out build\generated_detail15` | [`docs/synth_detail.md`](docs/synth_detail.md) |
| `isp_eval_synth_optics` | 16 图像 | `--out build\generated_optics16` | [`docs/synth_optics.md`](docs/synth_optics.md) |
| `isp_eval_synth_render` | 27 图像 | `--out build\generated_render27` | [`docs/synth_render.md`](docs/synth_render.md) |
| `isp_eval_synth_trace` | 45 日志 | `--out build\generated_trace45` | [`docs/synth_trace.md`](docs/synth_trace.md) |

## 输出在哪里看

### 图像 `run`

- `<out>\summary.txt`：固定头字段（`case_id`、`module`、`scene`、`provenance`、`data_note`、`source_id`、`source_frames`、`exposure_group`、`arm_a_config`、`arm_b_config`、`switch_confirmed`、`evaluator_version`、`contract_version`、`verdict`、`verdict_reason`、`side_effect`、`side_effect_note`、`crop_frame_offset`）+ `metrics:` 指标行 + `crops:` 局部图/错误行。`unverified` 会保留明确原因；`data_note` 区分 `real_device` 与 `synthetic_selfcheck`。
- `<out>\metrics.csv`：固定列 `module,metric_id,label,role,direction,unit,a_value,b_value,delta,valid,invalid_reason`；有效指标给出 A/B 值、`delta=b-a`、`valid=true`；无效指标数值列留空、`valid=false` 并写明原因。
- `<out>\crops\<roi>_off.ppm`：A 臂（OFF）同帧 ROI；`<roi>_on.ppm`：B 臂（ON）；`<roi>_ab.ppm`：左 OFF 右 ON 并排图（宽 `2*width+4`，中间 4 像素灰条）；`<roi>_diff.ppm`：逐通道绝对差图；均为 RGB8 PPM P6。`--crop-frame <offset>` 默认 `0`，按相对计分帧的偏移选取同帧。
- `summary.txt` 出现 `crop_error` 表示对应局部图未生成，不能把它当作通过依据；`summary.txt` / `metrics.csv` 仍会写出。详见 [`docs/results.md`](docs/results.md)、[`docs/report.md`](docs/report.md) 与 [`docs/contract.md`](docs/contract.md) §6。

### 日志 `trace`

- `<out>\summary.txt`：`trace_schema`、`module`、`trace_id`、`source`、`device`、`scene`、`provenance`、`data_note`、`time_basis`、`sync_tolerance_ms`、帧/事件/参考计数、`log_format`、`controlled_ab`、`hardware_evidence` 各自带 reason、`side_effect` 带 note、`references:`、`missing_fields`、`frame_reference_missing` 与 `metrics:`；不把三类结论合并成单一 `verdict`。
- `<out>\metrics.csv`：沿用图像报告的 11 列，`module` 为 trace token；无效指标同样留空数值并写明 `invalid_reason`。
- `trace` 不生成 `crops/` 或任何 PPM。详见 [`docs/results.md`](docs/results.md)、[`docs/trace_io.md`](docs/trace_io.md) 与 [`docs/contract.md`](docs/contract.md) §13。

### 离线 HTML `report`

- `<out>.html`：单个 UTF-8 HTML 文件，内联样式与内嵌局部图 data URI；无 JavaScript、外链或网络请求；可独立移动离线阅读。
- 首屏显示用例、模块、结果与一句有数据的解释；合成来源与边界清晰标识；按报告真实字段展示主收益/代价、方向/单位/前后值/差量、完整指标表、局部图（同 ROI OFF/ON/AB/绝对差异图与比例说明）、缺失证据与原始字段；trace 三轴、代价和缺失证据分别展示且不生成图片。
- 不嵌入原始媒体或 manifest 路径；不重算/不改写指标与判定；`--out` 拒绝覆盖任何已存在文件；详细说明见 [`docs/html_report.md`](docs/html_report.md)。

## 如何换入真实输入

- **图像 `run`**：准备**同一源、同一场景、同一帧范围**经外部 ISP 得到的 OFF/ON 输出（NV12 8-bit 或 PPM P6 RGB8 单帧；不支持 RAW/Bayer、10/12-bit 或其他 YUV 布局），按 schema 1 编写 `manifest.ini`（段/键、ROI、格式、开关确认与 v0.4 九模块的独立 PPM 目标参考要求见 [`docs/contract.md`](docs/contract.md) §2–§12 与 [`docs/image-input.md`](docs/image-input.md)）。清单内相对媒体路径按清单所在目录解析。然后运行 `.\build\dev\src\cli\isp_eval.exe run --manifest <你的清单> --out build\<新报告目录>`。真实素材可声明 `provenance=real_device`，但这只是来源声明；结果仍是输出域文件级 A/B，不认证 RAW 内部/寄存器/标定或真机画质。
- **日志 `trace`**：准备 `trace_schema=1` 清单、固定 22 核心列逐帧 CSV、`[values] columns/units` 声明的每族真实逐帧原始观测列、独立参考与场景相对时间事件（格式见 [`docs/contract.md`](docs/contract.md) §13 与 [`docs/trace-input.md`](docs/trace-input.md)）。不要用分析器输出指标冒充原始观测列。运行 `.\build\dev\src\cli\isp_eval.exe trace --manifest <你的清单> --out build\<新报告目录>`。真实设备日志可声明 `provenance=device_record`，但 `hardware_evidence` 只是本地日志证据分类，不验证设备身份/数据来源/物理执行；`synthetic_selfcheck` 最终 CLI 报告强制 `hardware_evidence=unverified`、原因 `synthetic_selfcheck_hardware_evidence_unverified`（`S04 dummy` 为 `capability_only_unverified`；模块直调内部原因与 CLI 报告不同）；`S04 dummy` 仅占位，B4 帧级多参考限制见契约 §13.8。
- 仓库不包含真实数据集、真实设备日志或 SDK；所有内置/生成样本均为合成自检。真实输入与结果判读的边界见 [`docs/next.md`](docs/next.md)，完整输入/结果专题见 [`docs/image-input.md`](docs/image-input.md)、[`docs/trace-input.md`](docs/trace-input.md)、[`docs/results.md`](docs/results.md)。

## 文档导航与目录结构

- 按**任务/模块**组织的完整文档导航：[`docs/README.md`](docs/README.md)（含 25 个既有图像模块、两种增强模式、15 个日志族、离线 HTML 报告及生成器）。
- 必读入口：[`docs/next.md`](docs/next.md)（覆盖清单与能力边界）、[`docs/contract.md`](docs/contract.md)（完整契约）、[`docs/html_report.md`](docs/html_report.md)（离线 HTML 报告）、[`docs/qa_html.md`](docs/qa_html.md)（独立 HTML QA）、[`docs/validation/false-color.md`](docs/validation/false-color.md)（v0.7 伪彩有限修复复验记录）、[`docs/validation/noise.md`](docs/validation/noise.md)（降噪验证记录与未改动说明）、[`docs/trace_example.md`](docs/trace_example.md)（trace 短示例）、[`docs/datasets/README.md`](docs/datasets/README.md)（外部数据集元数据索引）、[`samples/README.md`](samples/README.md)（合成样本说明）。
- **外部数据集元数据**：[`docs/datasets/`](docs/datasets/README.md) 与 [`datasets/catalog/`](datasets/catalog/samples.csv) 只包含公开来源、许可与校验元数据/CSV，**不包含也不下载任何第三方媒体**；所有原始媒体与派生样本均不入库。元数据中的 ISO 配对、立体左右目或曝光组**不是同源 ISP OFF/ON 开关对**，不能直接作为 `isp_eval run` 的 A/B 臂；数据许可边界以各分域文档为准，不构成法律意见。这些文档不改变工具运行依赖或判据。

```text
include/isp_eval/       公共头（类型/错误/帧/ROI/清单/源/指标/分析/报告/trace）
src/core/               公共校验、结果判定、ROI/帧转换、目标参考独立性校验、trace 模块表
src/io/                 图像清单解析与 NV12/PPM 文件源
src/report/             图像报告（summary.txt / metrics.csv / crops）
src/html_report/        v0.6 离线 HTML 报告呈现层（模型/转义/单文件页面/输出保护）
src/html_parse/         v0.6 现有报告目录解析流（只读 summary.txt + metrics.csv）
src/html_image/         v0.6 局部 PPM 转无损 PNG data URI 嵌图流
src/cli/                CLI（run / trace / --version / --help）与图像模块表
src/<token>/            25 个既有图像模块及两种增强模式的实现
src/trace_<token>/      15 个日志族评估实现
src/trace_io/           trace 清单/CSV 解析、分派、证据审核与报告输出
tools/synth*/           五套既有生成器（19+15+16+27+45 例）与 P0 生成器（9 例输入，6 例可测）
tests/                  契约/CLI/IO/报告/HTML 报告解析/嵌图/独立 QA/25 图像模块/15 日志族/生成器测试
docs/                   契约、模块/日志族说明、示例、QA 记录与 docs/README.md 导航
docs/datasets/          外部数据集调研、许可与校验元数据（不随附媒体）
datasets/catalog/       数据集元数据 CSV（samples/noise/color/hdr/motion）
scripts/build.ps1       构建 + CTest 脚本（Windows PowerShell）
samples/README.md       合成样本说明（生成物不入库）
```

> 合成自检、契约/自动化测试与本地 CLI 复验不能替代真实同源数据、真实 ISP 输出、真机画质或设备闭环验收；本仓库不提供通用阈值或硬件效果承诺。
