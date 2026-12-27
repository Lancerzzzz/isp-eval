# 图像输入指南：从内置样本到真实同源 OFF/ON（v0.8.1）

本文面向第一次使用 `isp_eval run` 的用户，说明如何从仓库自带合成样本起步，换成自己的同源 OFF/ON 输出文件，并避开清单、格式、帧序、ROI 与目标参考上的常见障碍。正式字段与边界以 [`contract.md`](contract.md) 和 [`io.md`](io.md) / [`report.md`](report.md) 为准；输出结果如何解读见 [`results.md`](results.md)。

> **边界先行**：`isp_eval run` 只比较**外部 ISP/处理链已经导出的**同源 OFF（A 臂）/ON（B 臂）输出文件（NV12 或 PPM），覆盖 25 个图像模块的输出域文件级现象与目标参考符合度。**当前不把 RAW 直接跑进厂商 ISP**：本工具不读取 RAW/Bayer、不实现 ISP、不调用厂商 ISP SDK/相机设备、也不把 RAW 转成 NV12/PPM。若你手里只有 RAW，需要先在外部采集/ISP 链路导出 OFF/ON 输出文件，再按本文接入。仓库内置样本、生成器输出与报告全部是 `synthetic_selfcheck` 自检，不代表真实 ISP、RAW 内部处理、寄存器/标定、真机画质或设备闭环收益；`provenance = real_device` 只是清单声明，报告会据此打印对应 `data_note`，但工具不验证数据来源。

当前产品版本 `0.8.1`，图像清单 `schema = 1`，契约版本 `1`。`run` 生成报告目录后可用 `isp_eval report --input <报告目录> --out <新HTML文件>` 生成单文件离线 HTML（不读取原图/manifest、不重算指标；见 [`results.md`](results.md) §6 与 [`html_report.md`](html_report.md)）。仓库构建、测试与总览见 [`../README.md`](../README.md)。

> **路径说明**：本文命令均按源码树布局给出，`.\build\dev\...` 是执行 `scripts\build.ps1` 后的构建产物路径；仓库不随附预编译 Windows 便携包或厂商 SDK，也不假设存在 GitHub Release 资产。若你自行打包成便携目录，请按包内实际可执行文件与 `docs\` 的相对布局替换路径。

> **增强范围**：第 4 节仍列 25 个既有模块。先跑 [P0 自检例](p0-examples.md)，再按顺序检查来源、NV12 布局、原生 UV 相位/对齐和区域真实内容。`false_color_chart` 用已知标板，`luma_nr_multiframe` 用静态多帧；[公共格式](p0-evaluators.md)合法不等于达到模块支撑。两路不替代旧单帧模式，不用独立 PPM 参考。多帧色度输入可生成但求值库未链接（退出 `3`，不写报告）；旧 `chroma_nr` 仍可用。

## 1. 先跑通内置正例（临时干净目录实测）

以下命令都在项目根目录执行；临时目录放在已被 `.gitignore` 忽略的 `tmp/` 下。报告写入器只创建最后一级 `--out` 目录，**其父目录必须已存在**。

```powershell
# 1) 干净构建并跑完测试（若已构建可跳过）
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -Clean

# 2) 准备干净工作目录
if (Test-Path tmp\doc_image_demo) { Remove-Item -Recurse -Force tmp\doc_image_demo }
New-Item -ItemType Directory -Force -Path tmp\doc_image_demo | Out-Null

# 3) 从零生成 27 个目标参考图像案例（v0.4 九模块 × 正例/有代价/无变化）
.\build\dev\tools\synth_render\isp_eval_synth_render.exe --out tmp\doc_image_demo\samples

# 4) 生成旧 19 例（下面用其中的饱和守卫证据不足例）
.\build\dev\tools\synth\isp_eval_synth.exe --out tmp\doc_image_demo\samples_legacy

# 5) 报告父目录要先建好
New-Item -ItemType Directory -Force -Path tmp\doc_image_demo\reports | Out-Null

# 6) 正例：B 臂相对目标参考改善，guard 干净；实测 exit=0
.\build\dev\src\cli\isp_eval.exe run --manifest tmp\doc_image_demo\samples\synthetic_color_transform\manifest.ini --out tmp\doc_image_demo\reports\positive
Write-Output "exit=$LASTEXITCODE"
Get-Content tmp\doc_image_demo\reports\positive\summary.txt
Get-Content tmp\doc_image_demo\reports\positive\metrics.csv
Get-ChildItem tmp\doc_image_demo\reports\positive\crops | Select-Object Name,Length

# 7) 有代价例：目标改善但 guard 退化；实测 exit=0
.\build\dev\src\cli\isp_eval.exe run --manifest tmp\doc_image_demo\samples\synthetic_color_transform_sidefx\manifest.ini --out tmp\doc_image_demo\reports\sidefx

