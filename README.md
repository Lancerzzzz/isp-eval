# isp-eval 0.4.0

轻量、文件版的 ISP 模块 A/B 效果对比评估工具（纯 C11 + CMake/CTest，零第三方运行时依赖）。

它比较**同一份源输入经外部 ISP/处理链跑出的 OFF/ON 两组输出**（NV12 或 PPM 视图），输出每项指标的 A/B 值、单位、方向、有效性及原因、副作用状态、结论、同帧 OFF/ON 局部并排图/差异图、`metrics.csv` 与可读摘要。它**不实现 ISP、不读取 RAW、不驱动或控制 ISP 设备**。

当前版本：`0.4.0`（`ISP_EVAL_VERSION_STRING = "0.4.0"`），契约版本 `ISP_EVAL_CONTRACT_VERSION = 1`，清单 schema `1`，未新增清单字段或参考 kind。完整契约见 [`docs/contract.md`](docs/contract.md)，40 族覆盖清单与后续批次见 [`docs/next.md`](docs/next.md)，v0.4 QA 记录见 [`docs/qa_render.md`](docs/qa_render.md)。

> **验证状态声明**：本版本文档记录干净构建、CTest、自动化 QA 与实际 CLI 验证结果；所有样本和报告均为 `synthetic_selfcheck` 合成自检，不代表真实 ISP、RAW 内部处理、寄存器/标定或真机画质改善。

## 0.4.0 变更摘要

- 版本号由 `0.3.0` 更新为 `0.4.0`；已验证实现、既有阈值、QA 断言、样本与旧版行为保持不变，v0.4 九模块实现、27 例生成器、独立 QA 与共享目标参考独立性校验均已合入。
- 当前共有 **25 个文件级评估模块**：v0.1 基线 6 个 + v0.2 5 个 + v0.3 5 个 + v0.4 9 个，统一使用 `isp_eval_eval_<id>(const isp_eval_eval_input *, isp_eval_module_result *, isp_eval_error *)` 签名、schema 1 与既有报告格式。
- 四套独立合成样本生成器合计 **77 个合成自检用例**：`isp_eval_synth` 19 例（v0.1.0，历史兼容）、`isp_eval_synth_detail` 15 例（v0.2.0，历史兼容）、`isp_eval_synth_optics` 16 例（v0.3.0）、`isp_eval_synth_render` 27 例（v0.4.0，九模块各 3 例）。
- 自动化和独立 QA 覆盖 **161 个负例运行**：原 QA 13 + QA detail 25 + QA optics 29 + QA render 94；另含 `qa_render` 27 个正常例、旧 50 例，合计 77 个实际 CLI 合成样本复核。
- 当前全量复验：干净构建零告警，CTest **168/168 通过、0 skipped**；实际 CLI 77 个合成样本（期望判定/模块/有效指标/CSV/局部图）与 161 个负例全部通过；所有结果仍为合成自检，不代表真实 ISP 或真机画质改善。

## 25 个文件评估模块

### v0.1.0 基线（6）

| 族 | 模块 token | 功能 | 输入/参考要点 |
|---|---|---|---|
| I05 | `alsc` | ALSC 均匀性/偏色 | NV12/PPM 单帧，`center` + 四角 primary、guard |
| I06 | `demosaic` | Demosaic | PPM 单帧，primary/guard + `ref.full_color` |
| I08 | `ccm` | CCM 色彩校正 | NV12/PPM 单帧，`chart` + `ref.color_chart` 网格 |
| I18 | `3dnr` | 3DNR 时域降噪 | NV12 序列，primary 静止区 + guard 运动区 |
| I23 | `wdr` | WDR | NV12 单帧，`dark`/`bright` primary + guard |
| I24 | `hdr` | HDR | NV12 单帧，`bright`/`dark` primary + guard；可选长短曝参考 |

### v0.2.0 细节模块（5）

| 族 | 模块 token | 功能 | 输入/参考要点 |
|---|---|---|---|
| I02 | `dpc` | 静态/动态坏点、坏点簇 | NV12 单帧，primary 坏点区 + guard 亮点/细线保留区 |
| I19 | `despike` | DeSpike | NV12 单帧，primary 脉冲区 + guard 小亮点保留区 |
| I20 | `luma_nr` | 亮度降噪 | NV12 单帧，primary 暗处平坦/文字区 + guard 细节区 |
| I21 | `chroma_nr` | 色度降噪 | NV12 单帧，primary 色度平坦区 + guard 彩色边缘区 |
| I22 | `sharpness` | 锐化 | NV12 单帧，primary 文字/斜边区 + guard 白边/噪声/平坦区 |

### v0.3.0 光学/前级输出域模块（5）

| 族 | 模块 token | 功能 | 输入/参考要点 |
|---|---|---|---|
| I01 | `obc` | 黑电平 OBC/P1 | NV12 单帧，primary 暗部黑位 + guard；仅输出域 |
| I03 | `crosstalk` | 串扰 | NV12 单帧，primary 高频格纹 + guard 真纹理；仅输出域 |
| I04 | `lsc` | LSC 均匀性 | NV12 单帧，primary 均匀性 + guard；仅输出域 |
| I10 | `false_color` | 去伪彩 | NV12 单帧，primary 假彩/彩边 + guard 真彩细纹；仅输出域 |
| I11 | `pfc` | 去紫边 PFC | NV12 单帧，primary 紫边 + guard 真色/边缘；仅输出域 |

### v0.4.0 颜色/影调/转换/去雾/温度补偿模块（9）

v0.4 九模块均为**目标参考驱动的输出域离线评估**：必需的外部目标参考复用既有 `ref.full_color` / `ref.color_chart` / `ref.dark` / `ref.bright`（PPM 单帧）字段，不新增清单键；缺失、无效、退化、维度/网格不符或自证参考一律 `UNVERIFIED`。

| 族 | 模块 token | 功能 | 输入模式 | 必需 primary / guard ROI | 必需目标参考 |
|---|---|---|---|---|---|
| I09 | `color_to_gray` | 彩转灰 | NV12 单帧 | `color_bars` / `gray_steps` | `ref.full_color` 目标中性灰输出 |
| I12 | `hsv` | HSV 色相/饱和度/明度 | NV12 单帧 | `color_chart` / `neutral_guard` | `ref.color_chart` 目标色卡 + 网格 |
| I13 | `saturation` | 饱和度 | NV12 单帧 | `color_patches` / `neutral_guard` | `ref.color_chart` 目标色卡 + 网格 |
| I14 | `contrast_brightness` | 对比度、亮度、明度 | NV12 单帧 | `tone_steps` / `detail_guard` | `ref.full_color` 目标映射参考 |
| I15 | `gamma` | RGB/YUV Gamma | NV12 单帧 | `gray_ramp` / `color_guard` | `ref.full_color` 目标 Gamma 参考 |
| I16 | `adaptive_gamma` | 自适应 Gamma | NV12 时序 `frame_count>=2` | `scene_target` / `flicker_guard` | 同时必需 `ref.dark` + `ref.bright` |
| I17 | `color_transform` | R2Y / COLORTRANS | NV12 单帧 | `color_bars` / `range_guard` | `ref.full_color` 目标 RGB8 输出 |
| I25 | `dehaze` | 去雾 | NV12 单帧 | `haze_region` / `detail_guard` | `ref.full_color` 无雾目标参考 |
| I26 | `temperature_compensation` | 温度补偿 | NV12 时序 `frame_count>=2` 冷→热 | `scene_target` / `color_guard` | `ref.full_color` 稳定目标参考 |

## 目标参考匹配的局限与边界（必读）

- **目标参考是外部文件，不是自动真值**：v0.4 模块要求外部 PPM 目标参考，并按其与 A/B 输出的误差/距离判定；目标参考本身的质量、来源、同源对齐和非退化性必须在实验设计时由用户保证。本工具不能凭像素反推参考是否真实、是否由其它方式生成，也不能把目标误差下降表述为真实 ISP 画质或绝对色准认证。
- **自证参考保守排除**：`src/core/target_ref.c` 的共享校验只比较调用方已读入的 arm A 计分帧与目标参考帧（不额外消耗 source、不扰动预热/读取失败测试），按帧声明 `range/matrix` 与 stride 转 RGB8 后：全帧目标参考与任一计分帧**逐像素完全相同**才判自证；色卡目标参考在同尺寸整幅逐像素相同，或全部契约网格单元 RGB 均值相同，才判自证。自证返回 `UNVERIFIED` 且指标全无效、副作用 `unmeasured`，原因形如 `reference_equals_input:<kind>[:full_image|:grid]:frame=<绝对帧号>`；原有格式/维度/网格/退化目标/读取错误原因保持优先。
- **不误杀范围**：高度相似但非逐像素相同的参考、仅局部区域/单元相同、合法独立尺寸色卡（只按网格比较）、B 正确命中目标、旧模块均不被该规则拒绝。该规则是保守排除完整像素相同，**不能据此断定参考来源或意图**；也无法拦截经缩放、加噪、重采样等处理后非逐像素相同的自证构造。
- **不以样本名/文件名/统计均值判断**：检查只使用实际帧像素/契约网格值，不使用 `case_id`、文件名、路径或全图均值。
- **输入/时序边界**：单帧模块按契约使用单帧输入；`adaptive_gamma` 与 `temperature_compensation` 只在已读入的计分帧（`start_frame .. start_frame + frame_count - 1`，绝对帧号）上检查，预热帧不参与身份拒绝；温度码不作为摄氏度，不声称设备温度闭环。
- **输出域边界**：25 个模块只评估输出域文件级 OFF/ON 现象，不能认证 RAW 内部处理、寄存器、标定、增益或 AEC/AWB/AF 闭环；全部合成样本与测试不代表真实数据或真机画质。