# 8) 证据不足例：B 臂四角饱和触发守卫；实测 exit=0 且不写通过结论
.\build\dev\src\cli\isp_eval.exe run --manifest tmp\doc_image_demo\samples_legacy\synthetic_alsc_overcorr_saturated\manifest.ini --out tmp\doc_image_demo\reports\unverified
```

正例 `synthetic_color_transform` 的实测摘要摘录（略去部分固定行与 `evaluator_version` 的构建提交后缀；其余字段原样）：

```text
case_id: synthetic_color_transform
module: color_transform
provenance: synthetic_selfcheck
data_note: synthetic self-check only; does not validate a real ISP or real-device image quality
verdict: improved
verdict_reason: target_improved
side_effect: clean
side_effect_note: range_guard_measured: gray_error=0.000; luma_error=0.000; dark_error=0.000; bright_error=0.000; black_clip=0.00%; white_clip=0.00%; neutral_cast=0.000; uv_margin=49.667; all within thresholds
crop_frame_offset: 0
metric: target_rgb_error | Primary color_bars RGB MAE vs RGB8 target | role=target | direction=lower_is_better | unit=code8 | a=51.2083 | b=0 | delta=-51.2083 | valid=true | reason=-
```

`metrics.csv` 前两行实测为：

```csv
module,metric_id,label,role,direction,unit,a_value,b_value,delta,valid,invalid_reason
color_transform,target_rgb_error,Primary color_bars RGB MAE vs RGB8 target,target,lower_is_better,code8,51.2083,0,-51.2083,true,
```

三个例子的结论分别为 `improved`/`clean`、`improved_with_cost`/`cost`、`unverified`/`unmeasured`；结果解读见 [`results.md`](results.md)。注意第 8 步虽然结论是 `unverified`，**退出码仍是 0 且写出完整报告**；只有清单/文件/报告等硬失败才退出 3 且不写报告。

## 2. 图像评估需要哪些输入

### 2.1 同源 OFF/ON 是什么

- A 臂（OFF/基线）与 B 臂（ON/候选）必须来自**同一源 RAW/场景、同一帧范围、同一构图与几何位置**，只允许外部 ISP/处理链在对应模块上的开关或参数不同；不要为了“效果更明显”改场景、改亮度、改构图或裁切 B。
- 两臂的 `format`、`width`、`height`、`frames`、`range`、`matrix` 必须完全一致，否则不可比（会得到 `unverified` 与 `ab_mismatch:...`）。`stride_y`/`stride_uv` 可以各自不同：模块按各自帧的 stride 读取，行填充/ROI 外像素不参与统计。
- 只有实际确认了模块开关/配置差异时，才写 `switch_confirmed = yes`；不确定或未切到候选配置就写 `no`，结果会明确为 `unverified`（`switch_not_confirmed`），不要伪造确认。

### 2.2 两种图像格式与文件大小

| 项目 | NV12 8-bit | PPM P6 RGB8 |
|---|---|---|
| 清单 `format` | `nv12` | `ppm` |
| 尺寸与帧数 | `width`、`height` 均为偶数且 `>=2`；`frames >= 1` | `width>=1`、`height>=1`；`frames` 必须为 `1` |
| 文件内容 | 无文件头，按帧紧接 8-bit Y 平面 + UV 平面 | 二进制 `P6`，`maxval` 必须恰为 `255`，之后是 `width*height*3` 字节 RGB；支持标准空白/`#` 注释；必须是单帧 |
| 必须显式给出 | `stride_y >= width`；`stride_uv >= width` 且为偶数；`range = limited` 或 `full`；`matrix = bt601` 或 `bt709`；**没有任何默认值** | 清单中**禁止出现** `stride_y`、`stride_uv`、`range`、`matrix`（出现即清单错误） |
| 每帧字节数 | `stride_y*height + stride_uv*(height/2)` | 文件头长度 + `width*height*3` |
| 总文件大小 | 必须**精确等于** `frames * frame_bytes`（少/多一字节都拒绝） | 必须**精确等于**文件头 + 光栅字节（多/少一字节、多一个空白分隔都拒绝） |
| 色彩假设 | `range` 与 `matrix` 按帧声明用于冻结 RGB8 显示换算；行填充忽略；色度最近邻取样 `(x/2, y/2)` | RGB8 原样按 sRGB 编码处理；`stride_y=width*3` 等由载入器补全 |

- **原始 YUV 导出常带文件头/帧头或额外对齐**：请先确认导出文件是纯 NV12 像素数据、无头、`width/height` 偶数、行跨度与帧间对齐和清单一致；不要直接把带容器的 `.yuv` 当 NV12。
- PPM 必须是二进制 `P6`、8-bit、`maxval=255`；`P3` 文本、`P5` 灰度、16-bit PPM、多帧或带多余尾字节都会被文件源拒绝。
- 文件路径相对**清单文件所在目录**解析；清单移到别处而媒体不跟着移动，会打开失败。路径可用 `/` 或 `\`，解析后为绝对路径。

### 2.3 清单字段与来源、配置、曝光组

清单是 UTF-8 INI 风格文本，schema 固定为 `1`；段名、键名、枚举值大小写敏感且必须小写。`[manifest]`、`[case]`、`[arm_a]`、`[arm_b]` 必需，至少一个 `[roi.*]`。`#` 只能作为整行注释，**不要在同一行的值后面写注释**（值内 `#` 按字面保留，`width = 96 # demo` 会报非法整数）。单行不超过 2048 字节，整数只接受纯十进制 `0..4294967295`。

| 字段 | 填什么 / 真实数据注意事项 |
|---|---|
| `[manifest] schema` | 固定 `1` |
| `[manifest] provenance` | `synthetic_selfcheck` 或 `real_device`。仓库自带样本/自检必须保持 `synthetic_selfcheck`；只有确实来自外部 ISP 输出的同源文件才写 `real_device`。报告据此刻 `data_note`，但**不验证来源** |
| `[manifest] case_id` | 非空、≤63 字节、字符集 `[A-Za-z0-9_-]`；会显示在摘要并成为报告标识 |
| `[case] module` | 25 个既有图像 token 见 §4；两种增强见 [P0 约定](p0-evaluators.md)，须有对应模块库 |
| `[case] scene` | 非空 ≤63 字节场景描述（可读文本） |
| `[case] source_id` | 输入来源标识（数据集/设备/采集批次与版本）；不要写含糊的“real”冒充来源证明 |
| `[case] source_frames` | 源帧范围/索引引用（如 `frames 0-119; compared 12-43`），只作追溯 |
| `[case] exposure_group` | 曝光组描述，必填且非空（如 `single`、`short+long+normal`）。真实多曝光场景要如实写清组关系；HDR/WDR 比较的是同一曝光组下的输出文件，不是 RAW 融合 |
| `[case] arm_a_config` / `arm_b_config` | A/B 两臂可追溯的配置差异（模块开关、强度/参数/通道等），非空 ≤255 字节 |
| `[case] switch_confirmed` | `yes` 或 `no`；`no` 强制 `unverified`（`switch_not_confirmed`） |
| `[case] static_scene_confirmed` | 仅用于 P0 多帧降噪；确认静态条件与同源帧序后才填 `yes`。省略或 `no` 都是未肯定确认，亮度不评分；不是运动证据 |
| `[case] start_frame` / `frame_count` / `warmup_frames` | 绝对 0-based 首个计分帧 / 计分帧数（≥1）/ 计分前预热帧数（`<= start_frame`）；见 §2.4 |
| `[case] description` | 可选，≤255 字节补充说明 |

### 2.4 帧序、预热、序列边界与 `--crop-frame`

- pair reader 实际读取的绝对帧闭开区间是 `[start_frame - warmup_frames, start_frame + frame_count)`：
  - 前 `warmup_frames` 对只作预热/状态衔接，不参与计分；
  - 随后 `frame_count` 对是计分帧；
  - 必须满足 `start_frame + frame_count <= source.frames`（以两臂共享的源总帧数为准），否则 `sequence_out_of_range:...`；
  - `start_frame` 是绝对 0-based 帧号，不是“跳过预热后的相对编号”。
- 单帧模块一般要求 `frame_count = 1`；具体是否允许 `warmup_frames > 0` 见 §4 表（标“可预热”的模块会跳过预热对后评估唯一计分帧；标“热=0”的模块要求 `warmup_frames = 0`）。
- 序列模块必须保持真实帧序，不能为凑结果重排 A/B 帧：
  - `3dnr`：NV12 时序，`frame_count >= 2`，预热可跳过；计分帧按时间顺序用于时域去噪/拖尾判断。
  - `adaptive_gamma`：NV12 时序，`frame_count >= 2`；计分帧按顺序前 `floor(N/2)` 帧为暗场（匹配 `ref.dark`）、其余为亮场（匹配 `ref.bright`）；`N < 4` 时同状态闪烁对不足会 `unverified`。
  - `temperature_compensation`：NV12 时序，`frame_count >= 2`；计分帧按顺序前 `floor(N/2)` 帧为冷半段、其余为热半段；冷→热顺序由清单帧序声明，不解析任何“温度码”为摄氏度，也不做设备闭环。
- `--crop-frame <offset>` 只影响**报告局部图**的选帧，不影响指标：取绝对帧 `start_frame + offset`（0-based 偏移，`offset < frame_count`），预热帧永远不会被选作局部图。`offset >= frame_count` 会在写报告阶段报错、退出 3、不写报告。实测 `synthetic_adaptive_gamma`（`start_frame=2, frame_count=8`）加 `--crop-frame 7` 时摘要写 `crop_frame_offset: 7`、局部图取绝对帧 9，指标仍按全部 8 个计分帧计算。

### 2.5 ROI 坐标与角色

- 坐标：左上角原点，x 向右、y 向下；ROI 为半开区间 `[x, x+width) × [y, y+height)`，四个值都是 u32，`width/height >= 1`。
- 全局限制：至少一个 `[roi.*]`，最多 16 个 ROI，且 `pair_reader` 要求至少一个 `primary` 角色；ROI 名非空 ≤63 字节、字符集 `[A-Za-z0-9_-]`、**区分大小写**且清单内唯一；会直接用于局部图文件名。
- 角色：`primary` 用于目标指标；`guard` 用于副作用/保护检查。某些模块要求精确名称（如 `color_transform` 的 `color_bars`/`range_guard`），此时名字写错等于缺失该 ROI，会转 `unverified` 或副作用 `unmeasured`；详见 §4。
- 本工具不自动裁切/缩放 ROI；ROI 必须完整落在帧内。NV12 4:2:0 下建议 ROI 原点与宽高取偶数以对齐色度取样；锐化/边缘类模块要给边缘两侧留出干净平台，不要把边缘紧贴 ROI 边界；ROI 内不要混入无关文字/噪点/其他结构。
- 额外 ROI 仍会做越界检查并默认生成局部图；模块只读取它认识的必需/同类 ROI。不要用额外 ROI 掩盖必需 ROI 缺失。
- P0 模式的偶数边界是**硬要求**，不能照搬上面的建议值或任意加区。标板细线和同色宽带须按组配对，亮度需平坦区与弱纹理保护区。选区和计分窗口见 [P0 示例](p0-examples.md) 第四、五节。

### 2.6 目标参考的独立性与约束（v0.4 九模块）