## 剩余 15 族（涉及设备/日志，供下一批）

40 族中剩余 **15 族** 均不属于纯离线文件输出域比较：需要设备日志/统计读出、实机闭环控制、专用硬件或标定加载，不能由文件版评估器伪造；下一批需先建立设备桥/日志协议/真机素材采集，再按以下 ID 与名称逐项实现：

| ID | 名称 | 所需设备/日志能力 |
|---|---|---|
| I07 | RGBIR | 专用 RGBIR 传感器/红外照明硬件，不能以普通 Bayer 代替 |
| A01 | AE 统计 | 设备 AE 统计快照/日志读出，检查遮挡/移开响应；统计本身不等同画质收益 |
| A02 | AE 控制 | 实机开关灯/AE 闭环，主体恢复目标亮度且不反复抽动 |
| A03 | 抗频闪 | 同频闪灯下实机 AE/曝光与帧间亮度波动日志与画面验证 |
| A04 | AE 策略/HDR/稳定器 | 实机逆光/动态场景策略闭环，主体稳定与亮部细节 |
| A05 | AWB 统计 | 设备 AWB 统计/增益日志，冷暖切换响应；不能只看稳定标志 |
| A06 | AWB 控制 | 实机灰卡换光 AWB 闭环，中性偏色与恢复速度 |
| A07 | AF 查询 | 设备 AF 查询/马达位置与稳定状态日志 |
| A08 | AF 窗口/滤波统计 | 设备 AF 统计/窗口读出，近远双靶响应 |
| A09 | AF 搜索/跟踪 | 实机近远靶 AF 搜索/跟踪闭环，少拉风箱 |
| S01 | 初始化/版本/增益索引 | 设备初始化、版本/增益索引日志读出（只作设备状态，不计画质收益） |
| S02 | 旁路 | 设备旁路开关/读回与原画面恢复（旁路成功不是画质提升） |
| S03 | IQ/标定加载 | 设备 IQ/标定加载状态与敏感靶实测（加载成功≠画质提升） |
| S04 | DUMMY | 设备接口/占位行为记录，无明确画质行为时不纳入收益 |
| S05 | 日夜检测 | 实机明暗渐变/日夜切换闭环，不来回跳 |

## 快速开始（源码构建）

要求 CMake ≥ 3.16、CTest、C11 编译器（如 MinGW-w64 GCC）与 Ninja/MinGW Makefiles；脚本只在本进程设置 PATH/TMP，产物全部写入项目 `build/`：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -Clean
.\build\dev\src\cli\isp_eval.exe --version
.\build\dev\src\cli\isp_eval.exe --help
# 版本应为 isp-eval 0.4.0+git.<commit> (contract 1)
```

### 四套生成器与 77 个合成示例

```powershell
# 1) v0.4.0 九模块 27 例目标参考样本（96x64 NV12 + 目标 PPM）
.\build\dev\tools\synth_render\isp_eval_synth_render.exe --out build\generated_render27

# 2) v0.3.0 五模块 16 例光学样本
.\build\dev\tools\synth_optics\isp_eval_synth_optics.exe --out build\generated_optics

# 3) v0.2.0 五模块 15 例细节样本（历史兼容）
.\build\dev\tools\synth_detail\isp_eval_synth_detail.exe --out build\generated_detail