v0.4 九模块需要用户提供独立目标参考，**不能用 A 或 B 复制/反推参考**：

- 参考来源：应从独立的目标输出/理想场景/独立标定素材产生（例如独立拍摄/导出的目标输出、独立构造的无雾/目标色卡/稳定目标图），并按真实来源填写 `source_id`/场景说明；本工具无法核实参考真实来源，只能靠清单声明与保守内容检查。
- 格式与尺寸：`ref.full_color`、`ref.dark`、`ref.bright` 必须是 PPM P6 RGB8 单帧，且对要求同宽高的模块必须与 A/B 帧**完全同宽高**；`ref.color_chart` 必须是 PPM P6 RGB8 单帧并带 `chart_cols`、`chart_rows`、`chart_inset`。
- 色卡网格：`ref.color_chart` 整图与臂帧的 primary ROI 各自按 `cols × rows` 独立划格，格子边界为整数除法 `floor(k*extent/count)`，采样框为 `[x0+inset, x1-inset)`；两边都必须满足 `floor(W/cols) > 2*inset` 且 `floor(H/rows) > 2*inset`，否则 `invalid_chart_grid:...`。参考整图尺寸可以与臂帧 ROI 不同，但格子索引必须一一对应、色块排列必须与真实色卡一致；不要用压缩变形或错位的色卡图。
- 参考不能退化：常数/平坦/整体裁切目标、低对比目标、色卡全同色块或全无彩色块等会触发 `degenerate_reference:...`/`invalid_reference:...`，结果为 `unverified`；`adaptive_gamma` 的 `ref.dark` 与 `ref.bright` 还必须彼此可区分（`scene_target` 内平均 luma 差 `>= 12.0` 且逐像素平均差 `>= 8.0`）；`temperature_compensation` 的稳定目标需有空间变化且 A 侧必须有可测冷热漂移（`>= 2.0 RGB code`）；`dehaze` 的 A 主区与目标逐像素相同或极接近时按 `scene_not_triggered:arm_a_matches_target_reference` 拒判。
- 自证排除：工具会保守检查目标是否与 arm A 的**计分帧**逐像素完全相同（全帧目标：整幅 RGB8 完全相同；色卡目标：整幅同尺寸逐像素相同，或按网格全部单元均值相同），命中会返回 `unverified` 与 `reference_equals_input:<kind>...`；预热帧不参与该检查，B 正确命中目标不会被拒绝。**`dehaze` 是特例**：当 `haze_region` 内 A 与目标逐像素相同，或四项差异（RGB MAE、luma MAE、对比度误差、色度误差）均 `<= 0.25 code8` 时，统一返回 `unverified` 与 `scene_not_triggered:arm_a_matches_target_reference`（不是 `reference_equals_input:...`）。该规则只排除“完整像素相同”的自证参考，**不能证明参考来源独立**，高度相似但非逐像素相同/局部相似的参考在其他模块不会被拦下；实验设计上请自行保证参考独立性。
- 可选参考 `valid = no` 时必须写非空 `reason` 且不得出现任何源键/色卡键；必需参考若只是声明 `valid = no` 或用不存在/截断/尺寸不符/退化文件，模块会转 `unverified` 并保留原因。

## 3. 复用 manifest 替换实际 A/B

### 3.1 可直接运行的清单样例（实测）

下面是 §1 正例实际生成并经真实 CLI 运行的清单（`synthetic_selfcheck` 示例；复制给真实数据时按 §3.2 表逐项替换）：

```ini
# generated by isp_eval_synth_render 0.4.0 (synthetic self-check; not real ISP output)
# variant: positive
# expected_verdict: improved

[manifest]
schema = 1
provenance = synthetic_selfcheck
case_id = synthetic_color_transform

[case]
module = color_transform
scene = color_bars_wrong_matrix_swapped_to_target
source_id = isp-eval-synth-render/0.4.0/synthetic_color_transform
source_frames = frame 0 (single)
exposure_group = single
arm_a_config = synthetic:color_transform=off;range_compressed_uv_swapped_bars
arm_b_config = synthetic:color_transform=on;target_rgb_output;range_guard_preserved
switch_confirmed = yes
start_frame = 0
frame_count = 1
warmup_frames = 0
description = synthetic self-check: range-compressed UV-swapped color bars corrected to target RGB output; range guard preserved

[arm_a]
path = media/off.nv12
format = nv12
width = 96
height = 64
frames = 1
stride_y = 96
stride_uv = 96
range = limited
matrix = bt709

[arm_b]
path = media/on.nv12
format = nv12
width = 96
height = 64
frames = 1
stride_y = 96
stride_uv = 96
range = limited
matrix = bt709

[ref.full_color]
valid = yes
path = media/full_color_ref.ppm
format = ppm
width = 96
height = 64
frames = 1

[roi.color_bars]
x = 8
y = 8
width = 48
height = 48
role = primary

[roi.range_guard]
x = 64
y = 8
width = 24
height = 48
role = guard
```

### 3.2 替换成实际 A/B 的检查清单

复用清单不是只改 `path`：分辨率、stride、帧数、ROI 坐标和参考尺寸必须一起跟着实际素材改。建议把清单和 `data/` 放在同一用例目录，再执行 `isp_eval run --manifest <用例目录>\manifest.ini --out <已存在的父目录>\<报告目录>`。

| 清单位置 | 替换成真实数据时的动作 | 常见坑 |
|---|---|---|
| 顶部注释 | 改成自己的采集/导出说明，删除 `# generated ...` / `# expected_verdict:` 等合成标记，避免与 `provenance` 矛盾 | 把合成标记留在真机清单里造成误导 |
| `provenance`、`case_id` | 真实同源 ISP 输出才写 `real_device`；保留 `synthetic_selfcheck` 就仍是自检声明；`case_id` 换成自己的唯一标识 | 仅改 `provenance` 不改变文件真实来源；报告 `data_note` 会按声明打印 |
| `scene`、`source_id`、`source_frames`、`exposure_group`、`arm_*_config`、`description` | 写清真实场景、采集来源/版本、帧范围、曝光组、A/B 配置差异与开关确认依据 | `exposure_group` 为空/含糊；不同曝光/不同帧的素材硬当同源同帧 |
| `[arm_a]`/`[arm_b]` 的 `path`、`format`、`width`、`height`、`frames` | 改成自己的实际文件路径与真实规格（`path` 相对清单目录或绝对路径） | 相对路径基准是清单目录而不是当前 cwd；尺寸/帧数照抄样本 |
| `stride_y`、`stride_uv`、`range`、`matrix`（仅 NV12） | 按实际导出布局/ISP 输出量程与矩阵填写；A/B 的 format/width/height/frames/range/matrix 必须一致；stride 可按各自文件不同 | 把行对齐 padding 当有效像素、把 limited 写成 full、把 bt601 写成 bt709、忘写必填键 |
| PPM 臂/参考 | 清单只写 `path/format/width/height/frames=1`，**不要**写 stride/range/matrix 键 | 导出成 P3/16-bit/多帧/带多余尾字节或头部尺寸与清单不符 |
| `start_frame`、`frame_count`、`warmup_frames` | 按真实文件的总帧数和计分区间填写；`warmup_frames <= start_frame`、`start_frame + frame_count <= frames` | 把预热帧算进计分；单帧模块填多帧；时序顺序颠倒 |
| `[roi.*]` 名称/坐标/角色 | 按模块专页要求保留精确名称与角色，坐标改到实际分辨率内的对应区域 | 坐标仍按 96×64 样本、ROI 越界、必需名拼错/大小写不对、缺 guard |
| `[ref.*]` | 换成独立目标参考；PPM 单帧、尺寸/网格/内容满足模块要求；`valid=no` 时只写 `reason` | 从 A/B 复制参考、参考尺寸/网格不符、参考退化、必需参考缺失 |
| 开关确认 | 只有确认 B 臂切到候选配置才写 `switch_confirmed = yes` | 未确认却写 yes，把无效对比当有效结果 |

### 3.3 路径替换实测（用合成副本验证流程，不冒充真实数据）