# 4) v0.1.0 原 6 模块 19 例历史样本（冻结）
.\build\dev\tools\synth\isp_eval_synth.exe --out build\generated_legacy19
```

### 运行 CLI 查看报告

```powershell
# 示例：运行 v0.4 color_transform 正例（B 臂正确命中目标参考；应 improved/clean）
.\build\dev\src\cli\isp_eval.exe run --manifest build\generated_render27\synthetic_color_transform\manifest.ini --out build\reports\synthetic_color_transform
Get-Content build\reports\synthetic_color_transform\summary.txt
Get-Content build\reports\synthetic_color_transform\metrics.csv
# 局部图：build\reports\synthetic_color_transform\crops\<roi>_{off,on,ab,diff}.ppm
```

CLI 用法：

```
isp_eval run --manifest <path> --out <dir> [--crop-frame <offset>]
isp_eval --version
isp_eval --help
```

- `run`：加载 schema 1 清单 → 检查模块库可用性 → 打开 A/B 臂与 `present && valid` 参考源 → 按模块表调度求值器 → 写 `summary.txt`、`metrics.csv`、`crops/`（`evaluator_version` 形如 `isp-eval 0.4.0+git.<commit>`；`--crop-frame` 默认 0）→ 关闭全部源。
- 退出码：`0` 报告已写出（结论可以是 improved / improved_with_cost / no_significant_change / worse / unverified）；`2` 用法错误；`3` 清单/文件/源打开/报告写入错误；`4` 求值器硬错误。错误信息写 stderr。
- 可选模块库缺失时，CLI 明确报 `is not available in this build` 并退出 `3`、不写报告；绝不伪造成功或空实现。
- 选项 `--manifest <path>`/`--manifest=<path>` 等写法均支持；重复/缺值/空值/未知选项/非法 `--crop-frame` 返回用法错误 `2`。

### 实际 CLI 77 例与 161 负例复核说明

- 77 个样本 = 19（v0.1.0 历史）+ 15（v0.2.0）+ 16（v0.3.0 optics）+ 27（v0.4.0 render，九模块各正例/副作用反例/不变反例）。
- 161 个负例 = 13（原 QA 负例）+ 25（qa_detail）+ 29（qa_optics）+ 94（qa_render）；负例覆盖缺失/无效/截断参考、退化/自证参考、ROI 缺失、开关未确认、A/B 不匹配/帧越界等；期望行为按契约应为 `unverified` 或退出码错误且不写报告，不得误判改善/无变化。
- 全套 CTest 还包含生成器自检、模块单元测试、公共接口/CLI/契约/io/report 测试与上述 QA 套件；当前全量复验通过，结果仅用于工具链路与判定规则验证。

## 源码构建与测试

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -Clean
# 或手动步骤（示例）：cmake -S . -B build/dev -G Ninja ... 后 cmake --build build/dev 与 ctest --test-dir build/dev --output-on-failure
```

- 构建脚本自动查找 CMake/Ninja/GCC，可用 `ISP_EVAL_CMAKE`、`ISP_EVAL_CC`、`-BuildDir build/dev` 调整；不下载依赖、不安装、不修改全局配置。
- 顶层按固定表发现 `src/<id>`、`tests/<id>`、`tools/synth*`、`tests/qa*` 等可选目录（目录含 `CMakeLists.txt` 才纳入）；缺失可选模块库时其他模块照常构建，CLI 对缺失模块明确报不可用。
- 报告中的 `provenance` 应为 `synthetic_selfcheck` 或清单声明值，`data_note` 保留“仅合成自检、不代表真实 ISP/真机画质”的冻结声明；所有 `synthetic_*` 示例均不得表述为实机改善。

## 目录结构（摘要）

```
include/isp_eval/      公共头（types/analysis/frame/source/metric/report/manifest/...）
src/core/              公共校验、结果判定、ROI/帧转换、配对读取与目标参考独立性校验
src/io/                清单解析与 NV12/PPM 文件源
src/report/            报告（summary.txt / metrics.csv / crops）
src/cli/               CLI 与模块表
src/<id>/              25 个评估模块实现（3dnr/hdr/wdr/alsc/ccm/demosaic/dpc/despike/
                       luma_nr/chroma_nr/sharpness/obc/lsc/crosstalk/false_color/pfc/
                       color_to_gray/hsv/saturation/contrast_brightness/gamma/
                       adaptive_gamma/color_transform/dehaze/temperature_compensation）
tools/synth/           v0.1.0 原 19 例历史样本生成器（冻结）
tools/synth_detail/    v0.2.0 独立 15 例样本生成器
tools/synth_optics/    v0.3.0 独立 16 例光学样本生成器
tools/synth_render/    v0.4.0 独立 27 例目标参考样本生成器
tests/                 契约、CLI、io、25 模块、report、synth*/qa* 测试
docs/contract.md       冻结契约与 v0.4 接口/目标参考规则
docs/next.md           40 族覆盖清单、当前进度、参考匹配限制与剩余 15 族
docs/qa_render.md      v0.4 QA 套件记录（含历史差异关闭与验收结果）
docs/<id>.md           各模块指标/阈值/边界说明（含 25 模块）
scripts/build.ps1      构建+CTest 脚本
```

> 所有合成自检、契约、自动化测试与验收结果仅用于工具链路与判定规则验证，不能替代真实同源数据、真实 ISP 输出、真机画质或设备闭环验收。