为验证“复用清单、改目录和路径、从其他 cwd 运行”的链路，在干净临时目录中把正例清单复制到 `tmp\doc_image_demo\reuse_case\`，媒体复制到 `reuse_case\data\`，只改 `case_id`、`source_id` 和三条相对路径，**仍保留 `provenance = synthetic_selfcheck`**，然后在临时目录根 cwd 下运行：

```powershell
New-Item -ItemType Directory -Force -Path tmp\doc_image_demo\reuse_case\data | Out-Null
Copy-Item tmp\doc_image_demo\samples\synthetic_color_transform\manifest.ini tmp\doc_image_demo\reuse_case\manifest.ini
Copy-Item tmp\doc_image_demo\samples\synthetic_color_transform\media\off.nv12 tmp\doc_image_demo\reuse_case\data\off.nv12
Copy-Item tmp\doc_image_demo\samples\synthetic_color_transform\media\on.nv12 tmp\doc_image_demo\reuse_case\data\on.nv12
Copy-Item tmp\doc_image_demo\samples\synthetic_color_transform\media\full_color_ref.ppm tmp\doc_image_demo\reuse_case\data\full_color_ref.ppm
# 仅改 case_id、source_id 与媒体相对路径；仍保留 provenance = synthetic_selfcheck
$m = Get-Content -Raw -Encoding UTF8 tmp\doc_image_demo\reuse_case\manifest.ini
$m = $m.Replace('case_id = synthetic_color_transform', 'case_id = reuse_color_transform_checked')
$m = $m.Replace('source_id = isp-eval-synth-render/0.4.0/synthetic_color_transform', 'source_id = local-doc-example/copy-of-synthetic-color-transform')
$m = $m.Replace('media/off.nv12', 'data/off.nv12').Replace('media/on.nv12', 'data/on.nv12').Replace('media/full_color_ref.ppm', 'data/full_color_ref.ppm')
Set-Content tmp\doc_image_demo\reuse_case\manifest.ini -Value $m -Encoding UTF8 -NoNewline
Push-Location tmp\doc_image_demo
..\..\build\dev\src\cli\isp_eval.exe run --manifest reuse_case\manifest.ini --out reports\reuse
$LASTEXITCODE
Pop-Location
```

实测退出码 0，摘要显示 `case_id: reuse_color_transform_checked`、`provenance: synthetic_selfcheck`、`source_id: local-doc-example/copy-of-synthetic-color-transform`、`verdict: improved`，两个 ROI 局部图均生成。换成真实同源输出时，把 `provenance` 改为 `real_device` 并同步替换其他元数据与真实规格即可；工具不会验证“真机”身份，报告只如实记录声明。

## 4. 25 个既有图像模块对照表（token → 素材/参考 → 精确 ROI 名与限制 → 专页）

记号：`单帧(热=0)` = `frame_count=1` 且 `warmup_frames=0`；`单帧(可预热)` = `frame_count=1`，模块文档允许跳过预热对；`时序(可预热)` = `frame_count>=2`，允许预热。除特别注明外，所有模块都只读同源 A/B 输出，**不读取 RAW/Bayer，不认证 RAW 内部/寄存器/标定**；NV12/PPM 规格与 §2 相同。未列出的阈值、指标定义与判定细节以专页为准。

| token | 所需素材 / 参考 | 精确 ROI 名与限制 | 专页 |
|---|---|---|---|
| `3dnr` | NV12 时序(可预热)，`frame_count>=2`；无参考 | 任意 `primary`（静止平坦区）+ 任意 `guard`（运动/纹理区）；缺 `guard` → `unmeasured`；A 侧 `guard` 时域 std 需 `>=2.5` 且（primary std `<=0.05` 或 guard std `>=1.8×primary`）才算有运动证据，否则拖影未测 → `unmeasured`（目标改善时最终 `unverified`） | [3dnr.md](3dnr.md) |
| `hdr` | NV12 `单帧(热=0)`；`exposure_group` 必填；无必需参考 | 精确 `bright`、`dark` 两个 `primary`；可选 `guard`（优先名 `halo`，否则首个 guard）；缺任一必需 primary/角色错 → `unverified` | [hdrwdr.md](hdrwdr.md) |
| `wdr` | NV12 `单帧(热=0)`；无必需参考 | 精确 `bright`、`dark` 两个 `primary`；可选 `guard`（优先 `halo`）；缺/角色错 → `unverified`；单帧不排除动态鬼影 | [hdrwdr.md](hdrwdr.md) |
| `alsc` | NV12 或 PPM `单帧(热=0)`；无参考 | 精确 5 个 `primary`：`center`、`corner_tl`、`corner_tr`、`corner_bl`、`corner_br`；缺/角色错 → `unverified`；ROI 均值 `<16` 或截断像素 `>=5%` 或均值 `>=245` → `unverified`；角噪声需相邻像素对（1×1 角 → 噪声 `unmeasured`） | [alsc.md](alsc.md) |
| `ccm` | NV12 或 PPM `单帧(可预热)`；必需 `ref.color_chart`（PPM 单帧 + `chart_cols/rows/inset`） | 精确 `chart` 且为 `primary`；参考整图与 `chart` ROI 各自按网格划分，均须 `floor(W/cols)>2*inset` 且 `floor(H/rows)>2*inset`；缺/无效/网格不符 → `unverified`；无绝对色准认证 | [ccm.md](ccm.md) |
| `demosaic` | PPM `单帧`；必需 `ref.full_color`（PPM 单帧、与臂帧同宽高） | 任意 `primary` + 任意 `guard`；缺 `guard` → `unmeasured`；目标区有效边缘不足 8 像素 → `unverified`，guard 证据不足 → `unmeasured`；不是 Bayer 直接比 RGB | [demosaic.md](demosaic.md) |
| `luma_nr` | NV12 `单帧(可预热)`；无参考 | 任意 `primary` 每个 `>=3×3`、空间纹理 `<=24 Y`、裁切 `<=50%`，否则 `unverified`；任意 `guard` 需 A 侧细节梯度 `>=1.0` 否则 `unmeasured` | [luma_nr.md](luma_nr.md) |
| `chroma_nr` | NV12 `单帧(可预热)`；无参考 | 任意 `primary` 映射到原生 UV 后每 ROI `>=3×3`（建议亮度偶数 ≥6）、UV 纹理 `<=20 C`、裁切 `<=50%`；任意 `guard` 需饱和彩边证据（平滑色边梯度 A `>=1.0` 且 `>=1.5×primary` 噪声，确定性饱和度 `>=4` 且不低于噪底）否则 `unmeasured` | [chroma_nr.md](chroma_nr.md) |
| `sharpness` | NV12 `单帧(可预热)`；无参考 | 任意 `primary`（有效边平台对比 `>=32 Y`、配对边 `>=4`、B 不可丢失 A 的边，否则 `unverified`）；任意 `guard` 需至少 1 对相邻像素，缺/1×1 → `unmeasured`；`edge_width_10_90` 不是 MTF | [sharpness.md](sharpness.md) |
| `dpc` | NV12 `单帧(热=0)`；无参考 | 任意 `primary`（含 A 侧已知异常点/小簇；`abs(Y-bg)>=12` 触发，单点或 2..64 px 且外接框≤8 的小簇）否则 `no_defect_trigger` → `unverified`；任意 `guard` 需真实细节证据，否则 `unmeasured` | [dpc.md](dpc.md) |
| `despike` | NV12 `单帧(热=0)`；无参考 | 任意 `primary`（A 侧存在 `abs(Y-bg)>=12` 的离群脉冲）否则 `no_impulse_trigger` → `unverified`；任意 `guard` 需真实细线/亮点证据，否则 `unmeasured` | [despike.md](despike.md) |
| `obc` | NV12 `单帧(热=0)`；无参考 | 精确 `black` 且 `primary`（暗场均值须 `<=标称黑+48`，limited ≤64 / full ≤48，否则 `black_roi_not_dark`）；精确 `shadows` 且 `guard`（需有相邻边且 A 侧 detail RMS `>=0.5`，否则 `unmeasured`） | [obc.md](obc.md) |
| `lsc` | 仅 NV12 `单帧(热=0)`；无参考 | 与 ALSC 相同的精确 5 个 `primary`：`center`、`corner_tl`、`corner_tr`、`corner_bl`、`corner_br`（**不是**通用的 1 个 primary+1 个 guard 布局）；不接受 PPM；近黑/饱和 → `unverified`；无独立 guard 计分 | [lsc.md](lsc.md) |
| `crosstalk` | NV12 `单帧(可预热)`；无参考 | 任意 `primary`（约定 `maze`，宽高均 `>=4`）A 侧交替纹 `>=1.0` 否则 `scene_not_triggered`；任意 `guard`（约定 `texture`）需 A 纹理细节 `>=2.0` 否则 `unmeasured`；primary 裁切 `>50%` → `unverified` | [crosstalk.md](crosstalk.md) |
| `false_color` | NV12 `单帧(可预热)`；无参考 | 任意 `primary`（约定 `neutral_edges`，宽高均 `>=4`）需完整 2×2 块且 A 边缘关联 UV 样点 `>=4`、A 假色 `>=1.0` 否则 `scene_not_triggered`；任意 `guard`（约定 `color_detail`）需饱和/色度细节证据否则 `unmeasured` | [false_color.md](false_color.md) |
| `pfc` | NV12 `单帧(可预热)`；无参考 | 任意 `primary`（约定 `fringe`，宽高均 `>=4`）需完整块且 A 边缘样点 `>=4`、A 紫边 `>=1.0` 否则 `scene_not_triggered`；任意 `guard`（约定 `purple`）需确定性紫色饱和度 `>=4`、不低于噪底、样点 `>=4`、像素 `>=4`，否则 `unmeasured` | [pfc.md](pfc.md) |
| `color_to_gray` | NV12 `单帧(可预热)`；必需 `ref.full_color`（PPM 单帧、同宽高、目标中性灰） | 精确 `color_bars` `primary`（≥4 px）与 `gray_steps` `guard`（≥4 px 且有相邻对）；目标全图 luma 范围 `>=8`、通道展宽均值 `<=2`/最大 `<=16`、guard 目标 luma 范围 `>=8` 且梯度 `>=0.25`，不满足 → `unverified` | [color_to_gray.md](color_to_gray.md) |
| `hsv` | NV12 `单帧(热=0)`；必需 `ref.color_chart`（PPM 单帧 + 网格） | 精确 `color_chart` `primary` 与 `neutral_guard` `guard`；网格采样框非空、参考非全同且至少一个色块 `C>=0.08`，否则 `unverified`；低彩度块不强行测色相 | [hsv.md](hsv.md) |
| `saturation` | NV12 `单帧(热=0)`；必需 `ref.color_chart`（PPM 单帧 + 网格） | 精确 `color_patches` `primary` 与 `neutral_guard` `guard`；网格/参考非退化（至少一块 `C>=0.08`）否则 `unverified`；单纯加饱和远离目标不算改善 | [saturation.md](saturation.md) |
| `contrast_brightness` | NV12 `单帧(热=0)`；必需 `ref.full_color`（PPM 单帧、同宽高） | 精确 `tone_steps` `primary`（≥4 px）与 `detail_guard` `guard`（≥4 px、有相邻边且 A 侧 detail `>=0.5` 或 spread `>=1.0` 才有 guard 证据；不足 → `unmeasured`）；目标需 ≥3 级、luma 跨度 `>=16`、RMS `>=6`，否则 `unverified` | [contrast_brightness.md](contrast_brightness.md) |
| `gamma` | NV12 `单帧(热=0)`；必需 `ref.full_color`（PPM 单帧、同宽高） | 精确 `gray_ramp` `primary`（≥4 px）与 `color_guard` `guard`（≥4 px 且有相邻边；不足 → `unmeasured`）；目标需 ≥4 级、跨度 `>=16`、RMS `>=6`、相邻梯度对 `>=2`，否则 `unverified` | [gamma.md](gamma.md) |
| `adaptive_gamma` | NV12 `时序(可预热)`，`frame_count>=2`；**同时必需** `ref.dark` + `ref.bright`（PPM 单帧、同宽高） | 精确 `scene_target` `primary` 与 `flicker_guard` `guard`；前 `floor(N/2)` 计分帧匹配 `ref.dark`、其余匹配 `ref.bright`；两目标需非退化且可区分（平均 luma 差 `>=12`、逐像素 `>=8`）；`N<4` 时闪烁证据不足 → `unverified` | [adaptive_gamma.md](adaptive_gamma.md) |
| `color_transform` | NV12 `单帧(可预热)`；必需 `ref.full_color`（PPM 单帧、同宽高） | 精确 `color_bars` `primary`（≥4 px）与 `range_guard` `guard`（≥4 px；缺/角色错 → `unverified`）；目标全图 luma 范围 `>=8`、主区有彩度证据、guard 需暗端点/亮端点/中性像素各 `>=max(1,ceil(0.1%×guard像素))`，否则 `unverified` | [color_transform.md](color_transform.md) |
| `dehaze` | NV12 `单帧(热=0)`；必需 `ref.full_color`（PPM 单帧、同宽高） | 精确 `haze_region` `primary`（≥8 px）与 `detail_guard` `guard`（≥8 px）；目标主区 luma std `>=2` 且跨度 `>=8` 否则 `unverified`；A 主区与目标逐像素相同或极接近（RGB/luma MAE、对比度/色度误差均 `<=0.25 code8`）→ `scene_not_triggered:arm_a_matches_target_reference`；guard 缺/过小 → `unmeasured` | [dehaze.md](dehaze.md) |
| `temperature_compensation` | NV12 `时序(可预热)`，`frame_count>=2`；必需 `ref.full_color`（PPM 单帧、同宽高、稳定目标） | 精确 `scene_target` `primary` 与 `color_guard` `guard`；前 `floor(N/2)` 计分帧为冷半段、其余为热半段；目标非退化且 A 冷热漂移 `>=2.0 RGB code`，否则 `unverified`；不把温度码/文本换算为摄氏度，不做设备闭环 | [temperature_compensation.md](temperature_compensation.md) |

## 5. 输入侧常见错误速查

| 现象（stderr / 摘要） | 退出码与报告 | 原因与处理 |
|---|---|---|
| `manifest '...': line N: ...` | 3，不写报告 | 清单语法/枚举/字段/整数/尺寸错误；按行号修；注意没有行内注释、键和枚举小写、ROI 名区分大小写 |
| `open arm_a/arm_b '...': nv12 file size mismatch: expected X bytes, got Y bytes` | 3，不写报告 | 文件大小不等于 `frames*(stride_y*height+stride_uv*height/2)`；检查是否截断/多帧/头未剥离/stride 写错 |
| `open arm_b ...: cannot open ...` 或 PPM 头/尺寸/大小错误 | 3，不写报告 | 路径相对清单目录解析；确认文件存在、PPM 是 P6/255/单帧且实际宽高与清单一致 |
| `open reference 'ref.xxx': ...` | 3，不写报告 | 参考路径不存在/不可读/截断/PPM 规格不符；检查参考文件本身 |
| `ab_mismatch: format/dimensions/frame_count/range/matrix ...` | 0，写报告，`verdict: unverified` | A/B 两臂规格不一致；统一导出格式/宽高/帧数/量程/矩阵；报告里可能同时出现 `crop_error` |
| `invalid_roi: ... out of bounds` / `missing_roi:...` / `missing_primary_roi` | 0，写报告，`unverified` | ROI 越界或必需名/角色缺失；按 §4 修 ROI 名称、角色和坐标 |
| `switch_not_confirmed` | 0，写报告，`unverified` | `switch_confirmed = no`；确认实际切换后再改 `yes`，否则如实保留 |
| `missing_reference` / `invalid_reference` / `degenerate_reference` / `reference_equals_input` / `scene_not_triggered` | 0，写报告，`unverified` | 参考缺失/无效/退化/与 A 计分帧逐像素相同/场景未触发；按 §2.6 与模块专页修正独立参考与场景 |
| `unsupported_format` / `unsupported_sequence` / `unsupported_frame_count` | 0，写报告，`unverified` | 模块不支持该格式或帧数/预热设置；对照 §4 专页，例如 `lsc`/多数 v0.4 只收 NV12，`luma_nr` 等只收 `frame_count=1` |
| `crop_error: ...` | 0，写报告，`unverified` 或已有结论不变 | 指标/清单已处理，但局部图无法生成（帧越界、ROI 越界、A/B 不一致、目录不可写）；看摘要 `crop_error` 行逐项修复 |
| `cannot create output_dir (parent must exist)` / `crop_frame_offset must be less than manifest frame_count` | 3，不写报告 | 先建 `--out` 父目录；`--crop-frame` 必须小于 `frame_count` |
| `module '...' is not available in this build ...` | 3，不写报告 | 当前构建缺少所选库；核对模块名和构建范围。可生成清单不代表已接入评估器，重新构建也不会补齐尚未提供的模块 |
| 用法错误（缺 `--manifest`/`--out`、未知参数、重复参数等） | 2，不写报告 | 按 `isp_eval --help` 修正命令行 |

## 6. 实测复验摘要（临时干净目录）

- 在项目根执行 `scripts\build.ps1 -Clean`：零告警，CTest **273/273 通过、0 skipped**。
- 在已忽略的临时目录中生成四套图像生成器的样本（`synth` 19 + `synth_detail` 15 + `synth_optics` 16 + `synth_render` 27 = **77 例**）并逐例运行真实 CLI `run`：77/77 退出码 0、无 `crop_error`；结论分布 `improved` 25、`no_significant_change` 25、`improved_with_cost` 24、`worse` 2、`unverified` 1，与各生成器冻结预期一致。
- §1 的正例、有代价例、证据不足例全部按上述命令实跑：退出码均为 0；结论分别为 `improved/clean`、`improved_with_cost/cost`、`unverified/unmeasured`（后者 `verdict_reason: saturated_roi:corner_tl:arm_b`）。
- 代表性演练：复制清单并改路径/来源后从其他 cwd 运行退出 0；缺 `guard`、`switch_confirmed=no`、`ref.full_color valid=no` 均退出 0 并写出 `unverified` 报告；截断媒体、缺清单、父目录不存在、`--crop-frame` 越界均退出 3 且不写报告；缺 `--out`/未知参数退出 2。
- 以上全部为仓库合成自检与本地链路复核，**不是真机 ISP、RAW 内部处理或真实画质证据**；真实数据替换后请按 [`results.md`](results.md) 逐项核对来源声明、参考独立性与结论。
